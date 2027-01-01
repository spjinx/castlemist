/// @file
/// @brief The shell's catalogue (castlemist/ui/shell_catalog.h): the catalogue build,
///        and the sort and filter over all rows. The taxonomy and classify() are
///        castlemist::db's (db/entry_kind.h), shared with the command-line tools.

#include "castlemist/ui/shell_catalog.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_set>

#include "castlemist/db/catalog_facts.h"
#include "castlemist/db/catalog_table.h"
#include "castlemist/db/index_db.h"
#include "castlemist/db/type_names.h"

namespace castlemist::ui::shell {
namespace {

// Every category's icon, by its place in the tree. The order is that of
// src/shell/ui/category_icons.slint.
constexpr const char* kCategoryIcons[][2] = {
    {"All entries", "all"},
    {"Favorites", "favorites"},
    {"Binaries", "binaries"},
    {"Binaries / DLL", "dll"},
    {"Binaries / EXE", "exe"},
    {"Bink Videos", "video"},
    {"Cinematics", "cinematic"},
    {"Composite Data", "composite"},
    {"Fonts", "fonts"},
    {"Fonts / Bitmap", "font-bitmap"},
    {"Fonts / Bitmap / Font table (AFNT)", "font-table"},
    {"Fonts / Bitmap / Glyph pages", "glyph-pages"},
    {"Fonts / EOT", "font-eot"},
    {"Fonts / TrueType", "font-truetype"},
    {"Fonts / WOFF", "font-woff"},
    {"Manifests", "manifests"},
    {"Manifests / Game Content Portal", "portal"},
    {"Manifests / Model Collision", "collision-list"},
    {"Manifests / TextPack", "textpack-list"},
    {"Maps", "maps"},
    {"Maps / Maps (mapc)", "map"},
    {"Maps / Shadows (mpsd)", "map-shadow"},
    {"Maps / World map tiles (PIMG)", "map-tiles"},
    {"Maps / Model collision (hvkC)", "collision"},
    {"Maps / Map metadata", "map-metadata"},
    {"Materials", "materials"},
    {"Models", "models"},
    {"Models / Animation", "animation"},
    {"Models / Animation / Animation sequences", "anim-sequences"},
    {"Models / Animation / Animation sets", "anim-sets"},
    {"Models / Animation / Animations", "anim-clip"},
    {"Models / Animation / Bone scales", "bone-scales"},
    {"Models / Animation / Emote animations", "emotes"},
    {"Models / Animation / Skeletons", "skeletons"},
    {"Models / Meshes", "meshes"},
    {"Models / Meshes / Empty", "mesh-empty"},
    {"Models / Meshes / Models with animation", "mesh-animated"},
    {"Models / Meshes / Models without animation", "mesh-static"},
    {"Models / Meshes / Only materials", "mesh-materials"},
    {"Shaders", "shaders"},
    {"Shaders / In the game program", "shaders-program"},
    {"Sounds", "sounds"},
    {"Sounds / asndMP3", "sound-asnd-mp3"},
    {"Sounds / asndOgg", "sound-asnd-ogg"},
    {"Sounds / asnd", "sound-asnd"},
    {"Sounds / Audio scripts", "sound-script"},
    {"Sounds / MP3", "sound-mp3"},
    {"Sounds / Ogg", "sound-ogg"},
    {"Sounds / Packed sounds", "sound-packed"},
    {"Sounds / PackedMP3", "sound-packed-mp3"},
    {"Sounds / PackedOgg", "sound-packed-ogg"},
    {"Sounds / Soundbank indexes", "sound-index"},
    {"Sounds / Soundbanks", "soundbank"},
    {"Star fields", "stars"},
    {"Texts", "texts"},
    {"Texts / EULA", "eula"},
    {"Texts / Game Content", "game-content"},
    {"Texts / Strings", "strings"},
    {"Texts / Strings / Chinese", "lang-zh"},
    {"Texts / Strings / English", "lang-en"},
    {"Texts / Strings / French", "lang-fr"},
    {"Texts / Strings / German", "lang-de"},
    {"Texts / Strings / Korean", "lang-ko"},
    {"Texts / Strings / Spanish", "lang-es"},
    {"Texts / Text", "text"},
    {"Texts / Text / ActionScript", "text-as"},
    {"Texts / Text / CSS", "text-css"},
    {"Texts / Text / Documentation", "text-doc"},
    {"Texts / Text / HTML", "text-html"},
    {"Texts / Text / JavaScript", "text-js"},
    {"Texts / Text / JSON", "text-json"},
    {"Texts / Text / Licenses", "text-license"},
    {"Texts / Text / PHP", "text-php"},
    {"Texts / Text / Plain text", "text-plain"},
    {"Texts / Text / XML", "text-xml"},
    {"Texts / TextPack", "textpack"},
    {"Texts / TextPack / Passwords", "password"},
    {"Texts / TextPack / Variant", "variant"},
    {"Texts / TextPack / Voices", "voice"},
    {"Textures", "textures"},
    {"Textures / ATEC", "tex-atec"},
    {"Textures / ATET", "tex-atet"},
    {"Textures / ATTX", "tex-attx"},
    {"Textures / CTEU", "tex-cteu"},
    {"Textures / CTEX", "tex-ctex"},
    {"Textures / DDS", "tex-dds"},
    {"Textures / Generic Textures", "tex-generic"},
    {"Textures / JPEG", "tex-jpeg"},
    {"Textures / Map Textures", "tex-map"},
    {"Textures / Other ArenaNet", "tex-other"},
    {"Textures / PNG", "tex-png"},
    {"Textures / UI Textures", "tex-ui"},
    {"Textures / WebP", "tex-webp"},
    {"Web browser", "web"},
    {"Web browser / Flash", "web-flash"},
    {"Web browser / ICU data", "web-icu"},
    {"Web browser / Resource packs", "web-pak"},
    {"Web browser / V8 snapshots", "web-v8"},
    {"Other", "other"},
    {"Other / Binary", "binary"},
    {"Other / Empty", "empty"},
    {"Other / Unknown", "unknown"},
    {nullptr, "size"},   // the nodes that split a texture kind by size
};

/// The most size nodes one format gets; the rest share "Other sizes".
constexpr size_t kMaxSizeNodes = 40;

constexpr int kKinds = static_cast<int>(Kind::Count);

std::string leaf_of_path(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    std::string leaf = cut == std::string::npos ? path : path.substr(cut + 1);
    // "Crab.amdl2" -> "Crab", as the classic list's Name column shows it (mft_listview.cpp asset_leaf).
    if (const size_t dot = leaf.rfind('.'); dot != std::string::npos && dot > 0) leaf.resize(dot);
    return leaf.empty() ? path : leaf;
}


std::string lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::string size_label(uint32_t w, uint32_t h) {
    return std::to_string(w) + "\u00D7" + std::to_string(h);
}

} // namespace

std::vector<const char*> category_icons() {
    std::vector<const char*> v;
    for (const auto& row : kCategoryIcons) v.push_back(row[1]);
    return v;
}

uint8_t category_icon(const std::string& path) {
    uint8_t i = 0;
    while (kCategoryIcons[i][0] && path != kCategoryIcons[i][0]) ++i;
    return i;
}


std::string Catalog::path_of_node(int node) const {
    if (node < 0 || static_cast<size_t>(node) >= nodes.size()) return {};
    std::string out = nodes[static_cast<size_t>(node)].label;
    for (int p = nodes[static_cast<size_t>(node)].parent; p >= 0; p = nodes[static_cast<size_t>(p)].parent)
        out = nodes[static_cast<size_t>(p)].label + " / " + out;
    return out;
}

std::string Catalog::path_of_row(uint32_t row) const {
    if (row >= leaf.size()) return {};
    if (!indexed) return "All entries";
    return path_of_node(leaf_node[leaf[row]]);
}

int Catalog::node_of_kind(Kind k) const {
    const int n = node_by_path(*this, kind_path(k));
    return n < 0 ? 0 : n;
}

uint32_t Catalog::first_row_of_kind(Kind k) const {
    const auto it = std::find(kind.begin(), kind.end(), static_cast<uint8_t>(k));
    return static_cast<uint32_t>(it - kind.begin());
}

void CatalogRows::build(const std::vector<uint32_t>& bases) {
    rows_.clear();
    rows_.reserve(bases.size());
    for (size_t i = 0; i < bases.size(); ++i) rows_.emplace_back(bases[i], static_cast<uint32_t>(i));
}

CatalogRows::Iterator CatalogRows::find(uint32_t base) const {
    if (base && base <= rows_.size() && rows_[base - 1].first == base) return rows_.begin() + (base - 1);
    const auto it = std::lower_bound(rows_.begin(), rows_.end(), Entry{base, 0});
    return it != end() && it->first == base ? it : end();
}

uint32_t CatalogRows::at(uint32_t base) const {
    const auto it = find(base);
    if (it == end()) throw std::out_of_range("unknown base id");
    return it->second;
}

/// The branch of the starred files. It has no rows of its own.
static Node favorites_node() {
    Node stars;
    stars.label = "Favorites";
    stars.icon = category_icon(stars.label);
    stars.special = NodeSpecial::Favorites;
    return stars;
}

std::shared_ptr<const Catalog> plain_catalog(std::vector<uint32_t> bases, bool favorites) {
    if (!std::is_sorted(bases.begin(), bases.end())) std::sort(bases.begin(), bases.end());
    bases.erase(std::unique(bases.begin(), bases.end()), bases.end());
    auto c = std::make_shared<Catalog>();
    c->base_id = std::move(bases);
    c->row_of_base.build(c->base_id);
    const size_t n = c->rows();
    c->kind.assign(n, static_cast<uint8_t>(Kind::Unknown));
    c->leaf.assign(n, 0);
    c->label.assign(n, 0);
    c->size.assign(n, 0);
    if (n) {
        c->labels.emplace_back();
        c->label_rank.push_back(0);
    }
    c->leaf_node.push_back(0);
    c->leaf_tone.push_back(kOther);
    Node& all = c->nodes.emplace_back();
    all.label = "All entries";
    all.count = n;
    all.leaves.push_back(0);
    if (favorites) c->nodes.push_back(favorites_node());
    return c;
}

namespace {

std::string label_of(const CatalogInput& e, Kind k) { return type_label(e, k); }
std::string label_of(const db::CatalogTable::Row& e, Kind k) { return type_label(e.input(), k); }

template <class Row>
std::shared_ptr<const Catalog> build_rows(std::vector<Row>& rows,
                                         const std::unordered_map<uint32_t, std::string>& asset_paths,
                                         bool indexed, int clue_revision, int64_t materials, bool favorites) {
    auto c = std::make_shared<Catalog>();
    c->indexed = indexed;
    // The index's rows come in base-id order already (load_catalog_from_index): sorted
    // only when they are not.
    const auto by_base = [](const Row& a, const Row& b) { return a.base_id < b.base_id; };
    if (!std::is_sorted(rows.begin(), rows.end(), by_base)) std::sort(rows.begin(), rows.end(), by_base);
    rows.erase(std::unique(rows.begin(), rows.end(),
                           [](const Row& a, const Row& b) { return a.base_id == b.base_id; }),
               rows.end());
    const std::vector<Kind> kinds = db::classify_rows(rows, clue_revision);

    const size_t n = rows.size();
    c->base_id.resize(n);
    c->kind.resize(n);
    c->leaf.assign(n, 0);
    c->label.resize(n);
    c->size.resize(n);
    std::unordered_map<std::string, uint16_t> label_ids;
    // How many rows each kind has, and of each size for the kinds split by size.
    std::vector<size_t> count(kKinds, 0);
    std::vector<std::map<uint64_t, size_t>> sizes(kKinds);
    auto size_key = [](const Row& e) { return (static_cast<uint64_t>(e.width) << 32) | e.height; };
    for (size_t r = 0; r < n; ++r) {
        const Row& e = rows[r];
        // Filed with the shared taxonomy (db/entry_kind.h), as the command-line tools file them.
        const Kind k = indexed ? kinds[r] : Kind::Unknown;
        const int ki = static_cast<int>(k);
        c->base_id[r] = e.base_id;
        c->kind[r] = static_cast<uint8_t>(k);
        ++count[ki];
        if (indexed && kind_def(k).by_size && e.width && e.height) ++sizes[ki][size_key(e)];
        std::string lab = label_of(e, k);
        auto [li, fresh] = label_ids.try_emplace(lab, static_cast<uint16_t>(c->labels.size()));
        if (fresh) c->labels.push_back(lab);
        c->label[r] = li->second;
        c->size[r] = e.size;
        if (e.rig_file_id) c->rig_rows.emplace_back(e.rig_file_id, static_cast<uint32_t>(r));
    }
    c->row_of_base.build(c->base_id);
    std::sort(c->rig_rows.begin(), c->rig_rows.end());
    // Labels ranked alphabetically, so a Type sort compares one number per row.
    std::vector<uint16_t> by_name(c->labels.size());
    for (size_t i = 0; i < by_name.size(); ++i) by_name[i] = static_cast<uint16_t>(i);
    std::sort(by_name.begin(), by_name.end(), [&](uint16_t a, uint16_t b) { return c->labels[a] < c->labels[b]; });
    c->label_rank.resize(c->labels.size());
    for (size_t i = 0; i < by_name.size(); ++i) c->label_rank[by_name[i]] = static_cast<uint16_t>(i);

    // The tree: All, then (with an index) each kind that has rows, in table order, under
    // the nodes its path names. A node is made the first time a path needs it, so kinds
    // and nodes with no rows are left out. Leaf 0 is All's own (rows without an index).
    Node all;
    all.label = "All entries";
    all.count = n;
    c->nodes.push_back(std::move(all));
    c->leaf_node.push_back(0);
    c->leaf_tone.push_back(kOther);
    if (favorites) c->nodes.push_back(favorites_node());
    std::vector<uint16_t> kind_leaf(kKinds, 0);                       // a kind's own leaf
    std::vector<std::map<uint64_t, uint16_t>> size_leaf(kKinds);      // (kind, size) -> its leaf
    std::vector<uint16_t> other_leaf(kKinds, 0);                      // a kind's "Other sizes"
    if (indexed) {
        std::map<std::string, int> node_at;  // path -> node
        auto add_leaf = [&](int node, uint8_t tone) {
            const uint16_t id = static_cast<uint16_t>(c->leaf_node.size());
            c->leaf_node.push_back(static_cast<uint16_t>(node));
            c->leaf_tone.push_back(tone);
            return id;
        };
        auto add_node = [&](const std::string& label, int parent, uint8_t tone, const std::string& path = {}) {
            Node nd;
            nd.label = label;
            nd.parent = parent;
            nd.depth = parent < 0 ? 0 : c->nodes[static_cast<size_t>(parent)].depth + 1;
            nd.tone = tone;
            nd.icon = category_icon(path);
            if (parent >= 0) c->nodes[static_cast<size_t>(parent)].has_children = true;
            c->nodes.push_back(std::move(nd));
            return static_cast<int>(c->nodes.size()) - 1;
        };
        // What is no file of the archive: the materials on models, and the shaders the game
        // program holds. Both only where there are shader files.
        const auto add_special = [&](const char* label, int parent, const std::string& path, NodeSpecial special) {
            const int nd = add_node(label, parent, special == NodeSpecial::Materials ? kMaterials : kShaders, path);
            c->nodes[static_cast<size_t>(nd)].special = special;
            return nd;
        };
        const bool shaders = count[static_cast<int>(Kind::Material)] != 0;
        int materials_node = -1;
        for (int k = 0; k < kKinds; ++k) {
            if (k == static_cast<int>(Kind::AnimSequences) && shaders)
                materials_node = add_special("Materials", -1, "Materials", NodeSpecial::Materials);
            if (!count[k]) continue;
            const db::KindDef& def = db::kind_def(static_cast<Kind>(k));
            int node = -1;
            std::string path;
            for (int d = 0; d < db::kind_depth(static_cast<Kind>(k)); ++d) {
                path += (d ? " / " : "") + std::string(def.path[d]);
                auto it = node_at.find(path);
                node = it != node_at.end() ? it->second : (node_at[path] = add_node(def.path[d], node, def.tone, path));
            }
            kind_leaf[k] = add_leaf(node, def.tone);
            if (k == static_cast<int>(Kind::Material))
                add_special("In the game program", node, "Shaders / In the game program", NodeSpecial::GameShaders);
            // Sizes: only where there is more than one, the commonest kMaxSizeNodes each
            // with a node, in size order; the rest (and rows of no known size) together.
            if (sizes[k].size() < 2) continue;
            std::vector<std::pair<uint64_t, size_t>> picked(sizes[k].begin(), sizes[k].end());
            const bool overflow = picked.size() > kMaxSizeNodes;
            if (overflow) {
                std::partial_sort(picked.begin(), picked.begin() + kMaxSizeNodes, picked.end(),
                                  [](const auto& a, const auto& b) { return a.second != b.second ? a.second > b.second : a.first < b.first; });
                picked.resize(kMaxSizeNodes);
                std::sort(picked.begin(), picked.end());
            }
            size_t in_nodes = 0;
            for (const auto& [key, rows_of] : picked) {
                const int sn = add_node(size_label(static_cast<uint32_t>(key >> 32), static_cast<uint32_t>(key)), node, def.tone);
                size_leaf[k][key] = add_leaf(sn, def.tone);
                in_nodes += rows_of;
            }
            if (in_nodes < count[k]) other_leaf[k] = add_leaf(add_node(overflow ? "Other sizes" : "Unknown size", node, def.tone), def.tone);
        }
        for (size_t r = 0; r < n; ++r) {
            const int k = c->kind[r];
            uint16_t leaf = kind_leaf[k];
            if (!size_leaf[k].empty()) {
                auto it = size_leaf[k].find(size_key(rows[r]));
                leaf = it != size_leaf[k].end() ? it->second : other_leaf[k];
            }
            c->leaf[r] = leaf;
        }
        if (materials_node >= 0) c->nodes[static_cast<size_t>(materials_node)].count = materials > 0 ? static_cast<size_t>(materials) : 0;
    }
    // Each leaf counts for the node it is filed under and every node above it.
    std::vector<size_t> leaf_rows(c->leaf_node.size(), 0);
    for (uint16_t l : c->leaf) ++leaf_rows[l];
    c->nodes[0].leaves.reserve(c->leaf_node.size());
    for (size_t l = 0; l < c->leaf_node.size(); ++l) {
        c->nodes[0].leaves.push_back(static_cast<uint16_t>(l));
        for (int nd = c->leaf_node[l]; nd > 0; nd = c->nodes[static_cast<size_t>(nd)].parent) {
            c->nodes[static_cast<size_t>(nd)].leaves.push_back(static_cast<uint16_t>(l));
            c->nodes[static_cast<size_t>(nd)].count += leaf_rows[l];
        }
    }

    for (const auto& [base, path] : asset_paths) {
        auto it = c->row_of_base.find(base);
        if (it == c->row_of_base.end() || path.empty()) continue;
        Name nm;
        nm.path = path;
        nm.text = leaf_of_path(path);
        c->asset_names.emplace(it->second, std::move(nm));
    }
    return c;
}

} // namespace

std::shared_ptr<const Catalog> build_catalog(std::vector<CatalogInput> rows,
                                             const std::unordered_map<uint32_t, std::string>& asset_paths,
                                             bool indexed, int clue_revision, int64_t materials, bool favorites) {
    return build_rows(rows, asset_paths, indexed, clue_revision, materials, favorites);
}

bool catalog_source_holds(const CatalogSource& source, uint64_t archive_now, const db::ConnectionState& connection_now,
                          const db::ChangeToken& token_now) {
    if (source.archive != archive_now) return false;
    if (!source.indexed) return true;
    return source.connection.connection != 0 && source.token.current && token_now.current &&
           connection_now == source.connection && token_now == source.token;
}

bool catalog_source_current(const CatalogSource& source, uint64_t archive_now) {
    if (!source.indexed) return catalog_source_holds(source, archive_now, {}, {});
    return catalog_source_holds(source, archive_now, db::connection_state(),
                                db::change_token(source.connection.connection));
}

std::shared_ptr<const Catalog> load_catalog_from_index(const std::function<void(const char*, float)>& step,
                                                       CatalogSource* source, bool favorites) {
    namespace db = castlemist::db;
    // The stages read through whichever connection is open when each runs: the one
    // sampled here, with a current change token, must still be the one, with the same
    // token, once the tree is built, or the stages may mix two indexes (or two commits
    // of one) and the catalogue is not built. The window checks the same again before
    // it publishes (catalog_source_current).
    CatalogSource read;
    read.indexed = true;
    read.connection = db::connection_state();
    if (!read.connection.connection || !read.connection.usable) throw std::runtime_error("no index may answer");
    read.token = db::change_token(read.connection.connection);
    if (!read.token.current) throw IndexChangedWhileRead();
    auto unchanged = [&] { return catalog_source_holds(read, read.archive, db::connection_state(),
                                                       db::change_token(read.connection.connection)); };
    // The rows as the catalogue classifies them (db/entry_kind.h; the command-line
    // census reads the same). Any SQLite failure leaves the catalogue unbuilt (the
    // worker reports it) rather than ready with part of the archive. A stage that
    // fails because the connection went or the file was committed to under it reports
    // that (and is read again), not a failure of the index itself.
    db::CatalogTable table;
    if (const char* what = table.read(step)) {
        if (!unchanged()) throw IndexChangedWhileRead();
        throw std::runtime_error(std::string("the index could not be read (") + what + ")");
    }
    const int clue_revision = db::clue_revision_of(db::status().clue_provenance);
    size_t materials = 0;
    const bool counted = db::count_materials(materials) == db::MaterialsAnswer::Ok;   // an older index has none

    step("Reading asset paths", 0.82f);
    std::unordered_map<uint32_t, std::string> paths;
    db::load_model_asset_paths([&](uint32_t base, const char* path) {
        if (path && *path) paths.try_emplace(base, path);  // the first path is the display path
    });

    if (!unchanged()) throw IndexChangedWhileRead();
    step("Building categories", 0.90f);
    auto c = build_rows(table.rows, paths, true, clue_revision, counted ? static_cast<int64_t>(materials) : -1, favorites);
    if (!unchanged()) throw IndexChangedWhileRead();
    if (source) *source = read;
    step("Ready", 1.0f);
    return c;
}

std::vector<uint32_t> sort_rows(const Catalog& c, SortColumn col, bool ascending,
                                const std::unordered_map<uint32_t, Name>& names) {
    const size_t n = c.rows();
    std::vector<uint32_t> out(n);
    switch (col) {
    case SortColumn::BaseId:
        for (size_t r = 0; r < n; ++r) out[r] = static_cast<uint32_t>(r);
        break;
    case SortColumn::Type: {
        // One packed key per row: label rank, then row (= base id order).
        std::vector<uint64_t> keys(n);
        for (size_t r = 0; r < n; ++r) keys[r] = (uint64_t(c.label_rank[c.label[r]]) << 32) | r;
        std::sort(keys.begin(), keys.end());
        for (size_t r = 0; r < n; ++r) out[r] = static_cast<uint32_t>(keys[r] & 0xffffffffu);
        break;
    }
    case SortColumn::Size: {
        std::vector<std::pair<uint64_t, uint32_t>> keys(n);
        for (size_t r = 0; r < n; ++r) keys[r] = {c.size[r], static_cast<uint32_t>(r)};
        std::sort(keys.begin(), keys.end());
        for (size_t r = 0; r < n; ++r) out[r] = keys[r].second;
        break;
    }
    case SortColumn::Name: {
        // Named rows first (real names, then guesses, then folders), by their lower-cased name;
        // then the unnamed in base id order -- the classic list's tier order.
        std::vector<std::tuple<int, std::string, uint32_t>> named;
        named.reserve(names.size());
        std::vector<uint8_t> has(n, 0);
        for (const auto& [row, nm] : names) {
            if (nm.text.empty() || row >= n) continue;
            named.emplace_back(nm.folder ? 2 : nm.guess ? 1 : 0, lower(nm.text), row);
            has[row] = 1;
        }
        std::sort(named.begin(), named.end());
        size_t o = 0;
        for (const auto& t : named) out[o++] = std::get<2>(t);
        for (size_t r = 0; r < n; ++r)
            if (!has[r]) out[o++] = static_cast<uint32_t>(r);
        break;
    }
    }
    if (!ascending) std::reverse(out.begin(), out.end());
    return out;
}

std::vector<uint32_t> models_of_rig(const Catalog& c, const std::vector<uint32_t>& rig_files, uint32_t except) {
    std::vector<uint32_t> rows;
    for (uint32_t file : rig_files) {
        auto it = std::lower_bound(c.rig_rows.begin(), c.rig_rows.end(), std::pair<uint32_t, uint32_t>(file, 0));
        for (; it != c.rig_rows.end() && it->first == file; ++it)
            if (c.base_id[it->second] != except) rows.push_back(it->second);
    }
    std::sort(rows.begin(), rows.end());
    rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
    std::stable_partition(rows.begin(), rows.end(), [&c](uint32_t r) { return is_mesh_kind(c.kind_of_row(r)); });
    for (uint32_t& r : rows) r = c.base_id[r];
    return rows;
}

bool is_id_query(const std::string& query) {
    std::string q;
    for (char ch : query)
        if (ch != ' ') q += ch;
    return !q.empty() && q.size() <= 10 && std::all_of(q.begin(), q.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
}

std::vector<uint32_t> pick_rows(const Catalog& c, const std::vector<uint32_t>& order, const std::vector<uint32_t>& bases) {
    std::vector<uint8_t> on(c.rows(), 0);
    size_t n = 0;
    for (const uint32_t base : bases)
        if (const auto it = c.row_of_base.find(base); it != c.row_of_base.end()) n += !std::exchange(on[it->second], uint8_t{1});
    std::vector<uint32_t> out;
    out.reserve(n);
    for (const uint32_t r : order) {
        if (out.size() == n) break;
        if (on[r]) out.push_back(r);
    }
    return out;
}

std::vector<uint32_t> filter_rows(const Catalog& c, const std::vector<uint32_t>& order, int node,
                                  const std::string& query, uint32_t file_id_base,
                                  const std::unordered_map<uint32_t, Name>& names,
                                  const std::vector<uint32_t>& allowed, const std::vector<uint32_t>& name_hits,
                                  const std::vector<uint32_t>& guess_hits) {
    std::vector<uint8_t> leaf_on(c.leaf_node.size(), 0);
    if (node >= 0 && node < static_cast<int>(c.nodes.size()))
        for (uint16_t l : c.nodes[node].leaves) leaf_on[l] = 1;
    auto in_allowed = [&](uint32_t row) {
        return allowed.empty() || std::binary_search(allowed.begin(), allowed.end(), c.base_id[row]);
    };

    std::string q;
    for (char ch : query)
        if (ch != ' ' || !q.empty()) q += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    while (!q.empty() && q.back() == ' ') q.pop_back();

    std::vector<uint32_t> out;
    out.reserve(std::min(order.size(), allowed.empty() ? order.size() : allowed.size()));
    if (q.empty()) {
        for (uint32_t r : order)
            if (leaf_on[c.leaf[r]] && in_allowed(r)) out.push_back(r);
        return out;
    }

    if (is_id_query(q)) {
        // A base id whose decimal digits start with q: q * 10^k .. (q + 1) * 10^k - 1.
        const uint64_t v = std::stoull(q);
        std::vector<std::pair<uint64_t, uint64_t>> ranges;
        for (uint64_t p = 1; v * p <= 0xffffffffull && ranges.size() < 11; p *= 10) ranges.push_back({v * p, (v + 1) * p - 1});
        for (uint32_t r : order) {
            if (!leaf_on[c.leaf[r]] || !in_allowed(r)) continue;
            const uint64_t id = c.base_id[r];
            bool hit = file_id_base != 0 && id == file_id_base;
            for (const auto& [lo, hi] : ranges)
                if (id >= lo && id <= hi) {
                    hit = true;
                    break;
                }
            if (hit) out.push_back(r);
        }
        return out;
    }

    enum : uint8_t { kMiss, kGuess, kReal };
    std::vector<uint8_t> hit(c.rows(), kMiss);
    auto contains = [&](const std::string& s) {
        if (s.size() < q.size()) return false;
        return std::search(s.begin(), s.end(), q.begin(), q.end(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == b;
               }) != s.end();
    };
    // Not a folder's: its row may show a guess by now, and "gw2" is in every path.
    // name_hits has the rows that show a matching folder.
    for (const auto& [row, nm] : names)
        if (row < hit.size() && !nm.folder && (contains(nm.text) || contains(nm.path))) hit[row] = nm.guess ? kGuess : kReal;
    for (uint32_t base : guess_hits)
        if (auto it = c.row_of_base.find(base); it != c.row_of_base.end()) hit[it->second] = std::max<uint8_t>(hit[it->second], kGuess);
    for (uint32_t base : name_hits)
        if (auto it = c.row_of_base.find(base); it != c.row_of_base.end()) hit[it->second] = kReal;
    for (uint8_t kind : {kReal, kGuess})
        for (uint32_t r : order)
            if (hit[r] == kind && leaf_on[c.leaf[r]] && in_allowed(r)) out.push_back(r);
    return out;
}

std::string format_size(uint64_t b) {
    char buf[32];
    if (b < 1024) std::snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(b));
    else if (b < 1024 * 1024) std::snprintf(buf, sizeof buf, "%.1f KB", b / 1024.0);
    else if (b < 1024ull * 1024 * 1024) std::snprintf(buf, sizeof buf, "%.1f MB", b / (1024.0 * 1024));
    else std::snprintf(buf, sizeof buf, "%.2f GB", b / (1024.0 * 1024 * 1024));
    return buf;
}

std::string format_count(size_t n) {
    std::string s = std::to_string(n);
    for (int i = static_cast<int>(s.size()) - 3; i > 0; i -= 3) s.insert(static_cast<size_t>(i), ",");
    return s;
}

int node_by_path(const Catalog& c, const std::string& path) {
    for (size_t i = 0; i < c.nodes.size(); ++i)
        if (c.path_of_node(static_cast<int>(i)) == path) return static_cast<int>(i);
    return -1;
}

int matching_node(const Catalog& before, int node, const Catalog& now) {
    if (node <= 0 || static_cast<size_t>(node) >= before.nodes.size()) return 0;
    // The node itself, else the nearest of its ancestors the new tree still has.
    for (int at = node; at > 0; at = before.nodes[static_cast<size_t>(at)].parent) {
        const int found = node_by_path(now, before.path_of_node(at));
        if (found > 0) return found;
    }
    return 0;
}

std::vector<int> visible_nodes(const Catalog& c, const std::function<bool(int node)>& expanded) {
    std::vector<int> out;
    std::vector<uint8_t> shown(c.nodes.size(), 0);
    for (size_t i = 0; i < c.nodes.size(); ++i) {
        const int parent = c.nodes[i].parent;
        shown[i] = parent < 0 || (shown[static_cast<size_t>(parent)] && expanded(parent));
        if (shown[i]) out.push_back(static_cast<int>(i));
    }
    return out;
}

} // namespace castlemist::ui::shell
