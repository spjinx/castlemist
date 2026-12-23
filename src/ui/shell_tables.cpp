/// @file
/// @brief The map list and collision manifest tables (castlemist/ui/shell_tables.h).

#include "castlemist/ui/shell_tables.h"

#include <algorithm>
#include <map>
#include <numeric>

#include <nlohmann/json.hpp>

#include "detail/app_state.h"

#include "castlemist/core/packfile.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/ui/shell_portal.h"   // portal_number: "9,252"

namespace castlemist::ui::shell {
namespace {

namespace fmt = castlemist::format;

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}

std::string count_text(size_t n) { return portal_number(static_cast<int64_t>(n)); }

/// Every row in file order, then sorted by @p less (a strict order on row numbers);
/// rows that compare equal keep the file's order, ascending or descending.
template <class Less>
void sort_rows(std::vector<uint32_t>& order, bool descending, Less less) {
    std::stable_sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return descending ? less(b, a) : less(a, b); });
}

} // namespace

// ------------------------------------------------------------- the maps --

std::string map_type_label(uint8_t type) {
    const char* name = fmt::map_type_name(type);
    return *name ? std::string(name) : "Type " + std::to_string(type);
}

void MapTable::set(const std::vector<fmt::MapMetadataEntry>& maps) {
    maps_.clear();
    named_ = 0;
    std::map<int, size_t> counts;
    for (const fmt::MapMetadataEntry& m : maps) {
        MapRow r;
        r.map_id = m.map_id;
        r.type = m.type;
        maps_.push_back(std::move(r));
        ++counts[m.type];
    }
    types_.clear();
    types_.push_back({-1, "All", maps_.size()});
    for (const auto& [type, n] : counts) {
        const char* name = fmt::map_type_name(static_cast<uint8_t>(type));
        types_.push_back({type, *name ? std::to_string(type) + " " + name : "Type " + std::to_string(type), n});
    }
    show({}, -1, MapColumn::Id, false);
}

void MapTable::set_names(const fmt::MapNames& names) {
    named_ = 0;
    for (MapRow& r : maps_) {
        const fmt::MapName* m = names.by_id(r.map_id);
        r.name = m ? m->name : std::string();
        r.codename = m ? m->codename : std::string();
        r.file_id = m ? m->file_id : 0;
        if (!r.name.empty()) ++named_;
    }
}

void MapTable::show(const std::string& filter, int type, MapColumn column, bool descending) {
    const std::string needle = lower(filter);
    order_.clear();
    for (size_t i = 0; i < maps_.size(); ++i) {
        const MapRow& m = maps_[i];
        if (type >= 0 && m.type != type) continue;
        if (!needle.empty() && std::to_string(m.map_id).find(needle) == std::string::npos &&
            lower(m.name).find(needle) == std::string::npos && lower(m.codename).find(needle) == std::string::npos &&
            (!m.file_id || std::to_string(m.file_id).find(needle) == std::string::npos) &&
            lower(map_type_label(m.type)).find(needle) == std::string::npos)
            continue;
        order_.push_back(static_cast<uint32_t>(i));
    }
    // The file's own order first, so equal cells stay in it.
    sort_rows(order_, descending, [&](uint32_t a, uint32_t b) {
        const MapRow& x = maps_[a];
        const MapRow& y = maps_[b];
        switch (column) {
        case MapColumn::Type: return x.type < y.type;
        case MapColumn::File: return x.file_id < y.file_id;
        case MapColumn::Name:
            // The game's names, then the developers', then none.
            if (x.name.empty() != y.name.empty()) return y.name.empty();
            if (x.name.empty() && x.codename.empty() != y.codename.empty()) return y.codename.empty();
            return x.name.empty() ? lower(x.codename) < lower(y.codename) : lower(x.name) < lower(y.name);
        case MapColumn::TypeName: {
            // Types without a name go after the named ones, by number.
            const std::string p = fmt::map_type_name(x.type), q = fmt::map_type_name(y.type);
            if (p.empty() != q.empty()) return q.empty();
            return p != q ? p < q : x.type < y.type;
        }
        default: return x.map_id < y.map_id;
        }
    });
}

int MapTable::row_of(uint32_t map_id) const {
    for (size_t i = 0; i < order_.size(); ++i)
        if (maps_[order_[i]].map_id == map_id) return static_cast<int>(i);
    return -1;
}

std::string map_row_tip(const MapRow& m, bool files_known) {
    if (m.file_id) return "Map file " + std::to_string(m.file_id) + " is not in this Gw2.dat.";
    return files_known ? "No map file is known for this map." : "No map file is known yet.";
}

std::string MapTable::summary() const {
    const std::string all = count_text(maps_.size()) + (maps_.size() == 1 ? " map" : " maps");
    return order_.size() == maps_.size() ? all : count_text(order_.size()) + " of " + all;
}

// ------------------------------------------------- the collision manifest --

void CollisionTable::set(const std::vector<fmt::CollisionManifestEntry>& entries, const CollisionLookup& lookup) {
    rows_.clear();
    search_.clear();
    sort_name_.clear();
    rows_.reserve(entries.size());
    search_.reserve(entries.size());
    sort_name_.reserve(entries.size());
    missing_ = scaled_ = 0;
    for (const fmt::CollisionManifestEntry& e : entries) {
        CollisionRow r;
        const size_t cut = e.asset_path.find_last_of("\\/");
        r.name = cut == std::string::npos ? e.asset_path : e.asset_path.substr(cut + 1);
        r.folder = cut == std::string::npos ? std::string() : e.asset_path.substr(0, cut + 1);
        r.model_id = e.model_file_id;
        r.collision_id = e.collision_file_id;
        r.model = r.model_id ? std::to_string(r.model_id) : "none";
        r.collision = r.collision_id ? std::to_string(r.collision_id) : "none";
        if (lookup.base_of) {
            r.model_base = r.model_id ? lookup.base_of(r.model_id) : 0;
            r.collision_base = r.collision_id ? lookup.base_of(r.collision_id) : 0;
        }
        if (r.model_base && lookup.type_of) r.type = lookup.type_of(r.model_base);
        r.scales = e.scales.size();
        if ((r.model_id && !r.model_base) || (r.collision_id && !r.collision_base)) ++missing_;
        if (r.scales) ++scaled_;
        search_.push_back(lower(e.asset_path));
        sort_name_.push_back(lower(r.name));
        rows_.push_back(std::move(r));
    }
    show({}, CollisionColumn::Path, false);
}

void CollisionTable::set_types(const std::function<std::string(uint32_t base)>& type_of) {
    for (CollisionRow& r : rows_) r.type = r.model_base && type_of ? type_of(r.model_base) : std::string();
}

void CollisionTable::show(const std::string& filter, CollisionColumn column, bool descending) {
    const std::string needle = lower(filter);
    order_.clear();
    order_.reserve(rows_.size());
    for (size_t i = 0; i < rows_.size(); ++i) {
        const CollisionRow& r = rows_[i];
        if (!needle.empty() && search_[i].find(needle) == std::string::npos && r.model.find(needle) == std::string::npos &&
            r.collision.find(needle) == std::string::npos && r.type.find(needle) == std::string::npos)
            continue;
        order_.push_back(static_cast<uint32_t>(i));
    }
    sort_rows(order_, descending, [&](uint32_t a, uint32_t b) {
        switch (column) {
        case CollisionColumn::Name: return sort_name_[a] < sort_name_[b];
        case CollisionColumn::Model: return rows_[a].model_id < rows_[b].model_id;
        case CollisionColumn::Type: return rows_[a].type < rows_[b].type;
        case CollisionColumn::Collision: return rows_[a].collision_id < rows_[b].collision_id;
        default: return search_[a] < search_[b];
        }
    });
}

std::string CollisionTable::summary() const {
    if (order_.size() == rows_.size())
        return count_text(rows_.size()) + (rows_.size() == 1 ? " model with collision" : " models with collision");
    return count_text(order_.size()) + " of " + count_text(rows_.size()) + (rows_.size() == 1 ? " model" : " models");
}

CollisionDoc read_collision_doc(const std::vector<uint8_t>& bytes, const nlohmann::json* tpl) {
    CollisionDoc d;
    if (!castlemist::core::is_packfile(bytes, "cmaC")) {
        d.error = "This is not a collision manifest (cmaC).";
        return d;
    }
    if (!tpl) {
        d.error = "This table needs the struct template (gw2_packfile.json). Set it up in Data Status, then open the entry again.";
        return d;
    }
    switch (fmt::read_collision_manifest(bytes, *tpl, d.entries, &d.dropped_paths)) {
    case fmt::CollisionManifestRead::Ok:
        d.ok = true;
        break;
    case fmt::CollisionManifestRead::NotManifest:
        d.error = "This file has no model list (no main chunk).";
        break;
    case fmt::CollisionManifestRead::Unsupported:
        d.error = "The struct template does not describe this file. Make a new template from the game's exe, then open the entry again.";
        break;
    default:
        d.error = "The file is cut off or damaged: its model list runs past the end of the file.";
        break;
    }
    if (!d.ok) d.entries.clear();
    return d;
}

// ---------------------------------------------------------------- bridge --

int table_doc_kind() {
    if (!g_app || !g_app->has_loaded_entry) return 0;
    const std::vector<uint8_t>& bytes = g_app->current_entry().decompressed;
    return castlemist::core::is_packfile(bytes, "mMet") ? 1 : castlemist::core::is_packfile(bytes, "cmaC") ? 2 : 0;
}

fmt::MapMetadata table_map_metadata() {
    if (table_doc_kind() != 1) {
        fmt::MapMetadata m;
        m.error = "No map metadata file is open.";
        return m;
    }
    return fmt::read_map_metadata(g_app->current_entry().decompressed);
}

CollisionDoc table_collision_doc() {
    if (table_doc_kind() != 2) {
        CollisionDoc d;
        d.error = "No collision manifest is open.";
        return d;
    }
    const auto tpl = castlemist::tpl::get_or_auto_load();
    return read_collision_doc(g_app->current_entry().decompressed, tpl.get());
}

} // namespace castlemist::ui::shell
