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

#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/shell_npc.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

#include <algorithm>
#include <atomic>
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
constexpr int kPreviewJob = 1;       // ToolWorker key: the newest preview replaces a queued one
constexpr int kWordsJob = 1, kLinesJob = 2, kSoundJob = 3;   // the reader's keys
constexpr UINT_PTR kRestTimer = 1, kSoundTimer = 2;
constexpr UINT kSoundTickMs = 150;
constexpr size_t kVoicesAtOnce = 8;
constexpr const char* kStillDressing = "The race body is still being dressed. Click Open model again once it is there.";
const std::string kDot = " \xC2\xB7 ";

std::filesystem::path cache_file() {
    return std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_catalogue.json");
}
std::filesystem::path facts_file() {
    return std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_facts.bin");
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
    if (e.container == "AMAT") return "Material";
    if (e.container == "CINP") return "Scene";
    if (!e.container.empty()) return "File (" + e.container + ")";
    return e.type.empty() ? "File" : e.type == "texture" ? "Texture" : "File (" + e.type + ")";
}

std::string one_line(std::string s) {
    for (char& c : s)
        if (c == '\n' || c == '\r') c = ' ';
    return s;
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
    std::shared_ptr<const NpcVoices> voices;
    std::shared_ptr<const NpcWords> words;
    std::shared_ptr<const std::unordered_map<uint32_t, std::string>> looks;   ///< a model's words, by file id
    std::shared_ptr<const NpcFinder> finder = std::make_shared<NpcFinder>(NpcFinder::Source{});
    std::vector<Body> bodies;         ///< the first holds every row found
    std::vector<uint32_t> ids;        ///< the NPC list's, for its anchor
    std::shared_ptr<Book> book;
    std::string book_dat, book_revision;   ///< the archive `book` reads
    std::shared_ptr<const ModelPreview> model;   // what the preview shows
    unsigned preview_gen = 0, words_gen = 0, sound_gen = 0;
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
    out.skills = static_cast<int>(r.npc->skills.size());
    out.lines = r.fact ? static_cast<int>(r.fact->lines.size()) : 0;
    out.named = r.has_name();
    return out;
}

// ---- the catalogue ---------------------------------------------------------------------

void NpcTool::start() {
    if (!have_dat() || !g_app->index_loaded) {
        set_status("Load a dat and its index first");
        return;
    }
    switch (ensure_content_map(impl_->worker.window())) {
    case CmapEnsure::Ready: begin_build(true); return;
    case CmapEnsure::Building:
    case CmapEnsure::Started: set_status("Building the content map... (one-time)"); return;
    default: set_status("Load a dat and its index first"); return;
    }
}

// Loads the JSON cache, or (use_cache false) builds the catalogue from the cntc packs. Everything
// the task reads is copied here on the UI thread: it touches neither g_app nor the open index DB.
void NpcTool::begin_build(bool use_cache) {
    const std::filesystem::path cache = cache_file();
    if (use_cache && std::filesystem::exists(cache)) {
        ++busy_;
        set_status("Loading the NPC catalogue cache...");
        impl_->worker.run([this, cache, rev = castlemist::db::bound_archive()]() -> ToolWorker::Done {
            std::optional<npc::Catalogue> cat = npc::load(cache, rev);
            return [this, cat = std::move(cat)]() mutable {
                --busy_;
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
    impl_->worker.run([this, cache, dat_path, entries, file_ids, container_of, reader]() mutable -> ToolWorker::Done {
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
        return [this, cat = std::move(cat)]() mutable {
            --busy_;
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
        s = grouped(all) + " NPCs" + kDot + grouped(im.cat->coverage().with_model) + " with a body model" + kDot +
            grouped(im.finder->named()) + " named";
        if (im.finder->locked()) s += kDot + grouped(im.finder->locked()) + " with a locked name";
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
    im.words.reset();
    // The scene files are listed here: the index belongs to this thread.
    std::vector<uint32_t> scenes;
    for (uint32_t b : castlemist::db::query_base_ids("", "CINP", 0, false, false, 1000000)) {
        const std::vector<uint32_t> f = get_by_file_id(g_app->data_gw2, b);
        if (!f.empty()) scenes.push_back(*std::min_element(f.begin(), f.end()));
    }
    reading_ = true;
    show_counts();
    im.reader.post(0, {}, [this, book = im.book, dat, revision, scenes = std::move(scenes), file = facts_file()](Gw2Dat*) -> ToolWorker::Done {
        const auto stop = [&] { return book->stop.load(); };
        std::shared_ptr<NpcFacts> facts;
        auto voices = std::make_shared<NpcVoices>();
        try {
            book->pack.open_voice_table(dat, stop);
            std::optional<NpcFacts> got = load_npc_facts(file, revision);
            if (!got && !stop()) {
                got = scan_npc_facts([&](uint32_t f) { return book->pack.read_file(f); }, scenes, stop);
                if (got) {
                    got->revision = revision;
                    // One with holes (the game had its file locked, perhaps) is read again next time.
                    if (!got->unread) save_npc_facts(*got, file);
                }
            }
            if (got) facts = std::make_shared<NpcFacts>(std::move(*got));
            *voices = NpcVoices(book->pack.read_file(kVoiceTableFile), book->pack.read_file(kVoiceVariantsFile));
        } catch (const std::exception& e) {
            book->error = e.what();
        }
        return [this, book, voices, facts] {
            if (book != impl_->book) return;   // another archive since
            if (!facts) {
                reading_ = false;
                show_counts();
                return set_status("The names and voice lines could not be read. " + book->error);
            }
            impl_->facts = facts;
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
        const auto words = std::make_shared<NpcWords>(read_npc_words(book->pack, *source.facts, *voices, stop));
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

void NpcTool::set_language(int pick) {
    if (pick < 0 || pick >= static_cast<int>(languages_.size()) || pick == language_) return;
    language_ = pick;
    emit(Status);
    read_words();
}

// ---- the lists -------------------------------------------------------------------------

void NpcTool::set_filter(const std::string& text) {
    if (text == filter_) return;
    filter_ = text;
    if (impl_->cat->npcs.empty()) return;
    refill();
    show_counts();
}

void NpcTool::set_named_only(bool on) {
    if (on == named_only_) return;
    named_only_ = on;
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
    const uint32_t sel = group_ >= 0 && group_ < static_cast<int>(groups_.size()) ? groups_[group_].key : anchor::kNoKey;
    const anchor::View view = view_of ? view_of(Creatures) : anchor::View{0, 26, 0};
    const uint32_t npc_before = npc_ >= 0 && npc_ < static_cast<int>(im.ids.size()) ? im.ids[npc_] : 0;

    const std::vector<NpcFinder::Row>& rows = im.finder->rows();
    std::vector<uint32_t> found = im.finder->find(filter_, named_only_);
    im.bodies.clear();
    if (!found.empty()) {
        std::unordered_map<uint32_t, size_t> at;
        for (uint32_t i : found) {
            const npc::NpcRecord& n = *rows[i].npc;
            const auto [it, fresh] = at.try_emplace(group_key(n.model, n.race), im.bodies.size());
            if (fresh) im.bodies.push_back({n.model, n.model ? std::string() : n.race, {}});
            im.bodies[it->second].rows.push_back(i);
        }
        std::sort(im.bodies.begin(), im.bodies.end(), [](const Impl::Body& a, const Impl::Body& b) {
            if (a.rows.size() != b.rows.size()) return a.rows.size() > b.rows.size();
            if (a.model != b.model) return a.model < b.model;
            return a.race < b.race;
        });
        im.bodies.insert(im.bodies.begin(), Impl::Body{0, {}, std::move(found)});
    }
    groups_.clear();
    for (size_t b = 0; b < im.bodies.size(); ++b) {
        const Impl::Body& body = im.bodies[b];
        GroupRow g{kAllKey, "All bodies", static_cast<int>(body.rows.size())};
        if (b) {
            g.key = group_key(body.model, body.race);
            g.label = npc::group_label(npc::Group{body.model, body.race, {}});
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
    const bool asked_for = !im.ids.empty() && filter_ == std::to_string(im.ids[0]);
    const bool same = same_group && !asked_for;
    const anchor::Result b = anchor::reanchor(ids_before, im.ids, same && npc_before ? npc_before : anchor::kNoKey, nview);
    npc_ = same ? b.selected_row : -1;
    scroll_[Npcs_] = same ? b.scroll : 0;
    if (npc_ < 0) {
        npc_ = im.ids.empty() ? -1 : 0;
        scroll_[Npcs_] = 0;
    }
    emit(Groups | Npcs);
    const npc::NpcRecord* n = current();
    if (n && n->id == preview_id_) {   // the same NPC, with other words
        fill_uses();
        fill_lines();
    }
    request_preview(false);
}

void NpcTool::select_group(int row) {
    if (row < 0 || row >= static_cast<int>(groups_.size()) || row == group_) return;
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
    npc_ = row;
    request_preview(at_once);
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
    const auto named = [](uint32_t type, const char* word, uint32_t id) {
        const std::string* name = cached_content_name(type, id);
        return (name && !name->empty() ? *name + kDot : std::string()) + word + " " + std::to_string(id);
    };
    file("Model", r->looks, n.model);
    file("Sound script", "", n.sound_script);
    if (have_map())
        for (uint32_t f : cmap::resolve_all(kCreature, n.id)) file(file_kind(f), "", f);
    // Two weapons or skills can share a file, so these rows are never left out as seen.
    for (const npc::Weapon& w : n.weapons) uses_.push_back({"Weapon", named(cmap::CONTENT_TYPE_ITEM, "item", w.item), w.model});
    for (uint32_t s : n.skills) {
        const std::vector<uint32_t> icons = have_map() ? cmap::resolve_all(kSkill, s) : std::vector<uint32_t>();
        uses_.push_back({"Skill", named(kSkill, "skill", s), icons.empty() ? 0 : icons.front()});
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
        for (const ModelMaterialCPU& m : im.model->materials) file("Material", "on the body", m.materialFile);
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
            l.found = im.finder->says(id, filter_);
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
                l.found = npc_has(s.text, filter_);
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
           !impl_->finder->named_by(static_cast<uint32_t>(r - impl_->finder->rows().data()), filter_);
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
    preview_note_ = n->model ? "Loading model " + std::to_string(n->model) + "..." : "Dressing the " + n->race + " body...";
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
                                                          : rec.race + " body, look 1 of " + std::to_string(rec.looks.size())) +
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
                       [this, rec = *n, folder, reader, job, whole = whole_body_](Gw2Dat* dat) mutable -> ToolWorker::Done {
                           npc::ExportResult r;
                           npc::ExportOptions options;
                           options.hide_covered_body = !whole;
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
