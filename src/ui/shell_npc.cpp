/// @file
/// @brief The NPC catalogue behind the shell's window (castlemist/ui/shell_npc.h).
///
/// The catalogue's loading, naming and exporting are the classic dialog's
/// (npc_dialog.cpp), statement for statement where they can be; they differ in
/// where they run (the tool's worker instead of the UI thread behind a wait
/// cursor) and in how results come back (ToolWorker instead of posted pointers).

#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/shell_npc.h"

#include "detail/app_state.h"
#include "detail/tool_worker.h"
#include "detail/unity_export.h"

#include <algorithm>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <map>
#include <optional>
#include <unordered_map>

#include "castlemist/character/gw2_api.h"
#include "castlemist/character/http.h"
#include "castlemist/npc/browse.h"
#include "castlemist/npc/export.h"
#include "castlemist/npc/tokens.h"
#include "castlemist/ui/model_surface.h"

namespace castlemist::ui::shell {
namespace {

namespace npc = castlemist::npc;

constexpr int kPreviewJob = 1;       // ToolWorker key: the newest preview replaces a queued one
constexpr UINT_PTR kRestTimer = 1;

std::filesystem::path cache_file() {
    return std::filesystem::path(cmap_cache_path()).replace_filename(L"npc_catalogue.json");
}

npc::SkillName skill_names() {
    return [](uint32_t id) {
        const std::string* n = cached_content_name(64, id);   // content type 64 = /v2/skills
        return n ? *n : std::string();
    };
}

// A creature's key for the list anchor: its model's fileId, or its race's hash with the
// top bit set (never anchor::kNoKey).
uint32_t group_key(const npc::Group& g) {
    if (g.model) return g.model & 0x7fffffffu;
    uint32_t h = 2166136261u;
    for (unsigned char c : g.race) h = (h ^ c) * 16777619u;
    return 0x80000000u | (h & 0x7ffffffeu);
}

// Holds the shared content map for as long as a job that reads it exists, run or not.
struct MapReader {
    MapReader() { acquire_content_map_reader(); }
    ~MapReader() { release_content_map_reader(); }
    MapReader(const MapReader&) = delete;
    MapReader& operator=(const MapReader&) = delete;
};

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

// A row of the NPC list, with the classic list's stand-in for a mini that has no name yet.
NpcTool::NpcRow npc_row(const npc::NpcRecord& n) {
    return NpcTool::NpcRow{n.id,
                           n.name.empty() ? (n.minipet ? "(mini " + std::to_string(n.minipet) + ")" : std::string()) : n.name,
                           n.codename, n.race, static_cast<int>(n.weapons.size()), static_cast<int>(n.skills.size())};
}

} // namespace

struct NpcTool::Impl {
    npc::Catalogue cat;
    std::vector<npc::Group> groups;   // point into cat
    std::shared_ptr<const ModelPreview> model;   // what the preview shows
    unsigned preview_gen = 0;
    ToolWorker worker;                // last: its results use everything above
};

NpcTool::NpcTool(HWND top) : impl_(std::make_unique<Impl>()) {
    if (top) surface_ = ModelSurface::create(top);
    impl_->worker.on_timer = [this](UINT_PTR id) {
        if (id == kRestTimer) load_preview();
    };
    impl_->worker.on_content_map = [this] {
        if (content_map_current()) begin_build(true);
        else set_status("The content map build failed - see the chat-link decoder.");
    };
}

NpcTool::~NpcTool() = default;

void NpcTool::emit(unsigned changes) {
    if (on_change) on_change(changes);
}

void NpcTool::set_status(std::string s) {
    status_ = std::move(s);
    emit(Status);
}

const npc::NpcRecord* NpcTool::current() const {
    const std::vector<npc::Group>& g = impl_->groups;
    if (group_ < 0 || group_ >= static_cast<int>(g.size()) || npc_ < 0 || npc_ >= static_cast<int>(g[group_].npcs.size()))
        return nullptr;
    return g[group_].npcs[npc_];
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
        impl_->worker.run([this, cache]() -> ToolWorker::Done {
            std::optional<npc::Catalogue> cat = npc::load(cache);
            return [this, cat = std::move(cat)]() mutable {
                --busy_;
                if (!cat) return begin_build(false);   // unreadable cache: rebuild
                set_catalogue(std::move(*cat), true);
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
    // container_of for exactly the assets of the type-67 (character) objects, resolved here because
    // the Gw2Dat and the index DB belong to the UI thread.
    auto containers = std::make_shared<std::unordered_map<uint32_t, std::string>>();
    for (const castlemist::cmap::ContentRef& ref : castlemist::cmap::objects()) {
        if (ref.type != 67) continue;
        for (uint32_t fid : castlemist::cmap::resolve_all(67, ref.id)) {
            if (containers->count(fid)) continue;
            uint32_t b = get_by_base_id(g_app->data_gw2, fid);
            (*containers)[fid] = b ? castlemist::db::lookup(b).container : std::string();
        }
    }
    const std::string dat_path = g_app->data_gw2.file_info.file_path;
    ++busy_;
    set_status("Building the NPC catalogue from the dat... (one-time)");
    // Hold the shared map for the whole build so a rebuild can't clear it under the task.
    auto reader = std::make_shared<MapReader>();
    impl_->worker.run([this, cache, dat_path, entries, file_ids, containers, reader]() mutable -> ToolWorker::Done {
        auto container_of = [&](uint32_t fid) {
            auto it = containers->find(fid);
            return it == containers->end() ? std::string() : it->second;
        };
        npc::Catalogue cat;
        try {
            cat = npc::build_catalogue(dat_path, entries, file_ids, container_of, nullptr);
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
            set_catalogue(std::move(cat), false);
        };
    });
}

void NpcTool::set_catalogue(npc::Catalogue catalogue, bool from_cache) {
    Impl& im = *impl_;
    im.groups.clear();   // they point into the catalogue being replaced
    im.cat = std::move(catalogue);
    refill();
    if (im.cat.npcs.empty() && !im.cat.warnings.empty()) {
        set_status(im.cat.warnings.front());
        return;
    }
    const npc::Coverage c = im.cat.coverage();
    char st[300];
    std::snprintf(st, sizeof st,
                  "%zu NPCs \xC2\xB7 %zu with a body model \xC2\xB7 %zu with a race \xC2\xB7 %zu with weapons \xC2\xB7 %zu with skills (%s)",
                  c.npcs, c.with_model, c.with_race, c.with_weapons, c.with_skills,
                  from_cache ? "cached" : "built from the dat");
    set_status(st);
}

// ---- the lists -------------------------------------------------------------------------

void NpcTool::set_filter(const std::string& text) {
    if (text == filter_) return;
    filter_ = text;
    if (!impl_->cat.npcs.empty()) refill();
}

// The creatures after a new filter, new names or a new catalogue. The selected creature
// and the view stay on their entries; a creature the filter dropped gives way to the first.
void NpcTool::refill() {
    Impl& im = *impl_;
    std::vector<uint32_t> before, after;
    for (const GroupRow& g : groups_) before.push_back(g.key);
    const uint32_t sel = group_ >= 0 && group_ < static_cast<int>(groups_.size()) ? groups_[group_].key : anchor::kNoKey;
    const anchor::View view = view_of ? view_of(Creatures) : anchor::View{0, 26, 0};
    const uint32_t npc_before = current() ? current()->id : 0;

    im.groups = npc::group_creatures(im.cat, filter_, skill_names());
    groups_.clear();
    for (const npc::Group& g : im.groups) {
        groups_.push_back(GroupRow{group_key(g), npc::group_label(g), static_cast<int>(g.npcs.size())});
        after.push_back(groups_.back().key);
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
    std::vector<uint32_t> nb, na;
    for (const NpcRow& r : npcs_) nb.push_back(r.id);
    const anchor::View nview = view_of ? view_of(Npcs_) : anchor::View{0, 26, 0};
    npcs_.clear();
    if (group_ >= 0)
        for (const npc::NpcRecord* n : im.groups[group_].npcs) {
            npcs_.push_back(npc_row(*n));
            na.push_back(n->id);
        }
    const anchor::Result b = anchor::reanchor(nb, na, same_group && npc_before ? npc_before : anchor::kNoKey, nview);
    npc_ = same_group ? b.selected_row : -1;
    scroll_[Npcs_] = same_group ? b.scroll : 0;
    if (npc_ < 0) {
        npc_ = npcs_.empty() ? -1 : 0;
        scroll_[Npcs_] = 0;
    }
    emit(Groups | Npcs);
    request_preview(false);
}

void NpcTool::select_group(int row) {
    if (row < 0 || row >= static_cast<int>(groups_.size()) || row == group_) return;
    group_ = row;
    npcs_.clear();
    for (const npc::NpcRecord* n : impl_->groups[group_].npcs)
        npcs_.push_back(npc_row(*n));
    npc_ = npcs_.empty() ? -1 : 0;
    scroll_[Npcs_] = 0;
    emit(Npcs);
    request_preview(false);
}

void NpcTool::select_npc(int row, bool at_once) {
    if (row < 0 || row >= static_cast<int>(npcs_.size())) return;
    npc_ = row;
    request_preview(at_once);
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
    const auto nothing = [&](const char* why) {
        preview_note_ = why;
        if (surface_) surface_->set_model(nullptr);
        emit(Clips | Preview);
    };
    if (!n) return nothing("");
    if (!n->model && n->looks.empty()) return nothing("This NPC has no body model.");
    if (!surface_) return nothing("No preview: the 3D view could not be created.");
    if (!have_dat()) return nothing("Open Gw2.dat first - the models come from it.");
    const bool map = content_map_current() && !content_map_building();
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
                           fill_clips();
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
    if (preview_id_ != n->id || preview_busy_) return set_status("The race body is still being dressed - Open model shows it once it is there.");
    if (!impl_->model) return set_status("The race body could not be built: " + preview_note_);
    ExtractedEntry e;
    e.kind = PreviewKind::Model;
    e.model = std::make_shared<ModelPreview>(*impl_->model);   // the viewer's own copy
    apply_extracted_entry(UINT32_MAX, std::move(e));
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
    const bool map = content_map_current() && !content_map_building();
    std::shared_ptr<MapReader> reader = map ? std::make_shared<MapReader>() : nullptr;
    const ExportJob job = begin_export_job(ExportOwner::Npc, "NPC export: " + (n->codename.empty() ? std::to_string(n->id) : n->codename), false);
    job->next("Saving the NPC and its textures");
    impl_->worker.post(0, g_app->data_gw2.file_info.file_path,
                       [this, rec = *n, folder, reader, job, whole = whole_body_](Gw2Dat* dat) mutable -> ToolWorker::Done {
                           npc::ExportResult r;
                           npc::ExportOptions options;
                           options.hide_covered_body = !whole;
                           if (dat) r = npc::export_npc(*dat, rec, std::filesystem::path(folder), options);
                           else r.notes.push_back("the archive could not be opened");
                           reader.reset();
                           job->finish();
                           return [this, r = std::move(r)] {
                               --busy_;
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
    if (impl_->cat.npcs.empty()) return set_status("No catalogue loaded yet.");
    const std::vector<uint32_t> ids = npc::minipet_ids(impl_->cat);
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
            const size_t named = npc::apply_names(impl_->cat, names);
            const bool saved = npc::save(impl_->cat, cache_file());
            refill();
            set_status(saved ? "named " + std::to_string(named) + " NPCs" : std::string("names applied but cache not saved"));
        };
    });
}

} // namespace castlemist::ui::shell
