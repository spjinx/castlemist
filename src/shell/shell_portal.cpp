/// @file
/// @brief The shell's Game Content Portal viewer and content XML view (shell_portal.h).

#include "shell_portal.h"

#include "shell_app.h"
#include "shell_pane_viewers.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "text_view.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"
#include "castlemist/ui/shell_tools.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string_view>

namespace castlemist::shell {
namespace {

namespace fmt = castlemist::format;

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

const char kKindNote[] =
    "Kind is what Castlemist finds in each model file (as in the tree's Meshes and Skeletons). The portal file "
    "stores no kind: its type is 0 for every model. Its flag is 0 or 1; what the flag means is UNPROVEN.";

} // namespace

/// The model list: a row is named (the archive's name for the file) only when drawn.
class PortalModelModel final : public slint::Model<PortalModelItem> {
public:
    const std::vector<cm::PortalModelRow>* rows = nullptr;
    size_t row_count() const override { return rows ? rows->size() : 0; }
    std::optional<PortalModelItem> row_data(size_t i) const override {
        if (!rows || i >= rows->size()) return std::nullopt;
        const cm::PortalModelRow& r = (*rows)[i];
        PortalModelItem it{};
        it.id = ss(r.id);
        it.kind = ss(r.kind);
        it.name = ss(!r.name.empty() || !r.file_id ? r.name : cm::viewer_name_of_file(r.file_id));
        it.flags = ss(r.flags);
        it.permutation = ss(r.permutation);
        it.link = r.link;
        return it;
    }
    void changed() { notify_reset(); }
};

PortalViewer::PortalViewer(App& app) : app_(app), model_model_(std::make_shared<PortalModelModel>()) {
    model_model_->rows = &models_;
    const auto& v = app_.ui->global<PortalView>();
    v.set_maps(map_items_);
    v.set_starts(start_items_);
    v.set_redirects(redirect_items_);
    v.set_kinds(kind_items_);
    v.set_models(model_model_);
    if (app_.pane_viewers) {
        xml_slot_ = app_.pane_viewers->texts().add();
        v.set_xml_slot(xml_slot_);
    }

    v.on_filter_edited([this](slint::SharedString t) { set_filter(str(t)); });
    v.on_map_clicked([this](int row) { click_map(row); });
    v.on_start_clicked([this](int row) { click_start(row); });
    v.on_position_clicked([this](int row) {
        // The Map window opens a loop of its own: from the event loop, not the click.
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([this, alive, row] {
            if (!alive.expired()) click_position(row);
        });
    });
    v.on_redirect_clicked([this](int row) { click_redirect(row); });
    v.on_kind_selected([this](int tab) { select_kind(tab); });
    v.on_model_filter_edited([this](slint::SharedString t) { set_model_filter(str(t)); });
    v.on_model_clicked([](int) {});
    v.on_model_open([this](int row) {
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([this, alive, row] {
            if (!alive.expired()) open_model(row);
        });
    });
    v.on_map_file_open([this] {
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([this, alive] {
            if (!alive.expired()) open_map_file();
        });
    });
}

PortalViewer::~PortalViewer() { shutdown(); }

void PortalViewer::shutdown() {
    alive_.reset();
    // Cancel every worker first, then wait: each stops at its next pack.
    if (session_) session_->cancel();
    for (auto& r : retired_) r->cancel();
    *save_stop_ = true;
    session_.reset();
    retired_.clear();
    join_save();
}

void PortalViewer::join_save() {
    if (save_thread_.joinable()) save_thread_.join();
}

void PortalViewer::reap() {
    retired_.erase(std::remove_if(retired_.begin(), retired_.end(), [](const auto& r) { return r->finished(); }),
                   retired_.end());
}

void PortalViewer::ensure_session(const std::string& dat_path) {
    reap();
    // The map list belongs to one archive: the same path opened again is a new one.
    const uint64_t archive = cm::archive_generation();
    if (session_ && dat_path == dat_path_ && archive == session_archive_) return;
    if (session_) {
        // Its worker may be reading the content database: stopped, never waited for here.
        session_->cancel();
        retired_.push_back(std::move(session_));
    }
    pending_ = {};
    dat_path_ = dat_path;
    session_archive_ = archive;
    manifest_seen_ = maps_seen_ = nullptr;
    cm::PortalSession::Env env;
    const std::weak_ptr<bool> alive = alive_;
    env.post = [alive](std::function<void()> f) {
        slint::invoke_from_event_loop([alive, f = std::move(f)] {
            if (!alive.expired()) f();
        });
    };
    env.changed = [this] { sync(); };
    session_ = std::make_unique<cm::PortalSession>(std::move(env));
}

void PortalViewer::entry_opened() {
    open_ = false;
    pending_ = {};
    if (session_) session_->close();
    // The content XML goes with its entry: clearing the slot moves the text worker's
    // generation on, so an XML still being written for the old entry never lands.
    drop_xml();
}

void PortalViewer::drop_xml() {
    if (app_.pane_viewers && xml_slot_ >= 0) app_.pane_viewers->texts().clear(xml_slot_);
    xml_on_ = false;
    xml_bytes_.reset();
    xml_objects_.reset();
    xml_file_ = 0;
}

void PortalViewer::entry_applied(uint32_t, int kind) {
    // The content XML (kind 61): the pack's tables and objects, written on the text worker.
    if (kind == 61 && app_.pane_viewers && xml_slot_ >= 0) {
        const cm::ContentEntry e = cm::content_entry();
        if (e.ok && (e.bytes != xml_bytes_ || !xml_on_)) {
            xml_bytes_ = e.bytes;
            xml_objects_ = e.objects;
            xml_file_ = e.file_id;
            cm::TextOptions o;
            o.detect = false;
            o.lang = cm::TextLang::Xml;
            auto bytes = e.bytes;
            auto objects = e.objects;
            const uint32_t fid = e.file_id;
            app_.pane_viewers->texts().set_source(xml_slot_, [bytes, objects, fid] {
                std::wstring x = cm::content_xml(*bytes, *objects, fid);
                return x.empty() ? std::wstring(L"This content pack did not read as a cntc PackContent.") : x;
            }, o);
            app_.ui->global<PortalView>().set_xml_note(
                ss("XML of content pack " + std::to_string(e.file_id) + ": its tables, then " +
                   cm::portal_number(static_cast<int64_t>(e.objects->size())) +
                   " content objects with their strings and assets. Three tables Castlemist can't read yet are left out. "
                   "Save XML writes the whole text, even if this view is cut short."));
            xml_on_ = true;
        }
    } else if (xml_on_) {
        drop_xml();
    }

    const cm::PortalEntry e = cm::portal_entry();
    if (kind != 60 || !e.ok) {
        open_ = false;
        if (session_) session_->close();
        return;
    }
    ensure_session(e.dat_path);
    open_ = true;
    filter_.clear();
    model_filter_.clear();
    map_ = start_ = -1;
    kind_ = 0;
    pending_ = {};
    const auto& v = app_.ui->global<PortalView>();
    v.set_filter("");
    v.set_model_filter("");
    v.set_status("");
    v.set_map_scroll_y(0);
    v.set_model_scroll_y(0);
    manifest_seen_ = nullptr;
    session_->open(e.base, e.bytes);
    sync();
}

std::string PortalViewer::kind_of(uint32_t file_id) const {
    if (!file_id) return "none";
    const uint32_t base = cm::base_of_file_id(file_id);
    if (!base) return "not in archive";
    if (!app_.cat) return "";
    const auto it = app_.cat->row_of_base.find(base);
    if (it == app_.cat->row_of_base.end()) return "";
    switch (app_.cat->kind_of_row(it->second)) {
    case cm::Kind::MeshStatic: return "static";
    case cm::Kind::MeshAnimated: return "animated";
    case cm::Kind::Skeletons: return "skeleton";
    case cm::Kind::MeshMaterials: return "materials only";
    case cm::Kind::MeshEmpty: return "empty";
    case cm::Kind::Meshes: return "mesh";
    case cm::Kind::Animations:
    case cm::Kind::AnimSets: return "animation";
    default: return "not a model";
    }
}

const cm::PortalState* PortalViewer::state() const { return session_ ? &session_->state() : nullptr; }

bool PortalViewer::settled() const { return !session_ || (session_->idle() && !session_->state().loading); }

const fmt::PortalMap* PortalViewer::map() const {
    if (!session_ || !session_->state().manifest || map_ < 0) return nullptr;
    const auto& maps = session_->state().manifest->maps;
    return static_cast<size_t>(map_) < maps.size() ? &maps[static_cast<size_t>(map_)] : nullptr;
}

const fmt::PortalStart* PortalViewer::start() const {
    const fmt::PortalMap* m = map();
    if (!m || start_ < 0 || static_cast<size_t>(start_) >= m->starts.size()) return nullptr;
    return &m->starts[static_cast<size_t>(start_)];
}

void PortalViewer::sync() {
    if (!session_) return;
    const cm::PortalState& s = session_->state();
    const auto& v = app_.ui->global<PortalView>();
    v.set_loading(open_ && s.loading);
    if (s.manifest.get() != manifest_seen_) {
        manifest_seen_ = s.manifest.get();
        v.set_error(ss(s.manifest && !s.manifest->ok ? s.manifest->error : std::string()));
        rebuild_maps();
        // The first map with start points, as the reference shows a map at once.
        if (s.manifest && s.manifest->ok && map_ < 0 && !maps_.empty()) {
            int pick = 0;
            for (size_t i = 0; i < maps_.size(); ++i)
                if (!s.manifest->maps[static_cast<size_t>(maps_[i].map)].starts.empty()) {
                    pick = static_cast<int>(i);
                    break;
                }
            click_map(pick);
        }
    }
    if (s.maps.get() != maps_seen_) {
        maps_seen_ = s.maps.get();
        rebuild_maps();   // the codenames
        if (pending_.on && s.maps) {
            const PendingPosition p = pending_;
            pending_ = {};
            // Only for the archive and the entry it was clicked in; the map picked since
            // does not matter: the click named its own map.
            if (open_ && p.archive == cm::archive_generation() && p.archive == session_archive_ &&
                p.manifest == s.manifest.get())
                go_to(p.guid, p.position, p.radius);
        }
    }
    push_map_file();
}

void PortalViewer::names_changed() {
    if (!open_) return;
    rebuild_maps();
    push_map_file();
}

void PortalViewer::rebuild_maps() {
    const auto& v = app_.ui->global<PortalView>();
    maps_.clear();
    std::vector<PortalMapItem> items;
    const cm::PortalState* s = state();
    if (s && s->manifest && s->manifest->ok) {
        const auto manifest = s->manifest;
        const auto dir = s->maps;
        maps_ = cm::portal_map_rows(*manifest, filter_, [&](int i) {
            if (!dir) return std::string();
            const fmt::ContentMapRef* r = dir->find(manifest->maps[static_cast<size_t>(i)].guid);
            if (!r) return std::string();
            cm::want_map_names();
            const fmt::MapName* n = cm::map_names().by_id(r->data_id);
            return n && !n->name.empty() ? n->name + "  ·  " + r->codename : r->codename;
        });
        for (const cm::PortalMapRow& r : maps_) {
            PortalMapItem it{};
            it.label = ss(r.label);
            it.sub = ss(r.sub);
            it.codename = ss(r.codename);
            items.push_back(it);
        }
        v.set_summary(ss(cm::portal_summary(*manifest, maps_.size())));
    } else {
        v.set_summary("");
    }
    map_items_->set_vector(std::move(items));
    int row = -1;
    for (size_t i = 0; i < maps_.size(); ++i)
        if (maps_[i].map == map_) row = static_cast<int>(i);
    v.set_current_map(row);
}

void PortalViewer::set_filter(const std::string& text) {
    filter_ = text;
    rebuild_maps();
}

void PortalViewer::click_map(int row) {
    if (row < 0 || static_cast<size_t>(row) >= maps_.size()) return;
    map_ = maps_[static_cast<size_t>(row)].map;
    start_ = -1;
    kind_ = 0;
    app_.ui->global<PortalView>().set_current_map(row);
    show_map();
    // A map with one start point shows its models at once.
    if (const fmt::PortalMap* m = map(); m && m->starts.size() == 1) click_start(0);
}

void PortalViewer::show_map() {
    const auto& v = app_.ui->global<PortalView>();
    const fmt::PortalMap* m = map();
    const cm::PortalState* s = state();
    std::vector<PortalStartItem> starts;
    std::vector<PortalRedirectItem> redirects;
    if (m && s && s->manifest) {
        v.set_map_title(ss(fmt::portal_map_label(*s->manifest, *m)));
        v.set_map_note(ss(s->manifest->version >= 2
                              ? "The content database's GUID of this map (not a value stored in the map file). "
                                "Positions are in the map's own units: +X east, +Y north, up is -Z."
                              : "The map's id as this older manifest stores it. Positions are in the map's own units."));
        for (const cm::PortalStartRow& r : cm::portal_start_rows(*m, [this](uint32_t id) { return kind_of(id); })) {
            PortalStartItem it{};
            it.token = ss(r.token);
            it.position = ss(r.position);
            it.radius = ss(r.radius);
            it.total = ss(r.total);
            it.statics = ss(r.statics);
            it.animated = ss(r.animated);
            it.skeleton = ss(r.skeleton);
            it.other = ss(r.other);
            starts.push_back(it);
        }
        const auto rows = cm::portal_redirector_rows(*s->manifest, *m);
        for (size_t i = 0; i < rows.size(); ++i) {
            PortalRedirectItem it{};
            it.target = ss(rows[i].target);
            it.token = ss(rows[i].token);
            it.position = ss(rows[i].position);
            it.radius = ss(rows[i].radius);
            it.known = false;
            for (const fmt::PortalMap& other : s->manifest->maps)
                if (s->manifest->version >= 2 ? other.guid == m->redirectors[i].guid : other.map_id == m->redirectors[i].map_id)
                    it.known = true;
            redirects.push_back(it);
        }
    } else {
        v.set_map_title("");
        v.set_map_note("");
    }
    start_items_->set_vector(std::move(starts));
    redirect_items_->set_vector(std::move(redirects));
    v.set_current_start(start_);
    push_map_file();
    rebuild_models();
}

void PortalViewer::push_map_file() {
    const auto& v = app_.ui->global<PortalView>();
    const fmt::PortalMap* m = map();
    const cm::PortalState* s = state();
    if (!m || !s || !s->manifest || s->manifest->version < 2) {
        v.set_map_file(m ? "The map file is not known for this older manifest." : "");
        v.set_map_file_link(false);
        return;
    }
    if (s->maps_loading) {
        v.set_map_file(ss("Finding the map file: " + s->maps_progress));
        v.set_map_file_link(false);
    } else if (!s->maps) {
        v.set_map_file(ss(s->maps_error.empty() ? "Map file: click to look it up in the content database"
                                                : "Map file not found: " + s->maps_error));
        // A click reads the content database first, then opens the map.
        v.set_map_file_link(true);
    } else {
        const fmt::ContentMapRef* r = s->maps->find(m->guid);
        if (!r || !r->map_file_id) {
            v.set_map_file("No map object of the content database has this GUID.");
            v.set_map_file_link(false);
        } else {
            std::string t = "Map file " + std::to_string(r->map_file_id);
            const fmt::MapName* n = cm::map_names().by_id(r->data_id);
            if (n && !n->name.empty()) t += "  ·  " + n->name;
            if (!r->codename.empty()) t += "  ·  " + r->codename;
            if (r->data_id) t += "  ·  map id " + std::to_string(r->data_id);
            v.set_map_file(ss(t));
            v.set_map_file_link(true);
        }
    }
}

void PortalViewer::click_start(int row) {
    const fmt::PortalMap* m = map();
    if (!m || row < 0 || static_cast<size_t>(row) >= m->starts.size()) return;
    if (row != start_) {
        start_ = row;
        kind_ = 0;
        model_filter_.clear();
        app_.ui->global<PortalView>().set_model_filter("");
        app_.ui->global<PortalView>().set_model_scroll_y(0);
    }
    app_.ui->global<PortalView>().set_current_start(row);
    rebuild_models();
}

void PortalViewer::rebuild_models() {
    const auto& v = app_.ui->global<PortalView>();
    const fmt::PortalStart* s = start();
    std::vector<PortalKindItem> kinds;
    kind_values_.clear();
    models_.clear();
    if (s) {
        const cm::PortalKindOf kind_of_file = [this](uint32_t id) { return kind_of(id); };
        const cm::PortalTypeCounts c = cm::portal_type_counts(*s, kind_of_file);
        auto add = [&](const char* label, size_t n, const char* value) {
            if (*value && n == 0) return;
            PortalKindItem k{};
            k.label = label;
            k.count = ss(cm::portal_number(static_cast<int64_t>(n)));
            kinds.push_back(k);
            kind_values_.push_back(value);
        };
        add("All", c.total, "");
        add("Static", c.statics, "static");
        add("Animated", c.animated, "animated");
        add("Skeleton", c.skeleton, "skeleton");
        add("Other", c.other, "other");
        if (kind_ < 0 || static_cast<size_t>(kind_) >= kind_values_.size()) kind_ = 0;
        cm::PortalModelOptions o;
        o.filter = model_filter_;
        o.kind = kind_values_[static_cast<size_t>(kind_)];
        o.kind_of = kind_of_file;
        // Names cost a lookup each: made for every row only when the filter needs them.
        if (!model_filter_.empty()) o.name = cm::viewer_name_of_file;
        o.present = [](uint32_t id) { return cm::base_of_file_id(id) != 0; };
        models_ = cm::portal_model_rows(*s, o);
        v.set_models_title(ss(cm::portal_number(static_cast<int64_t>(s->models.size())) + " models loaded at start point " +
                              cm::portal_token(s->token) +
                              (models_.size() != s->models.size()
                                   ? "  (" + cm::portal_number(static_cast<int64_t>(models_.size())) + " shown)"
                                   : std::string())));
    } else {
        v.set_models_title("Models");
    }
    v.set_kind_note(kKindNote);
    kind_items_->set_vector(std::move(kinds));
    v.set_kind(kind_);
    v.set_current_model(-1);
    model_model_->changed();
}

void PortalViewer::select_kind(int tab) {
    kind_ = tab;
    rebuild_models();
}

void PortalViewer::set_model_filter(const std::string& text) {
    model_filter_ = text;
    rebuild_models();
}

void PortalViewer::open_model(int row) {
    if (row < 0 || static_cast<size_t>(row) >= models_.size()) return;
    const cm::PortalModelRow& r = models_[static_cast<size_t>(row)];
    const uint32_t base = r.file_id ? cm::base_of_file_id(r.file_id) : 0;
    if (!base) {
        app_.ui->global<PortalView>().set_status(ss("File " + r.id + " is not in this archive."));
        return;
    }
    app_.open_base(base);
}

void PortalViewer::click_position(int row) {
    const fmt::PortalMap* m = map();
    if (!m || !session_ || row < 0 || static_cast<size_t>(row) >= m->starts.size()) return;
    const cm::PortalState& s = session_->state();
    const auto& v = app_.ui->global<PortalView>();
    const fmt::PortalStart& st = m->starts[static_cast<size_t>(row)];
    if (!s.maps) {
        // The content database is read once, on the worker; the click goes on after,
        // with what it named now (a map picked meanwhile changes nothing).
        pending_ = {};
        pending_.on = true;
        pending_.archive = cm::archive_generation();
        pending_.manifest = s.manifest.get();
        pending_.guid = m->guid;
        for (int k = 0; k < 3; ++k) pending_.position[k] = st.position[k];
        pending_.radius = st.radius;
        if (!s.maps_loading) {
            session_->load_maps(cm::portal_dat_source());
            if (!s.maps_loading) {
                pending_ = {};
                v.set_status(ss(s.maps_error));
            }
        }
        push_map_file();
        return;
    }
    go_to(m->guid, st.position, st.radius);
}

void PortalViewer::go_to(const fmt::ContentGuid& guid, const float pos[3], float radius) {
    if (!session_ || !session_->state().maps) return;
    const auto& v = app_.ui->global<PortalView>();
    const fmt::ContentMapRef* r = session_->state().maps->find(guid);
    if (!r || !r->map_file_id) {
        v.set_status("The content database names no map file for this GUID, so the Map window cannot open it.");
        return;
    }
    if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2]) || !std::isfinite(radius)) {
        v.set_status("This start point has no usable position.");
        return;
    }
    if (fmt::content_map_spot_unavailable(*r, pos)) {
        v.set_status(ss("This spot is not available: the content database names map " + std::to_string(r->map_file_id) +
                        (r->codename.empty() ? std::string() : " (" + r->codename + ")") +
                        ", a small placeholder map, and the start point lies outside it."));
        return;
    }
    v.set_status(ss("Opening map " + std::to_string(r->map_file_id) + " at " + cm::portal_position(pos) + "…"));
    cm::map_open_at(r->map_file_id, pos, radius);
}

void PortalViewer::open_map_file() {
    const fmt::PortalMap* m = map();
    if (!m || !session_) return;
    const cm::PortalState& s = session_->state();
    if (!s.maps) {
        if (!s.maps_loading) session_->load_maps(cm::portal_dat_source());
        push_map_file();
        return;
    }
    const uint32_t file = session_->map_file(m->guid);
    const uint32_t base = file ? cm::base_of_file_id(file) : 0;
    if (base) app_.open_base(base);
}

void PortalViewer::click_redirect(int row) {
    const fmt::PortalMap* m = map();
    const cm::PortalState* s = state();
    if (!m || !s || !s->manifest || row < 0 || static_cast<size_t>(row) >= m->redirectors.size()) return;
    const fmt::PortalRedirector& r = m->redirectors[static_cast<size_t>(row)];
    for (size_t i = 0; i < s->manifest->maps.size(); ++i) {
        const fmt::PortalMap& other = s->manifest->maps[i];
        if (s->manifest->version >= 2 ? other.guid != r.guid : other.map_id != r.map_id) continue;
        filter_.clear();
        app_.ui->global<PortalView>().set_filter("");
        rebuild_maps();
        for (size_t k = 0; k < maps_.size(); ++k)
            if (maps_[k].map == static_cast<int>(i)) click_map(static_cast<int>(k));
        return;
    }
}

void PortalViewer::show_content_xml(bool on) {
    cm::set_content_xml_view(on);
    app_.refresh_viewer();
    entry_applied(app_.applied_base, app_.view_kind);
}

void PortalViewer::save_content_xml() {
    if (saving()) {
        app_.ui->set_status_task("Still saving the last XML file.");
        return;
    }
    const cm::ContentEntry e = cm::content_entry();   // shared with the XML view: no copy when it has one
    if (!e.ok) return;
    const std::wstring filter = std::wstring(L"XML (*.xml)") + L'\0' + L"*.xml" + L'\0' + L"All files" + L'\0' + L"*.*" + L'\0' + L'\0';
    const auto path = cm::pick_save_file(app_.top, L"Save the content pack as XML", filter.c_str(), L"xml",
                                         cm::file_safe_name(L"cntc_" + std::to_wstring(e.file_id) + L".xml"));
    if (!path) return;
    join_save();   // the last one has finished: saving() said so
    *save_busy_ = true;
    *save_stop_ = false;
    app_.ui->set_status_task("Writing the XML…");
    const std::weak_ptr<bool> alive = alive_;
    App* app = &app_;
    // Built straight as UTF-8 on this thread; the file is written only once all of it
    // was made, so a failure never replaces a good file with an empty one.
    save_thread_ = std::thread([e, target = std::filesystem::path(*path), alive, app, busy = save_busy_, stop = save_stop_] {
        std::string msg;
        try {
            const cm::ContentXmlFile f = cm::content_xml_utf8(*e.bytes, *e.objects, e.file_id, cm::kContentXmlFileBytes, stop.get());
            if (f.stopped) {
                // Closing: nothing to say.
            } else if (!f.ok) {
                msg = "The XML was not saved: this content pack did not read.";
            } else if (f.cut) {
                msg = "The XML was not saved: it would pass " + cm::portal_number(static_cast<int64_t>(cm::kContentXmlFileBytes >> 20)) +
                      " MB.";
            } else {
                std::string why;
                bool published = false;
                const bool ok = castlemist::core::write_atomic(target, reinterpret_cast<const uint8_t*>(f.utf8.data()),
                                                               f.utf8.size(), why, {}, &published);
                msg = ok ? "Saved the XML (" + cm::portal_number(static_cast<int64_t>(f.utf8.size())) + " bytes)."
                         : "The XML was not saved: " + why;
            }
        } catch (const std::exception& ex) {
            msg = std::string("The XML was not saved: ") + ex.what();
        }
        *busy = false;
        if (msg.empty()) return;
        slint::invoke_from_event_loop([alive, app, msg] {
            if (!alive.expired()) app->ui->set_status_task(ss(msg));
        });
    });
}

} // namespace castlemist::shell
