/// @file
/// @brief The NPC catalogue behind the shell's window (castlemist/ui/shell_npc.h).
///
/// The catalogue's loading, naming and exporting are the classic dialog's
/// (npc_dialog.cpp), statement for statement where they can be; they differ in
/// where they run (the tool's worker instead of the UI thread behind a wait
/// cursor) and in how results come back (ToolWorker instead of posted pointers).
///
/// Two workers: `worker` composes previews and exports, `reader` owns the texts and
/// the voices (Book). So a line can play while a body is still being dressed.

#include "castlemist/ui/char_npc_look.h"
#include "castlemist/ui/char_wardrobe.h"
#include "castlemist/ui/creature_page.h"
#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/shell_npc.h"
#include "castlemist/ui/shell_tools.h"
#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <unordered_map>

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/http.h"
#include "castlemist/format/content_text_names.h"
#include "castlemist/npc/browse.h"
#include "castlemist/npc/export.h"
#include "castlemist/npc/tokens.h"
#include "castlemist/ui/model_surface.h"

namespace castlemist::ui::shell {
namespace {

namespace npc = castlemist::npc;

constexpr uint32_t kCreature = 67, kSkill = 64;
constexpr int kPreviewJob = 1, kIconsJob = 2;   // ToolWorker keys: the newest preview replaces a queued one
constexpr int kWordsJob = 1, kLinesJob = 2, kSoundJob = 3;   // the reader's keys
constexpr UINT_PTR kRestTimer = 1, kSoundTimer = 2;
constexpr UINT kSoundTickMs = 150;
constexpr size_t kVoicesAtOnce = 8, kIconsAtOnce = 12, kIconsKept = 1024;
constexpr const char* kStillDressing = "The race body is still being dressed. Click Open model again once it is there.";
const std::string kDot = " \xC2\xB7 ";

std::filesystem::path cache_file() {
    return std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_catalogue.json");
}
std::filesystem::path facts_file() {
    return std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_facts.bin");
}

std::filesystem::path book_file() {
    return std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_book.bin");
}

// A creature's key for the list anchor: its model's fileId, or its race's hash with the
// top bit set (never anchor::kNoKey, never kAllKey).
uint32_t group_key(uint32_t model, const std::string& race) {
    if (model) return model & 0x7fffffffu;
    uint32_t h = 2166136261u;
    for (unsigned char c : race) h = (h ^ c) * 16777619u;
    return 0x80000000u | (h & 0x7ffffffeu);
}

// Holds the shared content map for as long as a job that reads it exists, run or not.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};
bool have_map() { return content_map_current() && !content_map_building(); }

std::string grouped(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

std::string joined(const std::vector<std::string>& notes) {
    std::string out;
    for (const std::string& n : notes) out += (out.empty() ? "" : "; ") + n;
    return out;
}

bool have_dat() { return g_app && g_app->dat_loaded; }

// What a list calls a file of the open archive.
std::string file_kind(uint32_t file) {
    const uint32_t base = have_dat() ? get_by_base_id(g_app->data_gw2, file) : 0;
    if (!base) return "File";
    const castlemist::db::EntryInfo e = castlemist::db::lookup(base);
    if (e.container == "MODL") return "Model";
    if (e.container == "AMSP") return "Sound script";
    if (e.container == "AMAT") return "Shader";
    if (e.container == "CINP") return "Scene";
    if (!e.container.empty()) return "File (" + e.container + ")";
    return e.type.empty() ? "File" : e.type == "texture" ? "Texture" : "File (" + e.type + ")";
}

std::string one_line(std::string s) {
    for (char& c : s)
        if (c == '\n' || c == '\r') c = ' ';
    return s;
}

// "Fireball . skill 12", or the number alone.
std::string object_named(uint32_t type, const char* word, uint32_t id) {
    const std::string* name = cached_content_name(type, id);
    return (name && !name->empty() ? *name + kDot : std::string()) + word + " " + std::to_string(id);
}

// "Human male" for "humanmale", the game's name of a player's body; "" for any other body.
std::string race_words(const std::string& body) {
    for (const char* race : {"Asura", "Charr", "Human", "Norn", "Sylvari"})
        if (body.starts_with(npc_fold(race))) return std::string(race) + (body.find("fem") != std::string::npos ? " female" : " male");
    return {};
}

// "Human male body", or the game's own word for it.
std::string body_words(const std::string& body) {
    const std::string player = race_words(body);
    return player.empty() ? "body " + body : player + " body";
}

// "1.25", "350".
std::string amount(float v) {
    char b[32];
    std::snprintf(b, sizeof b, v >= 100 ? "%.0f" : "%.3g", static_cast<double>(v));
    return b;
}

// The words of an open text, or its number when it does not read.
std::string text_shown(const NpcWords* words, uint32_t text, bool& open) {
    const NpcText* t = words ? words->find(text) : nullptr;
    const std::string number = " (text " + std::to_string(text) + ")";
    open = t && t->found && !t->locked && !t->text.empty();
    if (open) return one_line(npc_utf8(t->text));
    return (!t || !t->found ? "No text" : t->locked ? "Locked" : "Empty") + number;
}

// The texts and voices of the open archive. The reader's own, but for the two stops.
struct Book {
    std::atomic<bool> stop{false};
    std::atomic<unsigned> lines_gen{0};   ///< of the NPC whose lines are wanted
    PackBrowser pack;
    std::string error;                    ///< why it did not open
};

} // namespace

struct NpcTool::Impl {
    struct Body {
        uint32_t model = 0;
        std::string race;
        std::vector<uint32_t> rows;   ///< places in the finder's rows, in its order
    };
    std::shared_ptr<const npc::Catalogue> cat = std::make_shared<npc::Catalogue>();
    std::shared_ptr<const NpcFacts> facts;
    std::shared_ptr<const npc::CreatureBook> creatures;
    char_editor::RecentCache<char_editor::WardrobeIcon> icons{kIconsKept};   ///< by skill
    int icon_side = char_editor::CharWardrobe::kIconSide;
    std::shared_ptr<const NpcVoices> voices;
    std::shared_ptr<const NpcWords> words;
    std::shared_ptr<const std::unordered_map<uint32_t, std::string>> looks;   ///< a model's words, by file id
    std::shared_ptr<const NpcFinder> finder = std::make_shared<NpcFinder>(NpcFinder::Source{});
    std::vector<Body> bodies;         ///< the first holds every row found
    std::vector<uint32_t> ids;        ///< the NPC list's, for its anchor
    std::shared_ptr<Book> book;
    std::string book_dat, book_revision;   ///< the archive `book` reads
    std::shared_ptr<const ModelPreview> model;   // what the preview shows
    unsigned preview_gen = 0, words_gen = 0, sound_gen = 0, icons_gen = 0;
    bool sounding = false;            ///< the player plays our line
    ToolWorker reader;
    ToolWorker worker;                // last: its results use everything above

    /// What the rows are made of. Its functions may run on the reader's thread: each reads a
    /// copy, or the shared map, which it holds.
    NpcFinder::Source source() const {
        NpcFinder::Source s;
        s.catalogue = cat;
        s.facts = facts;
        s.words = words;
        s.book = creatures;
        s.skill_name = [](uint32_t id) { return content_name_copy(kSkill, id).value_or(std::string()); };
        s.game_name = [names = cmap::text_names()](uint32_t id) { return names->name(kCreature, id); };
        if (looks)
            s.looks_like = [looks = looks](uint32_t model) {
                const auto it = looks->find(model);
                return it == looks->end() ? std::string() : it->second;
            };
        if (have_map()) s.files = [held = std::make_shared<MapReader>()](uint32_t id) { return cmap::resolve_all(kCreature, id); };
        return s;
    }
};

NpcTool::NpcTool(HWND top) : impl_(std::make_unique<Impl>()) {
    if (top) surface_ = ModelSurface::create(top);
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kRestTimer) load_preview();
        if (id != kSoundTimer || line_ < 0) return;
        if (snd::is_playing()) return impl_->worker.set_timer(kSoundTimer, kSoundTickMs);
        impl_->sounding = false;   // ran to its end, or another view took the player
        line_ = -1;
        emit(Lines);
    };
    impl_->worker.on_content_map = [this] {
        if (content_map_current()) begin_build(true);
        else set_status("The content map build failed - see the chat-link decoder.");
    };
    impl_->worker.on_archive = [this](bool another) {
        if (another) archive_changed();
        else if (impl_->cat->npcs.empty() && !busy_) start();   // it waited for the index
    };
}

NpcTool::~NpcTool() {
    on_change = nullptr;
    stop_line();
    if (impl_->book) impl_->book->stop = true;   // a read in flight ends soon; it owns what it uses
}

void NpcTool::emit(unsigned changes) {
    if (on_change) on_change(changes);
}

void NpcTool::set_status(std::string s) {
    status_ = std::move(s);
    emit(Status);
}

const NpcFinder::Row* NpcTool::current_row() const {
    if (npc_ < 0 || static_cast<size_t>(npc_) >= npc_count()) return nullptr;
    return &impl_->finder->rows()[impl_->bodies[group_].rows[npc_]];
}

const npc::NpcRecord* NpcTool::current() const {
    const NpcFinder::Row* r = current_row();
    return r ? r->npc : nullptr;
}

const npc::Creature* NpcTool::current_creature() const {
    const NpcFinder::Row* r = current_row();
    return r ? r->creature : nullptr;
}

WikiThing NpcTool::wiki() const {
    const NpcFinder::Row* r = current_row();
    return r && r->has_name() ? WikiThing{WikiKind::Creature, r->npc->id, r->name} : WikiThing{};
}

size_t NpcTool::npc_count() const {
    const auto& b = impl_->bodies;
    return group_ >= 0 && group_ < static_cast<int>(b.size()) ? b[group_].rows.size() : 0;
}

NpcTool::NpcRow NpcTool::npc_row(int row) const {
    if (row < 0 || static_cast<size_t>(row) >= npc_count()) return {};
    const NpcFinder::Row& r = impl_->finder->rows()[impl_->bodies[group_].rows[row]];
    NpcRow out;
    out.id = r.npc->id;
    out.name = r.name;
    out.codename = r.npc->codename;
    out.race = r.npc->race;
    out.weapons = static_cast<int>(r.npc->weapons.size());
    out.skills = static_cast<int>(r.skills());
    out.rank = r.creature ? npc::rank_name(r.creature->rank) : "";
    out.family = r.family;
    out.lines = r.fact ? static_cast<int>(r.fact->lines.size()) : 0;
    out.named = r.has_name();
    return out;
}

// ---- the catalogue ---------------------------------------------------------------------

void NpcTool::start() {
    if (!have_dat() || !g_app->index_loaded) {
        set_status(have_dat() ? needs_index() : needs_dat());
        return;
    }
    switch (ensure_content_map(impl_->worker.window())) {
    case CmapEnsure::Ready: begin_build(true); return;
    case CmapEnsure::Building:
    case CmapEnsure::Started: set_status("Building the content map... (one-time)"); return;
    default: set_status(needs_index()); return;
    }
}

// The creatures are the old archive's. The search, the filters and the language stay, and so does the
// picked creature when the open archive has it.
void NpcTool::archive_changed() {
    Impl& im = *impl_;
    if (const npc::NpcRecord* n = current()) kept_ = {groups_[static_cast<size_t>(group_)].key, n->id};
    stop_line();
    if (im.book) im.book->stop = true;
    im.book.reset();
    im.book_dat.clear();
    im.book_revision.clear();
    ++im.words_gen;
    ++im.icons_gen;
    im.cat = std::make_shared<const npc::Catalogue>();
    im.facts.reset();
    im.creatures.reset();
    im.voices.reset();
    im.words.reset();
    im.looks.reset();
    im.icons = decltype(im.icons)(kIconsKept);
    reading_ = false;
    rebuild_finder();
    im.worker.kill_timer(kRestTimer);
    load_preview();
    start();
}

// Loads the JSON cache, or (use_cache false) builds the catalogue from the cntc packs. Everything
// the task reads is copied here on the UI thread: it touches neither g_app nor the open index DB.
void NpcTool::begin_build(bool use_cache) {
    const std::filesystem::path cache = cache_file();
    if (use_cache && std::filesystem::exists(cache)) {
        ++busy_;
        set_status("Loading the NPC catalogue cache...");
        impl_->worker.run([this, cache, rev = castlemist::db::bound_archive(), archive = archive_generation()]() -> ToolWorker::Done {
            std::optional<npc::Catalogue> cat = npc::load(cache, rev);
            return [this, archive, cat = std::move(cat)]() mutable {
                --busy_;
                if (archive != archive_generation()) return emit(Status);   // that one is being read now
                if (!cat) return begin_build(false);   // unreadable, or from before a game update: rebuild
                set_catalogue(std::move(*cat));
            };
        });
        return;
    }
    if (!content_map_current()) {
        set_status("The content map is not available - build it from the chat-link decoder.");
        return;
    }
    std::vector<MftData> entries;
    std::vector<uint32_t> file_ids;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b - 1 >= g_app->data_gw2.mft_data_list.size()) continue;
        entries.push_back(g_app->data_gw2.mft_data_list[b - 1]);
        std::vector<uint32_t> f = get_by_file_id(g_app->data_gw2, b);
        file_ids.push_back(f.empty() ? 0 : *std::min_element(f.begin(), f.end()));
    }
    // Looked up here because the Gw2Dat and the index DB belong to the UI thread.
    const npc::ContainerOf container_of = npc::catalogue_containers(
        [by_base = castlemist::db::load_containers()](uint32_t fid) -> std::optional<std::string> {
            const uint32_t b = get_by_base_id(g_app->data_gw2, fid);
            return b ? by_base.find(b) : std::string();
        });
    const std::string dat_path = g_app->data_gw2.file_info.file_path;
    ++busy_;
    set_status("Building the NPC catalogue from the dat... (one-time)");
    // Hold the shared map for the whole build so a rebuild can't clear it under the task.
    auto reader = std::make_shared<MapReader>();
    impl_->worker.run([this, cache, dat_path, entries, file_ids, container_of, reader, archive = archive_generation()]() mutable -> ToolWorker::Done {
        npc::Catalogue cat;
        try {
            cat = npc::build_catalogue(dat_path, entries, file_ids, container_of, nullptr);
            npc::keep_names(cat, cache);
            if (!cat.npcs.empty()) npc::save(cat, cache);   // never cache an empty (failed) build
        } catch (const std::exception& e) {
            cat = {};
            cat.warnings.push_back(std::string("build failed: ") + e.what());
        } catch (...) {
            cat = {};
            cat.warnings.push_back("build failed");
        }
        reader.reset();
        return [this, archive, cat = std::move(cat)]() mutable {
            --busy_;
            if (archive != archive_generation()) return emit(Status);
            set_catalogue(std::move(cat));
        };
    });
}

void NpcTool::set_catalogue(npc::Catalogue catalogue) {
    Impl& im = *impl_;
    im.cat = std::make_shared<const npc::Catalogue>(std::move(catalogue));
    if (have_dat() && g_app->index_loaded) {
        auto looks = std::make_shared<std::unordered_map<uint32_t, std::string>>();
        std::wstring words;
        for (const npc::NpcRecord& n : im.cat->npcs)
            if (n.model && !looks->contains(n.model)) {
                const uint32_t base = get_by_base_id(g_app->data_gw2, n.model);
                looks->emplace(n.model, base && guess_for_row(base, false, words) ? npc_utf8(words) : std::string());
            }
        im.looks = std::move(looks);
    }
    rebuild_finder();
    if (im.cat->npcs.empty() && !im.cat->warnings.empty()) return set_status(im.cat->warnings.front());
    show_counts();
    show_waiting();
    begin_facts();
}

// The rows, with the words that are here.
void NpcTool::rebuild_finder() {
    use_finder(std::make_shared<const NpcFinder>(impl_->source()));
}

void NpcTool::use_finder(std::shared_ptr<const NpcFinder> finder) {
    impl_->bodies.clear();   // they are places in the rows being replaced
    impl_->finder = std::move(finder);
    refill();
}

void NpcTool::show_counts() {
    const Impl& im = *impl_;
    if (im.cat->npcs.empty()) return;
    const size_t all = im.cat->npcs.size(), found = im.bodies.empty() ? 0 : im.bodies[0].rows.size();
    std::string s;
    if (found != all) {
        s = grouped(found) + " of " + grouped(all) + " NPCs found";
    } else {
        s = grouped(all) + " NPCs" + kDot + grouped(im.finder->named()) + " with a name";
        if (im.facts)
            s += kDot + grouped(static_cast<size_t>(std::count_if(im.facts->npcs.begin(), im.facts->npcs.end(), [](const NpcFact& f) { return !f.lines.empty(); }))) +
                 " with voice lines";
    }
    if (reading_) s += kDot + "reading names and voice lines...";
    set_status(std::move(s));
}

// ---- the names, lines and scenes ---------------------------------------------------------

// The facts from their cache, or from the game file (once per game version, seconds). Then
// the words of the language on show.
void NpcTool::begin_facts() {
    Impl& im = *impl_;
    if (!have_dat() || !g_app->index_loaded || im.cat->npcs.empty()) return;
    const std::string dat = g_app->data_gw2.file_info.file_path, revision = castlemist::db::bound_archive();
    if (im.book && im.book_dat == dat && im.book_revision == revision) {
        if (im.facts) read_words();   // else they are being read, and the words come after
        return;
    }
    if (im.book) im.book->stop = true;
    im.book = std::make_shared<Book>();
    im.book_dat = dat;
    im.book_revision = revision;
    im.facts.reset();
    im.creatures.reset();
    im.icons = decltype(im.icons)(kIconsKept);
    im.words.reset();
    // The scene files are listed here: the index belongs to this thread.
    std::vector<uint32_t> scenes;
    for (uint32_t b : castlemist::db::query_base_ids("", "CINP", 0, false, false, 1000000)) {
        const std::vector<uint32_t> f = get_by_file_id(g_app->data_gw2, b);
        if (!f.empty()) scenes.push_back(*std::min_element(f.begin(), f.end()));
    }
    reading_ = true;
    show_counts();
    im.reader.post(0, {}, [this, book = im.book, dat, revision, scenes = std::move(scenes), file = facts_file(), pages = book_file()](Gw2Dat*) -> ToolWorker::Done {
        const auto stop = [&] { return book->stop.load(); };
        std::shared_ptr<NpcFacts> facts;
        std::shared_ptr<npc::CreatureBook> creatures;
        auto voices = std::make_shared<NpcVoices>();
        try {
            book->pack.open_voice_table(dat, stop);
            std::optional<NpcFacts> got = load_npc_facts(file, revision);
            std::optional<npc::CreatureBook> creature_book = npc::load_creature_book(pages, revision);
            if ((!got || !creature_book) && !stop()) {
                // Both come from one reading of the packs. The scenes are for the facts alone.
                npc::CreatureBookScan scan;
                auto fresh = scan_npc_facts([&](uint32_t f) { return book->pack.read_file(f); }, got ? std::vector<uint32_t>() : scenes, stop, {}, &scan);
                // One with holes (the game had its file locked, perhaps) is read again next time.
                if (fresh) {
                    creature_book = scan.finish();
                    creature_book->revision = revision;
                    if (!creature_book->unread) npc::save_creature_book(*creature_book, pages);
                    if (!got) {
                        got = std::move(fresh);
                        got->revision = revision;
                        if (!got->unread) save_npc_facts(*got, file);
                    }
                }
            }
            if (creature_book) creatures = std::make_shared<npc::CreatureBook>(std::move(*creature_book));
            if (got) facts = std::make_shared<NpcFacts>(std::move(*got));
            *voices = NpcVoices(book->pack.read_file(kVoiceTableFile), book->pack.read_file(kVoiceVariantsFile));
        } catch (const std::exception& e) {
            book->error = e.what();
        }
        return [this, book, voices, facts, creatures] {
            if (book != impl_->book) return;   // another archive since
            if (!facts) {
                reading_ = false;
                show_counts();
                return set_status("The names and voice lines could not be read. " + book->error);
            }
            impl_->facts = facts;
            impl_->creatures = creatures;
            impl_->voices = voices;
            languages_.clear();
            for (const std::wstring& l : book->pack.languages()) languages_.push_back(npc_utf8(l));
            if (language_ >= static_cast<int>(languages_.size())) language_ = 0;
            read_words();
        };
    });
}

// Every name, description and line in the language on show, and the rows made with them.
void NpcTool::read_words() {
    Impl& im = *impl_;
    if (!im.book || !im.facts) return;
    const unsigned gen = ++im.words_gen;
    reading_ = true;
    show_counts();
    im.reader.post(kWordsJob, {}, [this, gen, book = im.book, voices = im.voices, language = language_, cat = im.cat, source = im.source()](Gw2Dat*) mutable -> ToolWorker::Done {
        const auto stop = [&] { return book->stop.load(); };
        book->pack.set_language(language);
        const auto words = std::make_shared<NpcWords>(read_npc_words(book->pack, *source.facts, *voices, stop,
                                                                      source.book ? source.book->texts() : std::vector<uint32_t>()));
        source.words = words;
        const auto finder = stop() ? nullptr : std::make_shared<const NpcFinder>(source);
        source = {};   // the content map is let go here, not on the way back
        return [this, gen, words, finder, cat] {
            if (gen != impl_->words_gen || !finder) return;
            reading_ = false;
            impl_->words = words;
            if (cat == impl_->cat) use_finder(finder);
            else rebuild_finder();   // the catalogue changed meanwhile
            show_counts();
        };
    });
}

void NpcTool::set_facts(NpcFacts facts, NpcVoices voices, NpcWords words, std::vector<std::string> languages) {
    impl_->facts = std::make_shared<const NpcFacts>(std::move(facts));
    impl_->voices = std::make_shared<const NpcVoices>(std::move(voices));
    impl_->words = std::make_shared<const NpcWords>(std::move(words));
    languages_ = std::move(languages);
    rebuild_finder();
    show_counts();
}

void NpcTool::set_book(npc::CreatureBook book) {
    impl_->creatures = std::make_shared<const npc::CreatureBook>(std::move(book));
    rebuild_finder();
    show_counts();
}

void NpcTool::set_language(int pick) {
    if (pick < 0 || pick >= static_cast<int>(languages_.size()) || pick == language_) return;
    language_ = pick;
    emit(Status);
    read_words();
}

// ---- the lists -------------------------------------------------------------------------

void NpcTool::set_filter(const std::string& text) {
    if (text != asked_.text) asked_.text = text, ask_again();
}
void NpcTool::set_named_only(bool on) {
    if (on != asked_.named_only) asked_.named_only = on, ask_again();
}
void NpcTool::set_has_skills(bool on) {
    if (on != asked_.has_skills) asked_.has_skills = on, ask_again();
}
void NpcTool::set_has_model(bool on) {
    if (on != asked_.has_model) asked_.has_model = on, ask_again();
}
void NpcTool::set_rank(int rank) {
    if (rank >= npc::kRanks || rank < -1) return;
    if (rank != asked_.rank) asked_.rank = rank, ask_again();
}
void NpcTool::set_by_family(bool on) {
    if (on != by_family_) by_family_ = on, ask_again();
}
bool NpcTool::families_shown() const { return by_family_ && impl_->creatures; }

void NpcTool::ask_again() {
    if (impl_->cat->npcs.empty()) return emit(Status);
    refill();
    show_counts();
}

// The lists after a new search, new names or a new catalogue. The selected creature
// and the view stay on their entries; a creature the search dropped gives way to the first.
void NpcTool::refill() {
    Impl& im = *impl_;
    std::vector<uint32_t> before, after;
    for (const GroupRow& g : groups_) before.push_back(g.key);
    const bool back = kept_.id != 0;   // of the archive before, until it is found or another is picked
    const uint32_t sel = back ? kept_.group : group_ >= 0 && group_ < static_cast<int>(groups_.size()) ? groups_[group_].key : anchor::kNoKey;
    const anchor::View view = view_of ? view_of(Creatures) : anchor::View{0, 26, 0};
    const uint32_t npc_before = back ? kept_.id : npc_ >= 0 && npc_ < static_cast<int>(im.ids.size()) ? im.ids[npc_] : 0;

    const std::vector<NpcFinder::Row>& rows = im.finder->rows();
    std::vector<uint32_t> found = im.finder->find(asked_);
    const bool families = families_shown();
    im.bodies.clear();
    if (!found.empty()) {
        std::unordered_map<uint32_t, size_t> at;
        for (uint32_t i : found) {
            const npc::NpcRecord& n = *rows[i].npc;
            const auto [it, fresh] = at.try_emplace(families ? group_key(0, rows[i].family) : group_key(n.model, n.race), im.bodies.size());
            if (fresh) im.bodies.push_back({families ? 0 : n.model, families ? rows[i].family : n.model ? std::string() : n.race, {}});
            im.bodies[it->second].rows.push_back(i);
        }
        std::sort(im.bodies.begin(), im.bodies.end(), [families](const Impl::Body& a, const Impl::Body& b) {
            if (families) return a.race.empty() != b.race.empty() ? b.race.empty() : a.race < b.race;   // A to Z, "not known" last
            if (a.rows.size() != b.rows.size()) return a.rows.size() > b.rows.size();
            if (a.model != b.model) return a.model < b.model;
            return a.race < b.race;
        });
        im.bodies.insert(im.bodies.begin(), Impl::Body{0, {}, std::move(found)});
    }
    groups_.clear();
    for (size_t b = 0; b < im.bodies.size(); ++b) {
        const Impl::Body& body = im.bodies[b];
        GroupRow g{kAllKey, families ? "All creatures" : "All bodies", static_cast<int>(body.rows.size())};
        if (b && families) {
            g.key = group_key(0, body.race);
            g.label = body.race.empty() ? "Family not known" : body.race;
        } else if (b) {
            g.key = group_key(body.model, body.race);
            g.label = npc::group_label(npc::Group{body.model, body.race, {}});
            if (const std::string player = race_words(body.race); !player.empty()) g.label = player;
            if (body.model) {
                // The name most of the named ones have (one name's rows stand together), else the artist's words.
                const std::string* best = nullptr;
                size_t most = 0;
                for (size_t i = 0; i < body.rows.size() && rows[body.rows[i]].has_name();) {
                    size_t j = i + 1;
                    while (j < body.rows.size() && rows[body.rows[j]].name == rows[body.rows[i]].name) ++j;
                    if (j - i > most) most = j - i, best = &rows[body.rows[i]].name;
                    i = j;
                }
                if (best) g.label += kDot + (most == body.rows.size() ? "" : "has ") + *best;
                else if (const std::string& looks = rows[body.rows[0]].looks; !looks.empty()) g.label += kDot + looks;
            }
        }
        after.push_back(g.key);
        groups_.push_back(std::move(g));
    }
    const anchor::Result a = anchor::reanchor(before, after, sel, view);
    const bool same_group = a.selected_row >= 0;
    group_ = a.selected_row;
    scroll_[Creatures] = a.scroll;
    if (group_ < 0) {
        group_ = groups_.empty() ? -1 : 0;
        scroll_[Creatures] = 0;
    }
    // The NPC list: of the same creature, so its selection and view stay too.
    const anchor::View nview = view_of ? view_of(Npcs_) : anchor::View{0, 26, 0};
    const std::vector<uint32_t> ids_before = std::move(im.ids);
    im.ids.clear();
    if (group_ >= 0)
        for (uint32_t i : im.bodies[group_].rows) im.ids.push_back(rows[i].npc->id);
    // A number that is an NPC's own picks that NPC: it stands first.
    const bool asked_for = !im.ids.empty() && asked_.text == std::to_string(im.ids[0]);
    const bool same = same_group && !asked_for;
    const anchor::Result b = anchor::reanchor(ids_before, im.ids, same && npc_before ? npc_before : anchor::kNoKey, nview);
    npc_ = same ? b.selected_row : -1;
    scroll_[Npcs_] = same ? b.scroll : 0;
    if (npc_ < 0) {
        npc_ = im.ids.empty() ? -1 : 0;
        scroll_[Npcs_] = 0;
    }
    const bool found_again = back && npc_ >= 0 && im.ids[static_cast<size_t>(npc_)] == kept_.id;
    if (found_again) kept_ = {};
    emit(Groups | Npcs);
    if (found_again && on_shown) on_shown(npc_);
    const npc::NpcRecord* n = current();
    if (n && n->id == preview_id_) {   // the same NPC, with other words
        fill_about();
        fill_skills();
        fill_uses();
        fill_lines();
    }
    request_preview(false);
}

void NpcTool::select_group(int row) {
    if (row < 0 || row >= static_cast<int>(groups_.size()) || row == group_) return;
    kept_ = {};
    group_ = row;
    impl_->ids.clear();
    for (uint32_t i : impl_->bodies[group_].rows) impl_->ids.push_back(impl_->finder->rows()[i].npc->id);
    npc_ = impl_->ids.empty() ? -1 : 0;
    scroll_[Npcs_] = 0;
    emit(Npcs);
    request_preview(false);
}

void NpcTool::select_npc(int row, bool at_once) {
    if (row < 0 || static_cast<size_t>(row) >= npc_count()) return;
    kept_ = {};
    npc_ = row;
    request_preview(at_once);
}

std::optional<character::FavoriteThing> NpcTool::picked_thing() const {
    const NpcFinder::Row* r = current_row();
    if (!r) return std::nullopt;
    return favorite_thing(favorite::kNpc, favorite_id(r->npc->id), r->has_name() ? r->name : std::string(), r->npc->model);
}

void NpcTool::show_favorite(const std::string& kind, int64_t id) {
    wait_.ask(kind, id);
    if (!impl_->cat->npcs.empty()) show_waiting();
}

void NpcTool::show_waiting() {
    const auto want = wait_.take();
    if (!want) return;
    const uint32_t id = favorite_number(want->second);
    if (std::ranges::none_of(impl_->cat->npcs, [&](const npc::NpcRecord& n) { return n.id == id; })) {
        wait_.missing(*want);
        return set_status(wait_.gone());
    }
    const auto row = [&] {
        const auto it = std::ranges::find(impl_->ids, id);
        return it == impl_->ids.end() ? -1 : static_cast<int>(it - impl_->ids.begin());
    };
    if (row() < 0) select_group(0);
    if (row() < 0) {
        asked_ = {};
        ask_again();
        select_group(0);
    }
    const int at = row();
    select_npc(at, true);
    emit(Groups | Npcs);
    if (on_shown) on_shown(at);
}

// ---- its page and its skills -------------------------------------------------------------

// about() of the selected creature. Only what the archive says; what is not proven says so.
// docs/research/gw2-creature-book.md has where each comes from.
void NpcTool::fill_about() {
    const Impl& im = *impl_;
    about_.clear();
    const NpcFinder::Row* r = current_row();
    if (!r) return emit(About);
    const npc::NpcRecord& n = *r->npc;
    const npc::Creature* c = r->creature;
    const auto row = [&](const char* what, std::string value, bool unsure = false) {
        if (!value.empty()) about_.push_back({what, std::move(value), unsure});
    };
    row("Name", r->name.empty() ? "No name" : r->name);
    row("Number", std::to_string(n.id));
    if (c) row("Rank", npc::rank_name(c->rank));
    row("Family", r->family);
    row("Race", race_words(n.race));
    if (r->fact && r->fact->about_text && im.words) {
        bool open = false;
        std::string s = text_shown(im.words.get(), r->fact->about_text, open);
        if (open) row("Description", std::move(s));
    }
    if (n.model) row("Model", "model " + std::to_string(n.model));
    else row("Model", n.looks.empty() ? "None" : body_words(n.race) + " in " + (n.looks.size() == 1 ? "1 look" : std::to_string(n.looks.size()) + " looks"));
    if (!r->looks.empty()) row("Looks like", r->looks + " (a guess from the model)", true);
    if (c && c->size > 0 && r->has_model()) row("Size", c->size == 1 ? "As its model" : amount(c->size) + " times its model");
    if (c) {
        const uint32_t skills = c->skills - c->buffs;
        std::string s = !skills ? std::string() : skills == 1 ? "1 skill" : std::to_string(skills) + " skills";
        if (c->buffs) s += (s.empty() ? "" : ", ") + (c->buffs == 1 ? std::string("1 effect") : std::to_string(c->buffs) + " effects") + " always on it";
        row("Skills", s.empty() ? "None in the game file" : std::move(s));
        if (c->break_bar) row("Break bar", "Yes");
    }
    std::string weapons;
    for (const npc::Weapon& w : n.weapons) weapons += (weapons.empty() ? "" : ", ") + object_named(cmap::CONTENT_TYPE_ITEM, "item", w.item);
    row("Weapons", std::move(weapons));
    if (r->fact && !r->fact->lines.empty()) row("Voice lines", std::to_string(r->fact->lines.size()));
    if (r->fact && !r->fact->scenes.empty()) row("Scenes", "It is in " + (r->fact->scenes.size() == 1 ? std::string("1 scene") : std::to_string(r->fact->scenes.size()) + " scenes"));
    if (n.sound_script) row("Sounds", "sound script " + std::to_string(n.sound_script));
    if (c) {
        std::vector<std::string> uses;
        for (const auto& [bit, word] : {std::pair(npc::kUsedAsMini, "a minipet"), std::pair(npc::kUsedAsPet, "a ranger pet"), std::pair(npc::kUsedAsMount, "a mount"),
                                        std::pair(npc::kUsedAsSummon, "a summoned creature"), std::pair(npc::kUsedAsForm, "a form a player turns into")})
            if (c->uses & bit) uses.push_back(word);
        std::string s;
        for (const std::string& u : uses) s += (s.empty() ? "" : ", ") + u;
        row("Also used as", std::move(s));
        if (c->walk > 0) row("Walks", amount(c->walk) + " units a second");
        if (c->run > 0) row("Runs", amount(c->run) + " units a second (likely)", true);
        if (c->folder >= 0 && im.creatures) row("Kept under", npc::folder_words(im.creatures->folders[static_cast<size_t>(c->folder)]));
        row("Not in the file", "Its level and the maps it stands on. The game server sends those.");
    }
    row("Code name", n.codename);
    emit(About);
}

// skills() of the selected creature: the book's, or before it is read the catalogue's.
void NpcTool::fill_skills() {
    Impl& im = *impl_;
    skills_.clear();
    ++im.icons_gen;
    const NpcFinder::Row* r = current_row();
    if (!r) return emit(Skills);
    const NpcWords* words = im.words.get();
    // The game's word; else the name the web API gave; else what is known.
    const auto name_of = [&](uint32_t id, bool& named) {
        std::string name = im.creatures ? npc_skill_name(*im.creatures, id, words, named) : std::string();
        if (!named)
            if (const std::string* cached = cached_content_name(kSkill, id); cached && !cached->empty()) name = *cached, named = true;
        return name.empty() ? "Skill " + std::to_string(id) : name;
    };
    if (!r->creature) {
        for (uint32_t id : r->npc->skills) {
            SkillRow s;
            s.skill = id;
            s.name = name_of(id, s.named);
            s.detail = "skill " + std::to_string(id);
            skills_.push_back(std::move(s));
        }
    } else {
        for (const npc::CreatureSkill& k : im.creatures->skills_of(*r->creature)) {
            SkillRow s;
            s.skill = k.skill;
            s.name = name_of(k.skill, s.named);
            s.buff = k.from == npc::SkillFrom::Buff;
            s.detail = s.buff ? "always on it"
                     : k.from == npc::SkillFrom::Weapon ? "from its weapon"
                     : k.from == npc::SkillFrom::Own ? "its own, likely used when it dies" : "from its skill list";
            if (const npc::SkillFacts* f = im.creatures->skill(k.skill)) {
                if (f->range > 0) s.detail += kDot + "range " + (f->shortest > 0 ? amount(f->shortest) + " to " : "") + amount(f->range);
                if (f->recharge) s.detail += kDot + "recharge " + amount(static_cast<float>(f->recharge) / 1000) + " s";
            }
            if (k.buff) {
                bool named = false;
                s.detail += kDot + (k.needs ? "likely only with " : "likely not with ") + name_of(k.buff, named);
            }
            if (k.not_at_rank) s.detail += kDot + "likely not at this rank";
            s.detail += kDot + "skill " + std::to_string(k.skill);
            skills_.push_back(std::move(s));
        }
    }
    emit(Skills);
    read_icons();
}

// The icons of the skills on show, a few at a time from the top, so a preview asked for
// meanwhile is not kept waiting for all of them.
void NpcTool::read_icons() {
    Impl& im = *impl_;
    if (!have_dat() || !have_map()) return;
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> now;
    for (const SkillRow& s : skills_) {
        if (now.size() >= kIconsAtOnce) break;
        if (im.icons.find(s.skill)) continue;
        std::vector<uint32_t> files = cmap::resolve_all(kSkill, s.skill);
        if (files.empty()) im.icons.put(s.skill, {});
        else now.emplace_back(s.skill, std::move(files));
    }
    if (now.empty()) return;
    im.worker.post(kIconsJob, g_app->data_gw2.file_info.file_path, [this, gen = im.icons_gen, side = im.icon_side, now = std::move(now)](Gw2Dat* dat) -> ToolWorker::Done {
        auto icons = std::make_shared<std::vector<std::pair<uint32_t, char_editor::WardrobeIcon>>>();
        for (const auto& [skill, files] : now) icons->emplace_back(skill, dat ? char_editor::read_icon(*dat, files, side) : char_editor::WardrobeIcon{});
        return [this, gen, side, icons] {
            if (side != impl_->icon_side) return;
            for (auto& [skill, icon] : *icons) {
                impl_->icons.put(skill, std::move(icon));
                if (gen != impl_->icons_gen) continue;   // another creature since
                for (size_t i = 0; i < skills_.size(); ++i)
                    if (skills_[i].skill == skill && on_skill_icon) on_skill_icon(static_cast<int>(i));
            }
            if (gen == impl_->icons_gen) read_icons();
        };
    });
}

void NpcTool::set_icon_side(int side) {
    if (std::exchange(impl_->icon_side, side) == side) return;
    impl_->icons = decltype(impl_->icons)(kIconsKept);
    read_icons();
}

const char_editor::WardrobeIcon* NpcTool::skill_icon(int row) const {
    return row >= 0 && row < static_cast<int>(skills_.size()) ? impl_->icons.find(skills_[static_cast<size_t>(row)].skill) : nullptr;
}

std::string NpcTool::skills_note() const {
    if (!current()) return "Pick an NPC to see its skills";
    if (reading_ && !impl_->creatures) return "Reading the skills...";
    return "The game file names no skill for this NPC";
}

void NpcTool::open_skill(int row) {
    if (row < 0 || row >= static_cast<int>(skills_.size())) return;
    const SkillRow& s = skills_[static_cast<size_t>(row)];
    const NpcFinder::Row* r = current_row();
    if (!s.buff && r && play_skill) play_skill(r->npc->id, s.skill);
    else if (show_skill) show_skill(s.skill);
}

void NpcTool::watch_fight() {
    if (const NpcFinder::Row* r = current_row(); r && play_skill) play_skill(r->npc->id, kFightShow);
}

// ---- what it uses and what it says -------------------------------------------------------

// uses() of the selected NPC, from what is already here.
void NpcTool::fill_uses() {
    const Impl& im = *impl_;
    uses_.clear();
    const NpcFinder::Row* r = current_row();
    if (!r) return emit(Uses);
    const npc::NpcRecord& n = *r->npc;
    std::set<uint32_t> shown;
    const auto file = [&](std::string what, std::string note, uint32_t id) {
        if (id && shown.insert(id).second) uses_.push_back({std::move(what), std::move(note), id});
    };
    file("Model", r->looks, n.model);
    file("Sound script", "", n.sound_script);
    if (have_map())
        for (uint32_t f : cmap::resolve_all(kCreature, n.id)) file(file_kind(f), "", f);
    // Two weapons or skills can share a file, so these rows are never left out as seen.
    for (const npc::Weapon& w : n.weapons) uses_.push_back({"Weapon", object_named(cmap::CONTENT_TYPE_ITEM, "item", w.item), w.model});
    for (uint32_t s : n.skills) {
        const std::vector<uint32_t> icons = have_map() ? cmap::resolve_all(kSkill, s) : std::vector<uint32_t>();
        uses_.push_back({"Skill", object_named(kSkill, "skill", s), icons.empty() ? 0 : icons.front()});
    }
    if (r->fact) {
        for (uint32_t f : r->fact->scenes) file("Scene", "it is in this scene", f);
        const auto text = [&](const char* what, uint32_t id) {
            if (!id || !im.words) return;
            bool open = false;
            std::string s = text_shown(im.words.get(), id, open);
            if (open) s += kDot + "text " + std::to_string(id);
            const NpcText* t = im.words->find(id);
            uses_.push_back({what, std::move(s), t ? t->file : 0});
        };
        text("Name", r->fact->name_text);
        text("Description", r->fact->about_text);
    }
    if (!n.codename.empty()) uses_.push_back({"Code name", n.codename, 0});
    if (im.model && preview_id_ == n.id) {
        for (const ModelTextureCPU& t : im.model->textures)
            file("Texture", "on the body" + kDot + std::to_string(t.width) + " x " + std::to_string(t.height), t.fileId);
        for (const ModelMaterialCPU& m : im.model->materials) file("Shader", "on the body", m.materialFile);
    }
    emit(Uses);
}

// lines() of the selected NPC: its own, then those of the scenes it is in. Which have a sound
// that plays comes after.
void NpcTool::fill_lines() {
    const Impl& im = *impl_;
    stop_line();
    lines_.clear();
    const NpcFinder::Row* r = current_row();
    if (r && r->fact) {
        std::set<uint32_t> said;
        for (uint32_t id : r->fact->lines) {
            LineRow l;
            l.text_id = id;
            if (im.words) l.text = text_shown(im.words.get(), id, l.open);
            l.found = im.finder->says(id, asked_.text);
            const std::vector<uint32_t> voices = im.voices ? im.voices->of(id) : std::vector<uint32_t>();
            l.checked = voices.empty();
            lines_.push_back(l);
            for (size_t i = 0; i < voices.size(); ++i) {   // more than one when it is said differently to different heroes
                if (i) lines_.push_back(l);
                lines_.back().voice = voices[i];
                said.insert(voices[i]);
            }
        }
        size_t in_scenes = 0;
        for (uint32_t scene : r->fact->scenes) {
            if (!im.words) break;
            const auto it = im.words->scenes.find(scene);
            if (it == im.words->scenes.end()) continue;
            for (const NpcSceneLine& s : it->second) {
                if ((s.voice && said.contains(s.voice)) || in_scenes >= kMaxSceneLines) continue;
                ++in_scenes;
                LineRow l;
                l.scene = scene;
                l.voice = s.voice;
                l.text_id = s.text_id;
                l.open = !s.text.empty();
                if (l.open) l.text = one_line(npc_utf8(s.text));
                else if (s.text_id) l.text = text_shown(im.words.get(), s.text_id, l.open);
                else l.text = "No text";
                l.found = npc_has(s.text, asked_.text);
                l.checked = !s.voice;
                lines_.push_back(std::move(l));
            }
        }
    }
    std::stable_partition(lines_.begin(), lines_.end(), [](const LineRow& l) { return l.found; });
    emit(Lines);
    check_lines();
}

// Which of the lines have a sound that plays: a few at a time, from the top, so a line clicked
// meanwhile is not kept waiting for all of them.
void NpcTool::check_lines() {
    Impl& im = *impl_;
    if (!im.book) return;
    const unsigned gen = ++im.book->lines_gen;
    std::set<uint32_t> voices;
    for (const LineRow& l : lines_)
        if (l.voice && !l.checked && voices.size() < kVoicesAtOnce) voices.insert(l.voice);
    if (voices.empty()) return;
    im.reader.post(kLinesJob, {}, [this, gen, book = im.book, voices = std::move(voices)](Gw2Dat*) -> ToolWorker::Done {
        std::map<uint32_t, PackVoice> state;
        for (uint32_t v : voices) {   // in order, so each sound bank is read once
            if (book->stop || book->lines_gen != gen) return {};
            state.emplace(v, book->pack.voice_state(v));
        }
        return [this, gen, book, state = std::move(state)] {
            if (book != impl_->book || book->lines_gen != gen) return;   // another NPC since
            for (LineRow& l : lines_)
                if (const auto it = state.find(l.voice); it != state.end()) l.state = it->second, l.checked = true;
            emit(Lines);
            check_lines();
        };
    });
}

std::string NpcTool::lines_note() const {
    if (!current()) return "Pick an NPC to see what it says";
    if (reading_ && !impl_->words) return "Reading the voice lines...";
    if (!impl_->facts) return "The voice lines are not read yet";
    return "The game file links no voice line to this NPC";
}

bool NpcTool::found_by_line() const {
    const NpcFinder::Row* r = current_row();
    return r && !lines_.empty() && lines_[0].found &&
           !impl_->finder->named_by(static_cast<uint32_t>(r - impl_->finder->rows().data()), asked_.text);
}

void NpcTool::open_use(int row) {
    if (row < 0 || row >= static_cast<int>(uses_.size()) || !uses_[row].file) return;
    navigate_to_file_id(uses_[row].file);
}

void NpcTool::stop_line() {
    ++impl_->sound_gen;   // one still being read is dropped
    impl_->worker.kill_timer(kSoundTimer);
    if (impl_->sounding) snd::unload();   // not stop(): nothing else may pick this clip up again
    impl_->sounding = false;
    line_ = -1;
}

void NpcTool::play_line(int row) {
    if (row < 0 || row >= static_cast<int>(lines_.size())) return;
    const bool again = row == line_;
    stop_line();
    emit(Lines);
    if (again) return;
    const LineRow& l = lines_[row];
    if (!l.voice) return set_status(pack_voice_reason(PackVoice::None));
    if (l.checked && l.state != PackVoice::Play) return set_status(pack_voice_reason(l.state));
    if (!impl_->book) return;
    line_ = row;
    emit(Lines);
    impl_->reader.post(kSoundJob, {}, [this, gen = impl_->sound_gen, book = impl_->book, voice = l.voice,
                                       player = snd::playback_generation()](Gw2Dat*) -> ToolWorker::Done {
        auto pcm = std::make_shared<snd::Pcm>();
        const bool ok = book->pack.decode(voice, *pcm);
        return [this, gen, ok, pcm, player] {
            if (gen != impl_->sound_gen) return;   // stopped, or another line since
            const bool ours = player == snd::playback_generation();   // else another view took the player
            if (!ok || !ours || !play_sound(std::move(*pcm))) {
                line_ = -1;
                emit(Lines);
                if (ours) set_status(ok ? "The sound device did not open." : "This sound could not be played.");
                return;
            }
            impl_->sounding = true;
            impl_->worker.set_timer(kSoundTimer, kSoundTickMs);
        };
    });
}

// ---- the preview -----------------------------------------------------------------------

void NpcTool::request_preview(bool at_once) {
    const npc::NpcRecord* n = current();
    const uint32_t id = n ? n->id : 0;
    if (id == preview_id_ && (id == 0 || preview_busy_ || impl_->model)) {
        impl_->worker.kill_timer(kRestTimer);   // back on the entry on show before the rest ended
        return;
    }
    if (at_once) {
        impl_->worker.kill_timer(kRestTimer);
        load_preview();
    } else {
        impl_->worker.set_timer(kRestTimer, kRestMs);
    }
}

void NpcTool::load_preview() {
    Impl& im = *impl_;
    const npc::NpcRecord* n = current();
    const unsigned gen = ++im.preview_gen;   // whatever is in flight is for another entry now
    clips_.clear();
    clip_ = -1;
    im.model.reset();
    preview_busy_ = false;
    preview_id_ = n ? n->id : 0;
    preview_note_.clear();
    fill_about();
    fill_skills();
    fill_uses();
    fill_lines();
    const auto nothing = [&](const char* why) {
        preview_note_ = why;
        if (surface_) surface_->set_model(nullptr);
        emit(Clips | Preview);
    };
    if (!n) return nothing("");
    if (!n->model && n->looks.empty()) return nothing("This NPC has no body model.");
    if (!surface_) return nothing("No preview: the 3D view could not be created.");
    if (!have_dat()) return nothing("Open Gw2.dat first - the models come from it.");
    const bool map = have_map();
    if (!n->model && !map) return nothing("The content map is not available - a race body is dressed from it.");

    preview_busy_ = true;
    preview_note_ = n->model ? "Loading model " + std::to_string(n->model) + "..." : "Dressing the " + body_words(n->race) + "...";
    emit(Clips | Preview);
    std::shared_ptr<MapReader> reader = map ? std::make_shared<MapReader>() : nullptr;
    im.worker.post(kPreviewJob, g_app->data_gw2.file_info.file_path,
                   [this, gen, rec = *n, reader](Gw2Dat* dat) mutable -> ToolWorker::Done {
                       npc::NpcModel m;
                       if (dat) m = npc::npc_model(*dat, rec, 0);   // what Open model shows (Export also keeps the body under armor, see whole_body())
                       if (m.model) fit_model_bounds(*m.model);     // a dressed race body comes without
                       else m.notes.push_back("the archive could not be opened");
                       reader.reset();
                       return [this, gen, m = std::move(m), rec = std::move(rec)]() mutable {
                           if (gen != impl_->preview_gen) return;   // the selection moved on
                           preview_busy_ = false;
                           impl_->model = m.model;
                           if (surface_) surface_->set_model(impl_->model);
                           if (!m.model) {
                               preview_note_ = "No preview: " + (m.notes.empty() ? std::string("nothing to show") : joined(m.notes));
                           } else {
                               const ModelSurface::Stats s = surface_ ? surface_->stats() : ModelSurface::Stats{};
                               preview_note_ = (rec.model ? "model " + std::to_string(rec.model)
                                                          : body_words(rec.race) + ", look 1 of " + std::to_string(rec.looks.size())) +
                                               " \xC2\xB7 " + grouped(static_cast<size_t>(s.meshes)) + " meshes \xC2\xB7 " +
                                               grouped(static_cast<size_t>(s.triangles)) + " triangles \xC2\xB7 " +
                                               grouped(static_cast<size_t>(s.joints)) + " joints";
                               if (!m.notes.empty()) preview_note_ += " \xC2\xB7 " + joined(m.notes);
                           }
                           if (status_ == kStillDressing)
                               set_status(m.model ? "The body is ready. Click Open model to see it in the main window."
                                                  : "The race body could not be built.");
                           fill_clips();
                           fill_uses();   // with the body's textures
                           emit(Clips | Preview);
                       };
                   });
}

void NpcTool::fill_clips() {
    clips_.clear();
    clip_ = -1;
    if (!impl_->model) return;
    for (const auto& c : impl_->model->animClips)
        clips_.push_back(ClipRow{c.name, npc::clip_group(c.name), static_cast<float>(c.duration)});
}

void NpcTool::play_clip(int row) {
    if (!surface_ || row < 0 || row >= static_cast<int>(clips_.size())) return;
    clip_ = row == clip_ ? -1 : row;
    surface_->play_clip(clip_);
    emit(Clips);
}

// ---- the actions -----------------------------------------------------------------------

// A body file opens in the main browser. A race-body NPC has none: the viewer gets the body
// the preview shows (dressed from its first look, what Export writes as body.glb).
void NpcTool::open_model() {
    const npc::NpcRecord* n = current();
    if (!n) return;
    if (n->model) {
        navigate_to_file_id(n->model);
        return;
    }
    if (n->looks.empty()) return set_status("This NPC has no body model.");
    if (!have_dat()) return set_status("Open Gw2.dat first - the models come from it.");
    if (preview_id_ != n->id || preview_busy_) return set_status(kStillDressing);
    if (!impl_->model) return set_status("The race body could not be built: " + preview_note_);
    npc::NpcRecord shown = *n;   // under the name the list shows
    if (const NpcFinder::Row* r = current_row(); r->has_name()) shown.name = r->name;
    show_made_model(std::make_shared<ModelPreview>(*impl_->model),   // the viewer's own copy
                    npc::title_of(shown), npc::made_note(shown));
    if (g_app->hwnd_main) SetForegroundWindow(GetAncestor(g_app->hwnd_main, GA_ROOT));
    set_status("Showing " + n->race + " look 1 of " + std::to_string(n->looks.size()) + " in the viewer");
}

std::string NpcTool::wear_blocker() const {
    const npc::NpcRecord* n = current();
    return n ? char_editor::npc_look_blocker(*n) : "Pick an NPC first.";
}

void NpcTool::wear(bool whole) {
    if (const std::string why = wear_blocker(); !why.empty()) return set_status(why);
    if (!have_dat()) return set_status("Open Gw2.dat first - the models come from it.");
    const npc::NpcRecord of = *current();   // opening a window runs messages
    const NpcFinder::Row* r = current_row();
    const std::string name = r && r->has_name() ? r->name : "NPC " + std::to_string(of.id);
    const ToolOpeners& o = tool_openers();
    if (o.char_editor && o.char_editor_npc && open_character_editor(core_window())) o.char_editor_npc(of, name, whole);
}

void NpcTool::set_whole_body(bool on) {
    if (on == whole_body_) return;
    whole_body_ = on;
    emit(Status);
}

std::string NpcTool::export_blocker() const {
    if (!current()) return "Select an NPC first.";
    if (!have_dat()) return "Open Gw2.dat first - the models come from it.";
    return {};
}

void NpcTool::export_to(const std::wstring& folder) {
    const npc::NpcRecord* n = current();
    if (const std::string why = export_blocker(); !why.empty()) return set_status(why);
    ++busy_;
    set_status("Exporting " + (n->codename.empty() ? std::to_string(n->id) : n->codename) + "...");
    const bool map = have_map();
    std::shared_ptr<MapReader> reader = map ? std::make_shared<MapReader>() : nullptr;
    const ExportJob job = begin_export_job(ExportOwner::Npc, "NPC export: " + (n->codename.empty() ? std::to_string(n->id) : n->codename), true);
    job->next("Saving the NPC and its textures");
    impl_->worker.post(0, g_app->data_gw2.file_info.file_path,
                       [this, rec = *n, folder, reader, job, whole = whole_body_, keep_far = model_export_far_copies()](Gw2Dat* dat) mutable -> ToolWorker::Done {
                           npc::ExportResult r;
                           npc::ExportOptions options;
                           options.hide_covered_body = !whole;
                           options.keep_far_copies = keep_far;
                           options.cancel = job->cancel_flag();
                           if (dat) r = npc::export_npc(*dat, rec, std::filesystem::path(folder), options);
                           else r.notes.push_back("the archive could not be opened");
                           reader.reset();
                           const bool cancelled = job->cancelled() && !r.ok;
                           job->finish();
                           return [this, cancelled, r = std::move(r)] {
                               --busy_;
                               if (cancelled && r.files.empty()) return set_status("Export cancelled. No file was saved.");
                               if (cancelled) return set_status("Export cancelled. The folder is not complete: " + wide_to_utf8(r.folder.wstring()));
                               set_status((r.ok ? "Exported to " : "Export failed: ") + wide_to_utf8(r.folder.wstring()) + " (" +
                                          std::to_string(r.files.size()) + " files, " + std::to_string(r.notes.size()) + " notes)" +
                                          (r.missingTextures.empty() ? "" : " " + exportgltf::texture_issue_summary(r.missingTextures) +
                                           " See manifest.json."));
                           };
                       });
}

void NpcTool::export_unity(HWND owner) {
    const npc::NpcRecord* n = current();
    if (const std::string why = export_blocker(); !why.empty()) return set_status(why);
    export_unity_npc(owner, *n, g_app->data_gw2.file_info.file_path, whole_body_,
                     [this, life = std::weak_ptr<int>(life_)](bool busy, const std::string& status) {
                         if (life.expired()) return;
                         busy_ += busy ? 1 : -1;
                         set_status(status);
                     });
}

// Fetches the minipets' names from the public API (no key) on a thread of its own.
void NpcTool::fetch_names() {
    if (impl_->cat->npcs.empty()) return set_status("No catalogue loaded yet.");
    const std::vector<uint32_t> ids = npc::minipet_ids(*impl_->cat);
    if (ids.empty()) return set_status("No minipet characters to name.");
    ++busy_;
    set_status("Fetching names from the GW2 API...");
    impl_->worker.run([this, ids]() -> ToolWorker::Done {
        std::map<uint32_t, std::string> names;
        std::string error;
        try {
            castlemist::character::WinHttpClient http;
            castlemist::character::Gw2Api api(http, "");
            names = api.names("minis", ids);
        } catch (const std::exception& e) {
            error = e.what();
        } catch (...) {
            error = "unknown error";
        }
        return [this, names = std::move(names), error = std::move(error)] {
            --busy_;
            if (!error.empty()) return set_status("Fetching names failed: " + error);
            auto cat = std::make_shared<npc::Catalogue>(*impl_->cat);
            const size_t named = npc::apply_names(*cat, names);
            const bool saved = npc::save(*cat, cache_file());
            impl_->cat = std::move(cat);
            rebuild_finder();
            set_status(saved ? "named " + std::to_string(named) + " NPCs" : std::string("names applied but cache not saved"));
        };
    });
}

} // namespace castlemist::ui::shell
