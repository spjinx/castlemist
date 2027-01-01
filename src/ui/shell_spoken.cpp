/// @file
/// @brief Tools > Spoken lines (castlemist/ui/shell_spoken.h): the window's model.

#include "castlemist/ui/shell_spoken.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <optional>
#include <span>
#include <thread>
#include <utility>

#include "castlemist/core/write_atomic.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/shell_audio.h"     // audio_extension
#include "castlemist/ui/shell_bridge.h"    // archive_generation
#include "castlemist/ui/shell_catalog.h"   // format_count

namespace castlemist::ui::shell {
namespace {

enum JobKey : int { kTextsJob = 1, kSoundJob = 2 };   // the newest of a key counts
constexpr UINT_PTR kTickTimer = 1, kWatchTimer = 2;
constexpr UINT kTickMs = 100, kWatchMs = 1000;
const std::string kDot = " \xC2\xB7 ";

unsigned threads() { return std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u); }

std::string lines_word(size_t n) { return format_count(n) + (n == 1 ? " line" : " lines"); }

// One open archive's texts and voices. Every job holds it, so it outlives the tool where one still runs.
struct Book {
    std::atomic<bool> stop{false};
    std::atomic<size_t> banks{0}, all_banks{0};   ///< of the check of the sounds
    PackBrowser pack;
    std::vector<uint32_t> scenes;
};

// Writes @p audio to @p file, with the extension its codec asks for.
bool write_sound(std::filesystem::path file, std::span<const uint8_t> audio, const std::string& codec, std::string& why) {
    const std::string ext = audio_extension(codec);
    if (wide_to_utf8(file.extension().wstring()) != ext) file += ext;
    return core::write_atomic(file, audio.data(), audio.size(), why);
}

} // namespace

struct SpokenTool::Impl {
    std::shared_ptr<Book> book;
    std::shared_ptr<const SpokenFacts> facts;
    std::shared_ptr<const SpokenTexts> texts;
    SpokenNames names;
    std::shared_ptr<std::atomic<bool>> check_stop;    ///< of the check of the sounds that runs
    bool saving = false;                              ///< save_all() runs
    unsigned sound_gen = 0;
    int texts_language = 0;                           ///< the language of `texts`
    uint64_t archive = 0, player = 0;
    std::string dat, revision;
    bool kept = false;                                ///< `facts` are in the cache
    ToolWorker worker;                                // last: its results use everything above
};

SpokenTool::Host SpokenTool::app_host() {
    Host h;
    h.dat_path = [] { return g_app && g_app->dat_loaded ? g_app->data_gw2.file_info.file_path : std::string(); };
    h.revision = [] { return castlemist::db::bound_archive(); };
    h.archive = [] { return archive_generation(); };
    h.scenes = [] {
        std::vector<uint32_t> out;
        if (!g_app || !g_app->dat_loaded || !readable_index()) return out;
        for (const uint32_t b : castlemist::db::query_base_ids("", "CINP", 0, false, false, 1000000)) {
            const std::vector<uint32_t> f = get_by_file_id(g_app->data_gw2, b);
            if (!f.empty()) out.push_back(*std::min_element(f.begin(), f.end()));
        }
        return out;
    };
    h.cache = [](uint32_t language) {
        const std::wstring name = language ? L"spoken_lines_" + std::to_wstring(language) + L".bin" : L"spoken_lines.bin";
        return std::filesystem::path(cmap_cache_path()).replace_filename(name);
    };
    h.open_file = [](uint32_t file) { navigate_to_file_id(file); };
    h.play = [](snd::Pcm&& pcm) { return snd::play_decoded(std::move(pcm)); };
    h.playing = [] { return snd::is_playing(); };
    h.stop = [] { snd::unload(); };
    h.player = [] { return snd::playback_generation(); };
    return h;
}

SpokenTool::SpokenTool(Host host) : host_(std::move(host)), impl_(std::make_unique<Impl>()) {
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kTickTimer) return tick();
        if (host_.archive() != impl_->archive) return start();   // another archive: read that one
        impl_->worker.set_timer(kWatchTimer, kWatchMs);
    };
}

SpokenTool::~SpokenTool() {
    on_change = nullptr;
    stop();
    // What is being read ends soon, and owns what it uses.
    if (impl_->book) impl_->book->stop = true;
    if (impl_->check_stop) *impl_->check_stop = true;
}

void SpokenTool::emit(unsigned changes) {
    if (on_change) on_change(changes);
}

void SpokenTool::say(std::string s) {
    status_ = std::move(s);
    emit(Status);
}

// ---- reading -----------------------------------------------------------------------------

void SpokenTool::start() {
    Impl& im = *impl_;
    stop();
    if (im.book) im.book->stop = true;
    if (im.check_stop) *im.check_stop = true;
    im.book.reset();
    im.facts.reset();
    im.texts.reset();
    im.names.clear();
    im.archive = host_.archive();
    im.worker.set_timer(kWatchTimer, kWatchMs);
    list_ = {};
    found_.clear();
    all_counts_ = shown_ = {};
    picked_ = kNone;
    reading_ = 0;
    error_.clear();
    status_.clear();
    im.dat = host_.dat_path();
    if (im.dat.empty()) {
        error_ = needs_dat();
        return emit(Rows | Marks | Picked | Status);
    }
    im.revision = host_.revision();
    im.book = std::make_shared<Book>();
    im.book->scenes = host_.scenes();
    emit(Rows | Marks | Picked);
    read_texts();
}

// The texts of the language on show, with the rows and what the cache knows of them.
void SpokenTool::read_texts() {
    Impl& im = *impl_;
    reading_ |= Texts;
    step_text();
    im.worker.set_timer(kTickTimer, kTickMs);
    struct Read {
        std::shared_ptr<const SpokenFacts> facts;
        std::shared_ptr<const SpokenTexts> texts;
        SpokenNames names;
        std::vector<std::string> languages;
        std::string error;
        bool kept = false;
        Times times;
    };
    im.worker.post(kTextsJob, "", [this, book = im.book, dat = im.dat, revision = im.revision, language = language_, facts = im.facts,
                                   kept = im.kept, cache = host_.cache](Gw2Dat*) -> ToolWorker::Done {
        const auto stop = [&] { return book->stop.load(); };
        auto r = std::make_shared<Read>();
        auto from = std::chrono::steady_clock::now();
        const auto lap = [&from] {
            const auto now = std::chrono::steady_clock::now();
            return std::chrono::duration<double, std::milli>(now - std::exchange(from, now)).count();
        };
        try {
            if (!facts) book->pack.open_all_voices(dat, stop);
            if (stop()) return {};
            book->pack.set_language(language);
            for (const std::wstring& l : book->pack.languages()) r->languages.push_back(wide_to_utf8(l));
            r->times.open = lap();
            const uint32_t voices = book->pack.sound_language();
            std::optional<SpokenFacts> got;
            if ((!facts || facts->language != voices) && !revision.empty() && cache)
                got = load_spoken_facts(cache(voices), revision, voices, static_cast<uint32_t>(book->scenes.size()));
            r->times.facts = lap();
            // The cutscenes' words, where they are not known in this language.
            const SpokenFacts* known = got ? &*got : facts.get();
            const SpokenScenes scenes = known && known->scenes.language == book->pack.language_number()
                                            ? known->scenes
                                            : read_spoken_scenes(book->pack, book->scenes, stop);
            r->times.scenes = lap();
            r->facts = facts;
            r->kept = kept;
            if (!facts || facts->language != voices) {
                r->kept = got.has_value();
                if (!got) {
                    // The rows and the speakers stay; the voices of this language are other files.
                    got = facts ? *facts : spoken_rows(book->pack, scenes);
                    got->sounds = false;
                    for (SpokenFacts::Row& row : got->rows) row.sound = {};
                    got->revision = revision;
                    got->language = voices;
                }
                r->facts = std::make_shared<const SpokenFacts>(std::move(*got));
            }
            r->texts = read_spoken_texts(book->pack, *r->facts, scenes, stop, threads());
            if (r->facts->who) r->names = read_spoken_names(book->pack, *r->facts, stop);
            r->times.texts = lap();
        } catch (const std::exception& e) {
            r->error = e.what();
        }
        if (stop()) return {};
        return [this, book, r, language, facts] {
            Impl& im = *impl_;
            if (book != im.book) return;   // another archive since
            if (!r->error.empty()) {
                error_ = r->error;
                reading_ = 0;
                status_.clear();
                return emit(Rows | Status);
            }
            if (r->facts != facts) {
                // Other voices, or the first ones. (The same ones may have been checked meanwhile.)
                im.facts = r->facts;
                im.kept = r->kept;
                if (im.check_stop) *im.check_stop = true;
                reading_ &= ~unsigned(Sounds);
            }
            im.texts = r->texts;
            times_ = r->times;
            im.names = std::move(r->names);
            im.texts_language = language;
            if (languages_ != r->languages) {
                languages_ = std::move(r->languages);
                emit(Languages);
            }
            use(SpokenList(im.facts, im.texts, im.names), false);
            if (!im.facts->who) read_who();
            if (!im.facts->sounds && !(reading_ & Sounds)) check_sounds();
            part_done(Texts);
        };
    });
}

// Who says each line, out of every content pack. On a thread of its own: a line clicked meanwhile
// is read by the worker, which uses other parts of the pack (PackBrowser::load_speakers).
void SpokenTool::read_who() {
    Impl& im = *impl_;
    if (reading_ & Who) return;
    reading_ |= Who;
    im.worker.run([this, book = im.book, facts = im.facts]() -> ToolWorker::Done {
        const auto stop = [&] { return book->stop.load(); };
        book->pack.load_speakers(stop);
        if (stop()) return {};
        auto told = std::make_shared<SpokenFacts>(*facts);
        add_speakers(*told, book->pack);
        auto names = std::make_shared<SpokenNames>(read_spoken_names(book->pack, *told, stop));
        if (stop()) return {};
        return [this, book, told, names] {
            Impl& im = *impl_;
            if (book != im.book) return;
            // The sounds may have come meanwhile.
            if (im.facts->sounds) {
                for (size_t i = 0; i < told->rows.size(); ++i) told->rows[i].sound = im.facts->rows[i].sound;
                told->sounds = true;
            }
            im.facts = told;
            im.names = std::move(*names);
            use(SpokenList(im.facts, im.texts, im.names), true);
            part_done(Who);
        };
    });
}

// Which sounds play: every voice bank is opened once.
void SpokenTool::check_sounds() {
    Impl& im = *impl_;
    if (im.check_stop) *im.check_stop = true;
    im.check_stop = std::make_shared<std::atomic<bool>>(false);
    im.book->banks = im.book->all_banks = 0;
    reading_ |= Sounds;
    im.worker.run([this, book = im.book, facts = im.facts, halt = im.check_stop]() -> ToolWorker::Done {
        const auto stop = [&] { return book->stop || *halt; };
        std::vector<uint32_t> voices;
        voices.reserve(facts->rows.size());
        for (const SpokenFacts::Row& r : facts->rows) voices.push_back(r.voice);
        auto sounds = std::make_shared<std::vector<PackSound>>(
            book->pack.sounds(voices, facts->language, threads(), stop, [&](size_t done, size_t all) {
                if (stop()) return;
                book->all_banks = all;
                book->banks = done;
            }));
        if (stop()) return {};
        return [this, book, halt, sounds] {
            Impl& im = *impl_;
            if (book != im.book || *halt || sounds->size() != im.facts->rows.size()) return;
            auto told = std::make_shared<SpokenFacts>(*im.facts);
            for (size_t i = 0; i < sounds->size(); ++i) told->rows[i].sound = (*sounds)[i];
            told->sounds = true;
            im.facts = told;
            use(SpokenList(im.facts, im.texts, im.names), true);
            part_done(Sounds);
        };
    });
}

void SpokenTool::part_done(unsigned part) {
    Impl& im = *impl_;
    reading_ &= ~part;
    if (im.facts->who && im.facts->sounds && !im.kept) {
        im.kept = true;
        // One with holes (the game had its file locked, perhaps) is read again next time.
        if (!im.facts->unread && !im.revision.empty() && host_.cache)
            im.worker.post(0, "", [facts = im.facts, file = host_.cache(im.facts->language)](Gw2Dat*) -> ToolWorker::Done {
                save_spoken_facts(*facts, file);
                return {};
            });
    }
    // A language picked meanwhile.
    if (!(reading_ & (Texts | Who)) && im.texts_language != language_) read_texts();
    if (!reading_) status_.clear();
    else step_text();
    emit(Status);
}

void SpokenTool::step_text() {
    const Impl& im = *impl_;
    progress_ = -1;
    if (reading_ & Texts) {
        status_ = "Reading the texts...";
    } else if (reading_ & Sounds) {
        const size_t done = im.book->banks, all = im.book->all_banks;
        status_ = "Checking which lines play" + (all ? ": " + format_count(done) + " of " + format_count(all) + " sound files" : std::string("...")) +
                  (reading_ & Who ? ". Reading who says them" : "") + ". It does this once for each game update.";
        if (all) progress_ = static_cast<float>(done) / static_cast<float>(all);
    } else if (reading_ & Who) {
        status_ = "Reading who says each line...";
    }
}

void SpokenTool::show(SpokenList list, std::vector<std::string> languages) {
    languages_ = std::move(languages);
    impl_->archive = host_.archive();
    emit(Languages);
    use(std::move(list), false);
}

void SpokenTool::use(SpokenList list, bool same_rows) {
    list_ = std::move(list);
    all_counts_ = list_.count();
    refill(!same_rows && found_.empty());
    show_waiting();
}

void SpokenTool::set_language(int pick) {
    if (pick < 0 || pick >= static_cast<int>(languages_.size()) || pick == language_) return;
    language_ = pick;
    emit(Languages);
    // While the speakers or other texts are read the new ones wait for them (part_done).
    if (impl_->book && !error_.size() && !(reading_ & (Texts | Who))) read_texts();
    emit(Status);
}

// ---- the list ----------------------------------------------------------------------------

int SpokenTool::place_of(uint32_t row) const {
    if (row >= list_.size()) return -1;
    const auto it = std::lower_bound(found_.begin(), found_.end(), list_.place(row), [&](uint32_t r, uint32_t place) { return list_.place(r) < place; });
    return it != found_.end() && *it == row ? static_cast<int>(it - found_.begin()) : -1;
}

void SpokenTool::refill(bool top) {
    found_ = list_.find(query_);
    shown_ = query_.empty() ? all_counts_ : list_.count(found_);
    emit(Rows | Marks | Picked | Status | (top ? Top : 0u));
}

std::optional<character::FavoriteThing> SpokenTool::picked_thing() const {
    if (picked() < 0) return std::nullopt;
    const SpokenFacts::Row& f = list_.fact(picked_);
    // A line of a cutscene has no number of its own: its voice stands for it.
    const std::string name = list_.open(picked_) ? list_.line(picked_) : std::string();
    if (f.text) return favorite_thing(favorite::kSpokenLine, favorite_id(f.text), name, 0);
    return f.voice ? std::optional(favorite_thing(favorite::kVoice, favorite_id(f.voice), name, 0)) : std::nullopt;
}

void SpokenTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    show_waiting();
}

void SpokenTool::show_waiting() {
    if (!list_.size()) return;
    const auto want = wait_.take();
    if (!want) return;
    const uint32_t id = favorite_number(want->second);
    const bool line = want->first == favorite::kSpokenLine;
    uint32_t row = kNone;
    for (uint32_t i = 0; i < list_.size() && row == kNone; ++i)
        if (const SpokenFacts::Row& f = list_.fact(i); line ? f.text == id : !f.text && f.voice == id) row = i;
    if (row == kNone) {
        wait_.missing(*want);
        return say(wait_.gone());
    }
    picked_ = row;
    if (place_of(row) < 0) {
        query_ = {};
        refill(false);
    }
    emit(Picked | Reveal);
}

void SpokenTool::search(SpokenQuery query) {
    if (query == query_) return;
    query_ = std::move(query);
    if (!reading_) status_.clear();
    refill(true);
}

SpokenTool::Row SpokenTool::row(int at) const {
    Row r;
    if (at < 0 || static_cast<size_t>(at) >= found_.size()) return r;
    const uint32_t i = found_[static_cast<size_t>(at)];
    r.line = list_.line(i);
    r.open = list_.open(i);
    r.who = list_.who(i);
    r.known = list_.who_known(i);
    r.voice = list_.voice(i);
    r.checked = list_.has_sounds();
    r.state = list_.fact(i).sound.state;
    if (r.checked) r.length = r.state == PackVoice::Play ? spoken_time(list_.fact(i).sound.seconds) : r.state == PackVoice::Locked ? "Encrypted" : "No sound";
    r.playing = i == playing_;
    return r;
}

SpokenTool::Detail SpokenTool::detail() const {
    Detail d;
    if (picked() < 0) return d;
    const SpokenFacts::Row& f = list_.fact(picked_);
    d.any = true;
    d.line = list_.line(picked_);
    d.open = list_.open(picked_);
    d.who = list_.who(picked_);
    d.voice = list_.voice(picked_);
    const PackSpeaker& s = list_.speaker(picked_);
    if (list_.has_who()) {
        if (s.player) d.who_note = "Your own character says this.";
        else if (d.who.starts_with("Name is encrypted")) d.who_note = "The game has a name for this speaker, but it is encrypted.";
        else if (s.several || (s.type == 67 && !list_.who_known(picked_))) d.who_note = "The game gives this line to speakers with different names.";
        else if (f.npc && s.type != 67 && !s.name_text) d.who_note = "More than one NPC has this line.";
        else if (d.who.starts_with("Creature ") && s.name_text) d.who_note = "The game has a name for this NPC, but it is encrypted.";
        else if (d.who == "Not named") d.who_note = "The game data tells the voice, but not who speaks.";
        else if (d.who == "Not known") d.who_note = "Nothing in the game data says who speaks this line.";
    }
    if (f.scene) d.who_note += std::string(d.who_note.empty() ? "" : " ") + "It is said in a cutscene.";
    if (f.npc) d.npc = chat::encode_id(0x03, f.npc);   // a text's chat link finds the NPCs that have that text, and no others
    d.plays = f.voice && (!list_.has_sounds() || f.sound.state == PackVoice::Play);
    d.playing = playing_ == picked_;
    if (list_.has_sounds()) {
        const std::string time = spoken_time(f.sound.seconds);
        d.sound = f.sound.state != PackVoice::Play ? std::string("Can't be played. ") + pack_voice_reason(f.sound.state)
                                                   : "It plays" + (time.empty() ? "." : ", " + time + " long.");
    } else {
        d.sound = "Its sound is not checked yet.";
    }
    if (f.text) d.ids += "Text " + std::to_string(f.text) + "\n";
    d.ids += "Voice " + std::to_string(f.voice);
    if (f.sound.file) d.ids += "\nVoice file " + std::to_string(f.sound.file);
    if (f.scene) d.ids += "\nCutscene file " + std::to_string(f.scene);
    if (s.type == 67) d.ids += "\nNPC " + std::to_string(s.id);
    d.has_file = f.sound.file != 0;
    return d;
}

std::string SpokenTool::ids_line() const {
    std::string s = detail().ids;
    if (!s.empty()) s[0] = static_cast<char>(s[0] | 0x20);
    for (size_t at = 0; (at = s.find('\n', at)) != std::string::npos; at += 2) {
        s.replace(at, 1, ", ");
        if (at + 2 < s.size() && s.compare(at + 2, 3, "NPC") != 0) s[at + 2] = static_cast<char>(s[at + 2] | 0x20);
    }
    return s;
}

std::string SpokenTool::counts() const {
    if (!list_.size()) return {};
    const SpokenCounts& c = shown_;
    std::string s = query_.empty() ? lines_word(c.lines) : format_count(c.lines) + " of " + lines_word(all_counts_.lines) + " found";
    s += kDot + format_count(c.text) + " with text that reads";
    if (list_.has_sounds()) s += kDot + format_count(c.plays) + " play";
    if (list_.has_who()) s += kDot + format_count(c.who) + " with a known speaker";
    return s;
}

std::string SpokenTool::empty_text() const {
    if (!error_.empty()) return error_;
    if (!list_.size()) return reading_ ? "Reading the spoken lines..." : "This game file has no spoken lines.";
    if (query_.plays && !list_.has_sounds()) return "Checking which lines play. They show here when that is done.";
    if (!query_.who.empty() && !list_.has_who()) return "Reading who says each line. They show here when that is done.";
    if (!spoken_terms(query_.words).empty())
        return "No line found.\n\nA search for words can only find the " + format_count(all_counts_.text) + " of " + lines_word(all_counts_.lines) +
               " whose text reads here. The text of the others is encrypted.";
    return "No line found.";
}

void SpokenTool::pick(int at) {
    const uint32_t row = at >= 0 && static_cast<size_t>(at) < found_.size() ? found_[static_cast<size_t>(at)] : kNone;
    if (row == picked_) return;
    picked_ = row;
    emit(Picked);
}

void SpokenTool::open_voice_file() {
    if (picked() >= 0 && list_.fact(picked_).sound.file && host_.open_file) host_.open_file(list_.fact(picked_).sound.file);
}

// ---- playing -----------------------------------------------------------------------------

void SpokenTool::stop() {
    ++impl_->sound_gen;   // one still being read is dropped
    if (sounding_ && host_.stop && host_.player() == impl_->player) host_.stop();   // else another view has the player
    const bool was = playing_ != kNone || all_;
    sounding_ = all_ = false;
    playing_ = kNone;
    if (was) emit(Marks | Picked);
}

void SpokenTool::play(int at) {
    if (at < 0 || static_cast<size_t>(at) >= found_.size()) return;
    const uint32_t row = found_[static_cast<size_t>(at)];
    const bool again = row == playing_;
    pick(at);
    stop();
    if (again) return;
    const SpokenFacts::Row& f = list_.fact(row);
    if (list_.has_sounds() && f.sound.state != PackVoice::Play) return say(std::string("This line can't be played. ") + pack_voice_reason(f.sound.state));
    if (!reading_) say({});
    play_row(row);
}

void SpokenTool::play_all() {
    if (all_) return stop();
    stop();
    const size_t from = static_cast<size_t>(std::max(picked(), 0));
    all_ = true;
    for (size_t i = from; i < found_.size(); ++i)
        if (!list_.has_sounds() || list_.fact(found_[i]).sound.state == PackVoice::Play) {
            if (!reading_) say({});
            pick(static_cast<int>(i));
            return play_row(found_[i]);
        }
    all_ = false;
    say(from ? "No line from here on has a sound that plays." : "None of these lines has a sound that plays.");
}

void SpokenTool::play_row(uint32_t row) {
    Impl& im = *impl_;
    if (!im.book && !host_.sound) return stop();
    playing_ = row;
    sounding_ = false;
    im.player = host_.player();
    emit(Marks | Picked);
    im.worker.post(kSoundJob, "", [this, gen = ++im.sound_gen, book = im.book, read = host_.sound, voice = list_.fact(row).voice](Gw2Dat*) -> ToolWorker::Done {
        auto pcm = std::make_shared<snd::Pcm>();
        const PackVoice state = read ? read(voice, *pcm) : book->pack.voice_state(voice);
        const bool ok = state == PackVoice::Play && (read || book->pack.decode(voice, *pcm));
        return [this, gen, ok, state, pcm] {
            Impl& im = *impl_;
            if (gen != im.sound_gen) return;   // stopped, or another line since
            if (host_.player() != im.player) return stop();   // another view took the player
            if (ok && host_.play(std::move(*pcm))) {
                sounding_ = true;
                im.worker.set_timer(kTickTimer, kTickMs);
                return;
            }
            if (all_ && !ok) return next();
            stop();
            say(state != PackVoice::Play ? std::string("This line can't be played. ") + pack_voice_reason(state)
                : ok                     ? "The sound device did not open."
                                         : "This sound could not be played.");
        };
    });
}

// The line that played is over: the next one of the list, where all are played.
void SpokenTool::next() {
    const int at = place_of(playing_);   // -1: a new search dropped it, and the list to go on with
    if (all_ && at >= 0)
        for (size_t i = static_cast<size_t>(at) + 1; i < found_.size(); ++i)
            if (!list_.has_sounds() || list_.fact(found_[i]).sound.state == PackVoice::Play) {
                if (picked_ == playing_) pick(static_cast<int>(i));   // it goes along, unless the user looks at another
                return play_row(found_[i]);
            }
    sounding_ = false;
    stop();
}

void SpokenTool::tick() {
    Impl& im = *impl_;
    if (sounding_) {
        if (host_.player() != im.player) stop();   // another view plays something: this one is over
        else if (!host_.playing()) next();
    }
    if (reading_) {
        step_text();
        emit(Status);
    }
    if (sounding_ || reading_) im.worker.set_timer(kTickTimer, kTickMs);
}

// ---- saving ------------------------------------------------------------------------------

std::string SpokenTool::save_name() const {
    if (picked() < 0 || !list_.has_sounds() || list_.fact(picked_).sound.state != PackVoice::Play) return {};
    return spoken_file_name(list_, picked_) + ".mp3";   // every voice that plays is one; write_sound knows better
}

void SpokenTool::save_picked(const std::filesystem::path& file) {
    Impl& im = *impl_;
    if (save_name().empty() || !im.book) return;
    im.worker.post(0, "", [this, book = im.book, file, voice = list_.fact(picked_).voice, language = list_.facts().language](Gw2Dat*) -> ToolWorker::Done {
        bool ok = false;
        std::string why = "the sound could not be read";
        book->pack.each_sound({voice}, language, [&] { return book->stop.load(); },
                              [&](size_t, std::span<const uint8_t> audio, const std::string& codec) { ok = write_sound(file, audio, codec, why); });
        return [this, ok, why, name = wide_to_utf8(file.wstring())] { say(ok ? "Saved " + name : "Not saved: " + why); };
    });
}

void SpokenTool::save_all(const std::filesystem::path& folder) {
    Impl& im = *impl_;
    if (!im.book || !list_.has_sounds()) return;
    if (im.saving) return say("A save is still running.");
    std::vector<uint32_t> voices;
    auto names = std::make_shared<std::vector<std::string>>();
    for (const uint32_t i : found_)
        if (list_.fact(i).sound.state == PackVoice::Play) {
            voices.push_back(list_.fact(i).voice);
            names->push_back(spoken_file_name(list_, i));
        }
    if (voices.empty()) return say("None of these lines has a sound that plays.");
    im.saving = true;
    const ExportJob job = begin_export_job(ExportOwner::Lines, "Spoken lines: " + format_count(voices.size()) + (voices.size() == 1 ? " sound" : " sounds"), true);
    job->next("Saving the sounds");
    // It goes on when the window closes, as every export does: the main window shows it too.
    im.worker.run([this, book = im.book, folder, voices = std::move(voices), names, job, language = list_.facts().language]() -> ToolWorker::Done {
        size_t saved = 0;
        std::string why;
        book->pack.each_sound(voices, language, [&] { return job->cancelled() || !why.empty(); },
                              [&](size_t i, std::span<const uint8_t> audio, const std::string& codec) {
                                  // The first one that can't be written ends it: the disk is full, or the folder is gone.
                                  if (!why.empty() || !write_sound(folder / utf8_to_wide((*names)[i]), audio, codec, why)) return;
                                  job->count(++saved, voices.size(), "sounds");
                              });
        const bool cancelled = job->cancelled();
        job->finish();
        return [this, saved, all = voices.size(), cancelled, why, name = wide_to_utf8(folder.wstring())] {
            impl_->saving = false;
            std::string s = !why.empty() ? "Stopped: " + why + ". " : cancelled ? "Cancelled. " : "";
            s += "Saved " + format_count(saved) + (saved == all ? "" : " of " + format_count(all)) + (all == 1 ? " sound" : " sounds") + " in " + name;
            say(std::move(s));
        };
    });
}

} // namespace castlemist::ui::shell
