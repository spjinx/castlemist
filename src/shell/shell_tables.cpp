/// @file
/// @brief The shell's map list and collision manifest tables (shell_tables.h).

#include "shell_tables.h"

#include "shell_app.h"
#include "shown_text.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_portal.h"   // portal_number: "9,252"

#include <optional>
#include <string_view>
#include <vector>

namespace castlemist::shell {
namespace {

slint::SharedString ss(const std::string& s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

std::string count(size_t n) { return cm::portal_number(static_cast<int64_t>(n)); }

const char kMapNote[] =
    "Maps can share a name; the id and the type tell them apart. A wide window also shows the developers' word in gray. A type has a name only where the game's web API gives one. The API calls both 5 and 16 Public; the game keeps "
    "them apart.";

} // namespace

/// The map rows: one is made only when the list draws it.
class MapRowModel final : public slint::Model<MapRowItem> {
public:
    const cm::MapTable* table = nullptr;
    size_t row_count() const override { return table ? table->size() : 0; }
    std::optional<MapRowItem> row_data(size_t i) const override {
        if (!table || i >= table->size()) return std::nullopt;
        const auto& m = table->at(i);
        MapRowItem it{};
        it.id = ss(std::to_string(m.map_id));
        it.type_no = ss(std::to_string(m.type));
        it.type_name = castlemist::format::map_type_name(m.type);
        it.asset = m.name.empty() && !m.codename.empty();
        it.name = ss(it.asset ? m.codename : m.name);
        if (!it.asset) it.codename = ss(m.codename);
        if (m.file_id) {
            it.file = ss(std::to_string(m.file_id));
            it.file_link = cm::base_of_file_id(m.file_id) != 0;
        }
        if (!it.file_link) it.tip = ss(cm::map_row_tip(m, cm::map_names_status().empty()));
        return it;
    }
    void changed() { notify_reset(); }
};

/// The collision rows, likewise.
class CollisionRowModel final : public slint::Model<CollisionRowItem> {
public:
    const cm::CollisionTable* table = nullptr;
    size_t row_count() const override { return table ? table->size() : 0; }
    std::optional<CollisionRowItem> row_data(size_t i) const override {
        if (!table || i >= table->size()) return std::nullopt;
        const cm::CollisionRow& r = table->at(i);
        CollisionRowItem it{};
        it.name = ss(r.name);
        it.folder = ss(r.folder);
        it.model = ss(r.model);
        it.kind = ss(r.type);
        it.collision = ss(r.collision);
        it.model_link = r.model_base != 0;
        it.collision_link = r.collision_base != 0;
        return it;
    }
    void changed() { notify_reset(); }
};

TablesViewer::TablesViewer(App& app)
    : app_(app), map_model_(std::make_shared<MapRowModel>()), collision_model_(std::make_shared<CollisionRowModel>()) {
    map_model_->table = &maps_;
    collision_model_->table = &collisions_;
    const auto& v = app_.ui->global<TablesView>();
    v.set_maps(map_model_);
    v.set_map_types(type_items_);
    v.set_col_rows(collision_model_);

    v.on_map_filter_edited([this](slint::SharedString t) { set_map_filter(str(t)); });
    v.on_map_type_selected([this](int row) { select_map_type(row); });
    v.on_map_sort_by([this](int column) { sort_maps(column); });
    v.on_col_filter_edited([this](slint::SharedString t) { set_collision_filter(str(t)); });
    v.on_col_sort_by([this](int column) { sort_collisions(column); });
    v.on_map_open_file([this](int row) {
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([this, alive, row] {
            if (!alive.expired()) open_map_file(row);
        });
    });
    // Opening an entry closes this one (and its rows): from the event loop, not the click.
    auto later = [this](int row, bool collision) {
        const std::weak_ptr<bool> alive = alive_;
        slint::invoke_from_event_loop([this, alive, row, collision] {
            if (!alive.expired()) open_file(row, collision);
        });
    };
    v.on_col_open_model([later](int row) { later(row, false); });
    v.on_col_open_collision([later](int row) { later(row, true); });
}

TablesViewer::~TablesViewer() { shutdown(); }

void TablesViewer::shutdown() { alive_.reset(); }

void TablesViewer::clear() {
    if (kind_ == 0) return;
    // Where the user was, for a Back to this table.
    const auto& v = app_.ui->global<TablesView>();
    left_ = {base_, kind_ == 63 ? v.get_map_scroll_y() : v.get_col_scroll_y(),
             kind_ == 63 ? v.get_map_current() : v.get_col_current()};
    kind_ = 0;
    maps_.set({});
    collisions_.set({}, {});
    type_items_->set_vector(std::vector<MapTypeItem>{});
    map_model_->changed();
    collision_model_->changed();
}

void TablesViewer::entry_opened() { clear(); }

void TablesViewer::entry_applied(uint32_t base, int kind) {
    if (kind != 63 && kind != 64) {
        clear();
        return;
    }
    clear();
    const auto& v = app_.ui->global<TablesView>();
    kind_ = kind;
    base_ = base;
    // The table last left, opened again (Back from a file it links to): its search, sort
    // and place come back with it.
    const bool again = base != 0 && base == left_.base;
    v.set_error("");
    if (kind == 63) {
        castlemist::format::MapMetadata m = cm::table_map_metadata();
        if (!m.ok) v.set_error(ss(m.error));
        maps_.set(m.maps);
        cm::want_map_names();
        maps_.set_names(cm::map_names());
        std::vector<MapTypeItem> types;
        for (const cm::MapTypeCount& t : maps_.types()) {
            MapTypeItem it{};
            it.label = ss(t.label);
            it.count = ss(count(t.count));
            types.push_back(it);
        }
        type_items_->set_vector(std::move(types));
        if (!again) {
            map_filter_.clear();
            map_type_ = 0;
            map_column_ = cm::MapColumn::Id;
            map_descending_ = false;
        }
        v.set_map_filter(ss(map_filter_));
        v.set_map_note(kMapNote);
        show_maps(!again);
        if (again) {
            v.set_map_scroll_y(left_.scroll);
            v.set_map_current(left_.current);
        }
        return;
    }
    cm::CollisionDoc d = cm::table_collision_doc();
    if (!d.ok) v.set_error(ss(d.error));
    cm::CollisionLookup lookup;
    lookup.base_of = [](uint32_t id) { return cm::base_of_file_id(id); };
    lookup.type_of = [this](uint32_t base) { return type_of(base); };
    cat_seen_ = app_.cat.get();
    collisions_.set(d.entries, lookup);
    if (!again) {
        collision_filter_.clear();
        collision_column_ = cm::CollisionColumn::Path;
        collision_descending_ = false;
    }
    std::string note = "Click a file id to open that file. Type is what Castlemist finds in the model file.";
    if (d.dropped_paths) note += " " + count(d.dropped_paths) + " paths were not readable text and are left blank.";
    if (collisions_.missing()) note += " " + count(collisions_.missing()) + " rows name a file this archive does not have.";
    if (collisions_.scaled()) note += " " + count(collisions_.scaled()) + " rows also carry scale values (not shown).";
    v.set_col_filter(ss(collision_filter_));
    v.set_col_note(ss(note));
    v.set_col_status("");
    show_collisions(true);
    if (again) {
        v.set_col_scroll_y(left_.scroll);
        v.set_col_current(left_.current);
    }
}

void TablesViewer::catalog_changed() {
    if (kind_ == 63) {   // the map names need the index, which is here now
        cm::want_map_names();
        show_maps(false);
    }
    if (kind_ == 64) show_collisions(false);
}

void TablesViewer::names_changed() {
    if (kind_ != 63) return;
    maps_.set_names(cm::map_names());
    show_maps(false);
}

void TablesViewer::open_map_file(int row) {
    if (kind_ != 63 || row < 0 || static_cast<size_t>(row) >= maps_.size()) return;
    if (const uint32_t base = cm::base_of_file_id(maps_.at(static_cast<size_t>(row)).file_id)) app_.open_base(base);
}

std::string TablesViewer::type_of(uint32_t base) const {
    // Without an index the catalogue knows no file kinds: not known yet, not "not a model".
    if (!app_.cat || !app_.cat->indexed) return "";
    const auto it = app_.cat->row_of_base.find(base);
    if (it == app_.cat->row_of_base.end()) return "";
    // The words the Game Content Portal viewer uses for a model file.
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

// ------------------------------------------------------------- the maps --

void TablesViewer::show_maps(bool top) {
    const auto& v = app_.ui->global<TablesView>();
    const auto& types = maps_.types();
    if (map_type_ < 0 || static_cast<size_t>(map_type_) >= types.size()) map_type_ = 0;
    // The selected map stays selected when its name moves its row.
    const int current = top ? -1 : v.get_map_current();
    const bool selected = current >= 0 && static_cast<size_t>(current) < maps_.size();
    const uint32_t map_id = selected ? maps_.at(static_cast<size_t>(current)).map_id : 0;
    maps_.show(map_filter_, types.empty() ? -1 : types[static_cast<size_t>(map_type_)].type, map_column_, map_descending_);
    v.set_map_current(selected ? maps_.row_of(map_id) : -1);
    v.set_map_type(map_type_);
    v.set_map_sort(static_cast<int>(map_column_));
    v.set_map_descending(map_descending_);
    std::string summary = maps_.summary();
    const std::string status = cm::map_names_status();
    if (!status.empty()) summary += "  ·  " + status;
    v.set_map_summary(ss(summary));
    if (top) v.set_map_scroll_y(0);
    map_model_->changed();
}

void TablesViewer::set_map_filter(const std::string& text) {
    if (kind_ != 63) return;
    map_filter_ = text;
    show_maps(true);
}

void TablesViewer::select_map_type(int row) {
    if (kind_ != 63) return;
    map_type_ = row;
    show_maps(true);
}

void TablesViewer::sort_maps(int column) {
    if (kind_ != 63 || column < 0 || column > static_cast<int>(cm::MapColumn::File)) return;
    map_descending_ = column == static_cast<int>(map_column_) && !map_descending_;
    map_column_ = static_cast<cm::MapColumn>(column);
    show_maps(true);
}

// ------------------------------------------------- the collision manifest --

void TablesViewer::show_collisions(bool top) {
    const auto& v = app_.ui->global<TablesView>();
    // The catalogue came (or changed) after the file was read: the model types again.
    if (app_.cat.get() != cat_seen_) {
        cat_seen_ = app_.cat.get();
        collisions_.set_types([this](uint32_t base) { return type_of(base); });
    }
    collisions_.show(collision_filter_, collision_column_, collision_descending_);
    v.set_col_sort(static_cast<int>(collision_column_));
    v.set_col_descending(collision_descending_);
    v.set_col_summary(ss(collisions_.summary()));
    if (top) {
        v.set_col_current(-1);
        v.set_col_scroll_y(0);
    }
    collision_model_->changed();
}

void TablesViewer::set_collision_filter(const std::string& text) {
    if (kind_ != 64) return;
    collision_filter_ = text;
    show_collisions(true);
}

void TablesViewer::sort_collisions(int column) {
    if (kind_ != 64 || column < 0 || column > static_cast<int>(cm::CollisionColumn::Collision)) return;
    collision_descending_ = column == static_cast<int>(collision_column_) && !collision_descending_;
    collision_column_ = static_cast<cm::CollisionColumn>(column);
    show_collisions(true);
}

void TablesViewer::open_file(int row, bool collision) {
    if (kind_ != 64 || row < 0 || static_cast<size_t>(row) >= collisions_.size()) return;
    const cm::CollisionRow& r = collisions_.at(static_cast<size_t>(row));
    const uint32_t base = collision ? r.collision_base : r.model_base;
    if (!base) {
        app_.ui->global<TablesView>().set_col_status(
            ss("File " + (collision ? r.collision : r.model) + " is not in this archive."));
        return;
    }
    app_.open_base(base);
}

} // namespace castlemist::shell
