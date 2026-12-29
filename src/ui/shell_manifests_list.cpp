/// @file
/// @brief The Manifests window's pure part (castlemist/ui/shell_manifests.h): the search box's
///        words, a group matched with the archive, and its files filtered and sorted.
///
/// The search by "asset:", "file:" and "base:" is upstream's idea: Ridwan Hidayatullah (MIT),
/// commit d171297, src/ui/detail/manifest_lookup.h.

#include "castlemist/ui/shell_manifests.h"

#include <algorithm>
#include <cctype>

namespace castlemist::ui::shell {
namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::string_view trimmed(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

bool starts_with_digits(uint32_t v, uint32_t digits) {
    while (v > digits) v /= 10;
    return v == digits;
}

} // namespace

const std::vector<std::string>& manifest_categories() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> out;
        for (int k = 0; k < static_cast<int>(Kind::Count); ++k) {
            const std::string top = kind_def(static_cast<Kind>(k)).path[0];
            if (std::ranges::find(out, top) == out.end()) out.push_back(top);
        }
        return out;
    }();
    return names;
}

uint8_t manifest_category(Kind k) {
    static const std::vector<uint8_t> of = [] {
        std::vector<uint8_t> out;
        const auto& names = manifest_categories();
        for (int i = 0; i < static_cast<int>(Kind::Count); ++i)
            out.push_back(static_cast<uint8_t>(std::ranges::find(names, std::string(kind_def(static_cast<Kind>(i)).path[0])) - names.begin()));
        return out;
    }();
    return static_cast<size_t>(k) < of.size() ? of[static_cast<size_t>(k)] : kNoCategory;
}

ManifestSearch parse_manifest_search(std::string_view typed) {
    using By = ManifestSearch::By;
    ManifestSearch s;
    s.text = lower(trimmed(typed));
    if (s.text.empty()) return s;
    std::string_view rest = s.text;
    s.by = By::Any;
    for (const auto& [prefix, by] : {std::pair<std::string_view, By>{"asset:", By::Asset}, {"file:", By::File}, {"base:", By::Base}})
        if (rest.starts_with(prefix)) {
            s.by = by;
            rest = trimmed(rest.substr(prefix.size()));
            break;
        }
    uint64_t v = 0;
    const bool digits = !rest.empty() && std::ranges::all_of(rest, [](char c) { return c >= '0' && c <= '9'; });
    if (digits)
        for (char c : rest)
            if (v <= UINT32_MAX) v = v * 10 + static_cast<uint64_t>(c - '0');
    if (v && v <= UINT32_MAX) s.id = static_cast<uint32_t>(v);
    else s.by = s.by == By::Any && !digits ? By::Text : By::Invalid;
    return s;
}

bool manifest_id_matches(const ManifestSearch& s, uint32_t asset, uint32_t file, uint32_t base) {
    using By = ManifestSearch::By;
    if (!s.id) return false;
    switch (s.by) {
    case By::Any: return starts_with_digits(asset, s.id) || starts_with_digits(file, s.id) || starts_with_digits(base, s.id);
    case By::Asset: return asset == s.id;
    case By::File: return file == s.id;
    case By::Base: return base == s.id;
    default: return false;
    }
}

GroupFiles match_group(const extract::LoadGroup& group, const extract::FileTable& table, std::shared_ptr<const Catalog> catalog) {
    GroupFiles out;
    out.catalog = std::move(catalog);
    const Catalog* c = out.catalog.get();
    out.files.reserve(group.files.size());
    for (const format::ManifestFile& f : group.files) {
        GroupFiles::File r;
        r.asset_id = f.asset_id;
        r.file_id = f.file_id;
        r.size = f.size;
        r.base_id = table.base(f.file_id);
        if (!r.base_id) {
            r.other_version = table.base(f.asset_id) != 0;
        } else if (c) {
            if (const auto it = c->row_of_base.find(r.base_id); it != c->row_of_base.end()) {
                r.catalog_row = it->second;
                if (c->indexed) r.category = manifest_category(c->kind_of_row(it->second));
            }
        }
        out.files.push_back(r);
    }
    if (group.streams.empty()) return out;
    std::vector<std::pair<uint32_t, uint32_t>> by_asset;
    by_asset.reserve(out.files.size());
    for (size_t i = 0; i < out.files.size(); ++i) by_asset.emplace_back(out.files[i].asset_id, static_cast<uint32_t>(i));
    std::ranges::sort(by_asset);
    const auto place = [&](uint32_t asset) {
        const auto it = std::ranges::lower_bound(by_asset, std::pair<uint32_t, uint32_t>(asset, 0));
        return it != by_asset.end() && it->first == asset ? it->second : UINT32_MAX;
    };
    for (const format::ManifestStream& s : group.streams) {
        const uint32_t small = place(s.parent), large = place(s.stream);
        if (small == UINT32_MAX || large == UINT32_MAX || small == large) continue;
        if (out.files[small].larger == UINT32_MAX) out.files[small].larger = large;
        if (out.files[large].smaller == UINT32_MAX) out.files[large].smaller = small;
    }
    return out;
}

FileList list_files(const GroupFiles& g, const FileQuery& q) {
    using By = ManifestSearch::By;
    FileList out;
    out.counts.assign(manifest_categories().size(), 0);
    const Catalog* c = g.catalog.get();
    const auto found = [&](const GroupFiles::File& f) {
        if (q.search.by == By::Nothing) return true;
        if (q.search.by != By::Text) return manifest_id_matches(q.search, f.asset_id, f.file_id, f.base_id);
        if (!f.base_id) return false;
        if (std::ranges::binary_search(q.name_hits, f.base_id)) return true;
        if (!c || f.catalog_row == UINT32_MAX) return false;
        const auto it = c->asset_names.find(f.catalog_row);
        return it != c->asset_names.end() && (lower(it->second.text).find(q.search.text) != std::string::npos ||
                                              lower(it->second.path).find(q.search.text) != std::string::npos);
    };
    for (size_t i = 0; i < g.files.size(); ++i) {
        const GroupFiles::File& f = g.files[i];
        if (!found(f)) continue;
        ++out.all;
        out.missing += !f.base_id;
        if (f.category < out.counts.size()) ++out.counts[f.category];
        if (q.category == kMissingFiles ? f.base_id != 0 : q.category != kAllFiles && f.category != q.category) continue;
        out.rows.push_back(static_cast<uint32_t>(i));
        out.bytes += f.size;
    }
    if (q.column == FileColumn::Name) {
        const auto& names = q.names;
        const auto unnamed = std::ranges::stable_partition(
            out.rows, [&](uint32_t i) { return names && i < names->size() && !(*names)[i].text.empty(); });
        std::sort(out.rows.begin(), unnamed.begin(), [&](uint32_t a, uint32_t b) {
            const NameKey &x = (*names)[a], &y = (*names)[b];
            if (x.tier != y.tier) return x.tier < y.tier;   // guesses stay behind the names both ways
            const int cmp = x.text.compare(y.text);
            return cmp ? (cmp < 0) == q.ascending : a < b;
        });
        return out;
    }
    // One packed key per row; equal ones stay in the list's own order.
    std::vector<std::pair<uint64_t, uint32_t>> keys;
    keys.reserve(out.rows.size());
    for (uint32_t i : out.rows) {
        const GroupFiles::File& f = g.files[i];
        uint64_t k = f.file_id;
        if (q.column == FileColumn::Type) k = c && c->indexed && f.catalog_row != UINT32_MAX ? c->label_rank[c->label[f.catalog_row]] : UINT32_MAX;
        else if (q.column == FileColumn::AssetId) k = f.asset_id;
        else if (q.column == FileColumn::Size) k = f.size;
        keys.emplace_back(q.ascending ? k : UINT64_MAX - k, i);
    }
    std::ranges::sort(keys);
    for (size_t i = 0; i < keys.size(); ++i) out.rows[i] = keys[i].second;
    return out;
}

} // namespace castlemist::ui::shell
