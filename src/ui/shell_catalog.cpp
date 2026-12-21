/// @file
/// @brief The shell's catalogue (castlemist/ui/shell_catalog.h): the taxonomy as one
///        table, the catalogue build, and the sort and filter over all rows.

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
#include "castlemist/db/index_db.h"
#include "castlemist/db/type_names.h"

namespace castlemist::ui::shell {
namespace {

// ---- the taxonomy, as one table ------------------------------------------------
//
// One row per Kind, in Kind order: its place in the tree (up to three labels), its
// tone, whether its entries are split by size, and what the preview says of it. A
// kind's place can be another kind's parent: Meshes holds the models the index has no
// parts for, and is the parent of the four sorted kinds.
//
// The grouping follows the owner's reference browser (phase 4, package A); the labels
// in the list's Type column come from castlemist::db's type_names.cpp. hvkC is per-model
// collision (every hvkC is the collision_file_id of a cmaC model row) that maps place,
// so it sits under Maps as "Model collision".

struct KindDef {
    const char* path[3];
    Tone tone;
    bool by_size;
    const char* note;
};

constexpr int kKinds = static_cast<int>(Kind::Count);

constexpr KindDef kDefs[kKinds] = {
    {{"Binaries", "DLL"}, kOther, false, ""},
    {{"Binaries", "EXE"}, kOther, false, ""},
    {{"Bink Videos"}, kCinematics, false, ""},
    {{"Cinematics"}, kCinematics, false, ""},
    {{"Composite Data"}, kOther, false, ""},
    {{"Fonts", "Bitmap", "Font table (AFNT)"}, kOther, false, ""},
    {{"Fonts", "Bitmap", "Glyph pages"}, kOther, false,
     "UNPROVEN: a glyph page the bitmap font table (AFNT) references; its layout is not in the template."},
    {{"Fonts", "EOT"}, kOther, false, ""},
    {{"Fonts", "TrueType"}, kOther, false, ""},
    {{"Fonts", "WOFF"}, kOther, false, ""},
    {{"Manifests", "Game Content Portal"}, kOther, false, ""},
    {{"Manifests", "Model Collision"}, kOther, false, ""},
    {{"Manifests", "TextPack"}, kOther, false, ""},
    {{"Maps", "Maps (mapc)"}, kMaps, false, ""},
    {{"Maps", "Shadows (mpsd)"}, kMaps, false, ""},
    {{"Maps", "World map tiles (PIMG)"}, kMaps, false, ""},
    {{"Maps", "Model collision (hvkC)"}, kMaps, false, ""},
    {{"Maps", "Map metadata"}, kMaps, false, ""},
    {{"Materials"}, kMaterials, false, ""},
    {{"Models", "Animation", "Animation sequences"}, kModels, false, ""},
    {{"Models", "Animation", "Animation sets"}, kModels, false,
     "No meshes or bones of its own: animations for a skeleton kept elsewhere."},
    {{"Models", "Animation", "Animations"}, kModels, false, ""},
    {{"Models", "Animation", "Bone scales"}, kModels, false, ""},
    {{"Models", "Animation", "Emote animations"}, kModels, false, ""},
    {{"Models", "Animation", "Skeletons"}, kModels, false,
     "No meshes: a skeleton of its own (and can hold animations for it)."},
    {{"Models", "Meshes"}, kModels, false, ""},
    {{"Models", "Meshes", "Empty"}, kModels, false,
     "Empty: no meshes, bones, animations or materials (at most it names a rig)."},
    {{"Models", "Meshes", "Models with animation"}, kModels, false,
     "Has a clip besides zeropose, or uses a rig referenced by an animation set."},
    {{"Models", "Meshes", "Models without animation"}, kModels, false, ""},
    {{"Models", "Meshes", "Only materials"}, kModels, false,
     "No meshes or bones of its own: it lists materials (and may name a rig)."},
    {{"Sounds", "asndMP3"}, kAudio, false, ""},
    {{"Sounds", "asndOgg"}, kAudio, false, ""},
    {{"Sounds", "asnd"}, kAudio, false, ""},
    {{"Sounds", "Audio scripts"}, kAudio, false, ""},
    {{"Sounds", "MP3"}, kAudio, false, ""},
    {{"Sounds", "Ogg"}, kAudio, false, ""},
    {{"Sounds", "Packed sounds"}, kAudio, false, ""},
    {{"Sounds", "PackedMP3"}, kAudio, false, ""},
    {{"Sounds", "PackedOgg"}, kAudio, false, ""},
    {{"Sounds", "Soundbank indexes"}, kAudio, false, ""},
    {{"Sounds", "Soundbanks"}, kAudio, false, ""},
    {{"Star fields"}, kOther, false, ""},
    {{"Texts", "EULA"}, kText, false, ""},
    {{"Texts", "Game Content"}, kText, false, ""},
    {{"Texts", "Strings"}, kText, false, ""},
    {{"Texts", "Strings", "Chinese"}, kText, false, ""},
    {{"Texts", "Strings", "English"}, kText, false, ""},
    {{"Texts", "Strings", "French"}, kText, false, ""},
    {{"Texts", "Strings", "German"}, kText, false, ""},
    {{"Texts", "Strings", "Korean"}, kText, false, ""},
    {{"Texts", "Strings", "Spanish"}, kText, false, ""},
    {{"Texts", "Text"}, kText, false, ""},
    {{"Texts", "Text", "ActionScript"}, kText, false, ""},
    {{"Texts", "Text", "CSS"}, kText, false, ""},
    {{"Texts", "Text", "Documentation"}, kText, false, ""},
    {{"Texts", "Text", "HTML"}, kText, false, ""},
    {{"Texts", "Text", "JavaScript"}, kText, false, ""},
    {{"Texts", "Text", "JSON"}, kText, false, ""},
    {{"Texts", "Text", "Licenses"}, kText, false, ""},
    {{"Texts", "Text", "PHP"}, kText, false, ""},
    {{"Texts", "Text", "Plain text"}, kText, false, ""},
    {{"Texts", "Text", "XML"}, kText, false, ""},
    {{"Texts", "TextPack", "Passwords"}, kText, false, ""},
    {{"Texts", "TextPack", "Variant"}, kText, false, ""},
    {{"Texts", "TextPack", "Voices"}, kText, false, ""},
    {{"Textures", "ATEC"}, kTextures, true, ""},
    {{"Textures", "ATET"}, kTextures, true, ""},
    {{"Textures", "ATTX"}, kTextures, true, ""},
    {{"Textures", "CTEU"}, kTextures, true, ""},
    {{"Textures", "CTEX"}, kTextures, true, ""},
    {{"Textures", "DDS"}, kTextures, true, ""},
    {{"Textures", "Generic Textures"}, kTextures, true, ""},
    {{"Textures", "JPEG"}, kTextures, true, ""},
    {{"Textures", "Map Textures"}, kTextures, true, ""},
    {{"Textures", "Other ArenaNet"}, kTextures, true, ""},
    {{"Textures", "PNG"}, kTextures, true, ""},
    {{"Textures", "UI Textures"}, kTextures, true, ""},
    {{"Textures", "WebP"}, kTextures, true, ""},
    {{"Web browser", "Flash"}, kOther, false, ""},
    {{"Web browser", "ICU data"}, kOther, false, ""},
    {{"Web browser", "Resource packs"}, kOther, false, ""},
    {{"Web browser", "V8 snapshots"}, kOther, false, ""},
    {{"Other", "Binary"}, kOther, false, ""},
    {{"Other", "Empty"}, kOther, false, ""},
    {{"Other", "Unknown"}, kOther, false, ""},
};

/// The most size nodes one format gets; the rest share "Other sizes".
constexpr size_t kMaxSizeNodes = 40;

int path_depth(const KindDef& d) { return d.path[2] ? 3 : d.path[1] ? 2 : 1; }

std::string leaf_of_path(const std::string& path) {
    const size_t cut = path.find_last_of("/\\");
    std::string leaf = cut == std::string::npos ? path : path.substr(cut + 1);
    // "Crab.amdl2" -> "Crab", as the classic list's Name column shows it (mft_listview.cpp asset_leaf).
    if (const size_t dot = leaf.rfind('.'); dot != std::string::npos && dot > 0) leaf.resize(dot);
    return leaf.empty() ? path : leaf;
}

bool starts_with_ci(const std::string& s, const char* p) {
    const size_t n = std::strlen(p);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(p[i]))) return false;
    return true;
}

std::string lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

std::string size_label(uint32_t w, uint32_t h) {
    return std::to_string(w) + "\u00D7" + std::to_string(h);
}

} // namespace

const char* kind_label(Kind k) {
    const int i = static_cast<int>(k);
    if (i < 0 || i >= kKinds) return "";
    return kDefs[i].path[path_depth(kDefs[i]) - 1];
}

std::string kind_path(Kind k) {
    const int i = static_cast<int>(k);
    if (i < 0 || i >= kKinds) return {};
    std::string out;
    for (int d = 0; d < path_depth(kDefs[i]); ++d) out += (d ? " / " : "") + std::string(kDefs[i].path[d]);
    return out;
}

const char* kind_note(Kind k) {
    const int i = static_cast<int>(k);
    return i < 0 || i >= kKinds ? "" : kDefs[i].note;
}

Kind classify(const CatalogInput& e, bool rig_has_animation_set) {
    const std::string& t = e.type;
    if (t == "packfile") {
        const std::string& c = e.container;
        if (c == "MODL") {
            // A file with no GEOM chunk at all is one animation's data (an ANIM chunk
            // alone); the remaining models are filed by their indexed parts. Without
            // meshes, inline bones take precedence, then animations, then materials.
            if (!e.geom) return Kind::Animations;
            if (e.fact.empty()) return Kind::Meshes;
            auto has = [&](char part) { return e.fact.find(part) != std::string::npos; };
            if (has('g')) return has('c') || rig_has_animation_set ? Kind::MeshAnimated : Kind::MeshStatic;
            if (has('s')) return Kind::Skeletons;
            // A materials-only model can carry a list of imports without a clip of its own.
            if (has('a') && (!has('m') || !has('i'))) return Kind::AnimSets;
            return has('m') ? Kind::MeshMaterials : Kind::MeshEmpty;
        }
        if (c == "ASND") {
            // "<codec>:<format byte>"; "?" when the data is not a whole audio file.
            const std::string codec = e.fact.substr(0, e.fact.find(':'));
            if (codec == "mp3" || codec == "mp2" || codec == "mp1") return Kind::PackedMp3;
            if (codec == "ogg") return Kind::PackedOgg;
            return Kind::Packed;
        }
        static const std::map<std::string, Kind> by_container = {
            {"hvkC", Kind::MapCollision}, {"bone", Kind::BoneScales}, {"anic", Kind::AnimSequences},
            {"emoc", Kind::Emotes}, {"ABNK", Kind::Banks}, {"AMSP", Kind::AudioScripts},
            {"ABIX", Kind::BankIndexes}, {"mapc", Kind::Map}, {"mpsd", Kind::MapShadow},
            {"PIMG", Kind::MapTiles}, {"prlt", Kind::PortalManifest}, {"mMet", Kind::MapMetadata},
            {"AMAT", Kind::Material}, {"CINP", Kind::Cinematic}, {"cntc", Kind::GameContent},
            {"txtm", Kind::TextPackManifest}, {"txtv", Kind::TextPackVoices}, {"txtV", Kind::TextPackVariants},
            {"txtp", Kind::TextPackPasswords}, {"eula", Kind::Eula}, {"cmpc", Kind::Composite},
            {"STAR", Kind::StarField}, {"AFNT", Kind::FontTable}, {"cmaC", Kind::CollisionManifest},
        };
        auto it = by_container.find(c);
        return it == by_container.end() ? Kind::Unknown : it->second;
    }
    if (t == "texture") {
        static const std::map<std::string, Kind> by_magic = {
            {"ATEX", Kind::TexGeneric}, {"ATEU", Kind::TexUi}, {"ATEP", Kind::TexMap}, {"ATEC", Kind::TexAtec},
            {"ATET", Kind::TexAtet}, {"ATTX", Kind::TexAttx}, {"CTEX", Kind::TexCtex}, {"CTEU", Kind::TexCteu},
        };
        auto it = by_magic.find(e.magic);
        return it == by_magic.end() ? Kind::TexOther : it->second;
    }
    if (t == "text") {
        // db/catalog_facts.h kTextKinds.
        static const std::map<std::string, Kind> by_fact = {
            {"actionscript", Kind::TextActionScript}, {"css", Kind::TextCss},
            {"documentation", Kind::TextDocumentation}, {"html", Kind::TextHtml},
            {"javascript", Kind::TextJavaScript}, {"json", Kind::TextJson}, {"license", Kind::TextLicense},
            {"php", Kind::TextPhp}, {"plain", Kind::TextPlain}, {"xml", Kind::TextXml},
        };
        auto it = by_fact.find(e.fact);
        if (it != by_fact.end()) return it->second;
        // An index from before the facts: the stored first four bytes split the HTML
        // pages from the scripts, as the catalogue always did (UI1 §3.2).
        if (e.fact.empty()) {
            const std::string& m = e.magic;
            if (starts_with_ci(m, "<!do") || starts_with_ci(m, "<htm") || starts_with_ci(m, "..<!")) return Kind::TextHtml;
            if (starts_with_ci(m, "yui") || starts_with_ci(m, "var ") || starts_with_ci(m, "/*") ||
                starts_with_ci(m, "!fun") || starts_with_ci(m, "(fun") || starts_with_ci(m, "requ") ||
                starts_with_ci(m, "cons"))
                return Kind::TextJavaScript;
        }
        return Kind::Text;
    }
    if (t == "strs") {
        // db/catalog_facts.h language_code().
        static const std::map<std::string, Kind> by_fact = {
            {"zh", Kind::StringsZh}, {"en", Kind::StringsEn}, {"fr", Kind::StringsFr},
            {"de", Kind::StringsDe}, {"ko", Kind::StringsKo}, {"es", Kind::StringsEs},
        };
        auto it = by_fact.find(e.fact);
        return it == by_fact.end() ? Kind::Strings : it->second;
    }
    if (t == "asnd") return e.container == "mp3" ? Kind::RawAsndMp3 : e.container == "ogg" ? Kind::RawAsndOgg : Kind::RawAsnd;
    if (t == "binary") return e.glyphs ? Kind::FontGlyphs : Kind::Binary;
    static const std::map<std::string, Kind> by_type = {
        {"dds", Kind::TexDds}, {"png", Kind::TexPng}, {"webp", Kind::TexWebp}, {"riff", Kind::TexWebp},
        {"jpeg", Kind::TexJpeg}, {"bink", Kind::Bink}, {"mp3", Kind::Mp3}, {"ogg", Kind::Ogg},
        {"ttf", Kind::FontTrueType}, {"woff", Kind::FontWoff}, {"eot", Kind::FontEot},
        {"dll", Kind::Dll}, {"exe", Kind::Exe}, {"pak", Kind::Pak}, {"icu", Kind::Icu}, {"v8", Kind::V8},
        {"swf", Kind::Flash}, {"empty", Kind::Empty},
    };
    auto it = by_type.find(t);
    return it == by_type.end() ? Kind::Unknown : it->second;
}

std::string type_label(const CatalogInput& e, Kind k) {
    if (e.type.empty()) return {};
    const char* name = nullptr;
    if (e.type == "packfile" && !e.container.empty()) name = castlemist::db::container_type_name(e.container);
    if (!name) name = castlemist::db::coarse_type_name(e.type);
    std::string out = name ? name : (e.container.empty() ? e.type : e.container);
    switch (k) {
    case Kind::Animations: out += " (animation)"; break;
    case Kind::AnimSets: out += " (animation set)"; break;
    case Kind::Skeletons: out += " (skeleton)"; break;
    case Kind::MeshMaterials: out += " (materials only)"; break;
    case Kind::MeshEmpty: out += " (empty)"; break;
    case Kind::FontGlyphs: out = "Bitmap font glyphs"; break;
    case Kind::PackedMp3: out += " (MP3)"; break;
    case Kind::PackedOgg: out += " (Ogg)"; break;
    default:
        if (e.type == "texture" && !e.magic.empty()) out += " (" + e.magic + ")";
        else if ((e.type == "text" && k != Kind::Text) || (e.type == "strs" && k != Kind::Strings))
            out += std::string(" (") + kind_label(k) + ")";
        break;
    }
    return out;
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

std::shared_ptr<const Catalog> build_catalog(std::vector<CatalogInput> rows,
                                             const std::unordered_map<uint32_t, std::string>& asset_paths,
                                             bool indexed, int clue_revision) {
    auto c = std::make_shared<Catalog>();
    c->indexed = indexed;
    // The index's rows come in base-id order already (load_catalog_from_index): sorted
    // only when they are not.
    const auto by_base = [](const CatalogInput& a, const CatalogInput& b) { return a.base_id < b.base_id; };
    if (!std::is_sorted(rows.begin(), rows.end(), by_base)) std::sort(rows.begin(), rows.end(), by_base);
    rows.erase(std::unique(rows.begin(), rows.end(),
                           [](const CatalogInput& a, const CatalogInput& b) { return a.base_id == b.base_id; }),
               rows.end());

    std::unordered_set<uint32_t> rigs_with_animation_sets;
    for (CatalogInput& e : rows) {
        // Before r5, meshes lacked clip facts and an animation bank with materials
        // could be just an import list (axm vs aixm). Keep these at the parent
        // until rebuilt. Inline skeletons still have an unambiguous category.
        if (clue_revision < db::kModelAnimationClueRevision && e.container == "MODL") {
            const auto has = [&](char part) { return e.fact.find(part) != std::string::npos; };
            if (has('g') || (has('a') && has('m') && !has('s'))) e.fact.clear();
        }
        // All banks that reference an external rig without a mesh or inline skeleton
        // contribute the rig, including the materials lists that only import clips.
        if (e.rig_file_id && e.geom && e.fact.find('a') != std::string::npos &&
            e.fact.find('x') != std::string::npos && e.fact.find('g') == std::string::npos)
            rigs_with_animation_sets.insert(e.rig_file_id);
    }

    const size_t n = rows.size();
    c->base_id.resize(n);
    c->kind.resize(n);
    c->leaf.assign(n, 0);
    c->label.resize(n);
    c->size.resize(n);
    c->row_of_base.reserve(n);
    std::unordered_map<std::string, uint16_t> label_ids;
    // How many rows each kind has, and of each size for the kinds split by size.
    std::vector<size_t> count(kKinds, 0);
    std::vector<std::map<uint64_t, size_t>> sizes(kKinds);
    auto size_key = [](const CatalogInput& e) { return (static_cast<uint64_t>(e.width) << 32) | e.height; };
    for (size_t r = 0; r < n; ++r) {
        const CatalogInput& e = rows[r];
        const bool rig_has_animation_set = e.rig_file_id && rigs_with_animation_sets.contains(e.rig_file_id);
        const Kind k = indexed ? classify(e, rig_has_animation_set) : Kind::Unknown;
        const int ki = static_cast<int>(k);
        c->base_id[r] = e.base_id;
        c->kind[r] = static_cast<uint8_t>(k);
        ++count[ki];
        if (indexed && kDefs[ki].by_size && e.width && e.height) ++sizes[ki][size_key(e)];
        std::string lab = type_label(e, k);
        auto [li, fresh] = label_ids.try_emplace(lab, static_cast<uint16_t>(c->labels.size()));
        if (fresh) c->labels.push_back(lab);
        c->label[r] = li->second;
        c->size[r] = e.size;
        c->row_of_base.emplace(e.base_id, static_cast<uint32_t>(r));
    }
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
        auto add_node = [&](const std::string& label, int parent, uint8_t tone) {
            Node nd;
            nd.label = label;
            nd.parent = parent;
            nd.depth = parent < 0 ? 0 : c->nodes[static_cast<size_t>(parent)].depth + 1;
            nd.tone = tone;
            if (parent >= 0) c->nodes[static_cast<size_t>(parent)].has_children = true;
            c->nodes.push_back(std::move(nd));
            return static_cast<int>(c->nodes.size()) - 1;
        };
        for (int k = 0; k < kKinds; ++k) {
            if (!count[k]) continue;
            const KindDef& def = kDefs[k];
            int node = -1;
            std::string path;
            for (int d = 0; d < path_depth(def); ++d) {
                path += (d ? " / " : "") + std::string(def.path[d]);
                auto it = node_at.find(path);
                node = it != node_at.end() ? it->second : (node_at[path] = add_node(def.path[d], node, def.tone));
            }
            kind_leaf[k] = add_leaf(node, def.tone);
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
                                                       CatalogSource* source) {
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
    std::vector<CatalogInput> rows;
    rows.reserve(db::entry_count() + 16);
    // Each loader streams in base-id order; any SQLite failure leaves the catalogue
    // unbuilt (the worker reports it) rather than ready with part of the archive.
    // A stage that fails because the connection went or the file was committed to under
    // it reports that (and is read again), not a failure of the index itself.
    auto must = [&](bool ok, const char* what) {
        if (ok) return;
        if (!unchanged()) throw IndexChangedWhileRead();
        throw std::runtime_error(std::string("the index could not be read (") + what + ")");
    };

    step("Reading entries", 0.05f);
    must(db::load_catalog_entries([&](const db::CatalogEntryRow& r) {
             CatalogInput e;
             e.base_id = r.base_id;
             e.type = r.type;
             e.container = r.container;
             if (e.type == "texture" || e.type == "text") e.magic = r.magic;
             e.size = r.size > 0 ? static_cast<uint64_t>(r.size) : 0;
             e.geom = r.geom;
             rows.push_back(std::move(e));
         }),
         "entries");
    // The rows are in base-id order and so is every stream below: a cursor that only moves
    // forward finds each row, with a search only when a stream is out of step.
    size_t at = 0;
    auto find = [&](uint32_t base) -> CatalogInput* {
        if (at >= rows.size() || rows[at].base_id > base) at = 0;
        if (at < rows.size() && rows[at].base_id < base) {
            if (at + 1 < rows.size() && rows[at + 1].base_id >= base) {
                ++at;
            } else {
                at = static_cast<size_t>(std::lower_bound(rows.begin() + static_cast<long>(at), rows.end(), base,
                                                          [](const CatalogInput& e, uint32_t b) { return e.base_id < b; }) -
                                         rows.begin());
            }
        }
        return at < rows.size() && rows[at].base_id == base ? &rows[at] : nullptr;
    };

    step("Reading texture sizes", 0.40f);
    at = 0;
    must(db::load_texture_sizes([&](uint32_t base, uint32_t w, uint32_t h) {
             if (CatalogInput* e = find(base)) {
                 e->width = w;
                 e->height = h;
             }
         }),
         "texture sizes");

    const int clue_revision = db::clue_revision_of(db::status().clue_provenance);
    step("Reading what each entry holds", 0.55f);
    at = 0;
    must(db::load_entry_facts([&](uint32_t base, const char* kind, uint32_t w, uint32_t h) {
             CatalogInput* e = find(base);
             if (!e) return;
             e->fact = kind ? kind : "";
             if (w && h) {
                 e->width = w;
                 e->height = h;
             }
         }),
         "entry facts");
    at = 0;
    must(db::load_model_rig_links([&](uint32_t base, uint32_t rig_file_id) {
             if (CatalogInput* e = find(base)) e->rig_file_id = rig_file_id;
         }),
         "model rig links");
    at = 0;
    must(db::load_font_glyph_files([&](uint32_t base) {
             if (CatalogInput* e = find(base)) e->glyphs = true;
         }),
         "font links");
    at = 0;
    must(db::load_string_languages([&](uint32_t base, int language) {
             CatalogInput* e = find(base);
             if (e && e->type == "strs") e->fact = db::language_code(language);
         }),
         "string languages");

    step("Reading asset paths", 0.82f);
    std::unordered_map<uint32_t, std::string> paths;
    db::load_model_asset_paths([&](uint32_t base, const char* path) {
        if (path && *path) paths.try_emplace(base, path);  // the first path is the display path
    });

    if (!unchanged()) throw IndexChangedWhileRead();
    step("Building categories", 0.90f);
    auto c = build_catalog(std::move(rows), paths, true, clue_revision);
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
        // Named rows first (real names, then guesses), by their lower-cased name;
        // then the unnamed in base id order -- the classic list's tier order.
        std::vector<std::tuple<bool, std::string, uint32_t>> named;
        named.reserve(names.size());
        std::vector<uint8_t> has(n, 0);
        for (const auto& [row, nm] : names) {
            if (nm.text.empty() || row >= n) continue;
            named.emplace_back(nm.guess, lower(nm.text), row);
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

bool is_id_query(const std::string& query) {
    std::string q;
    for (char ch : query)
        if (ch != ' ') q += ch;
    return !q.empty() && q.size() <= 10 && std::all_of(q.begin(), q.end(), [](char ch) { return ch >= '0' && ch <= '9'; });
}

std::vector<uint32_t> filter_rows(const Catalog& c, const std::vector<uint32_t>& order, int node,
                                  const std::string& query, uint32_t file_id_base,
                                  const std::unordered_map<uint32_t, Name>& names,
                                  const std::vector<uint32_t>& allowed, const std::vector<uint32_t>& name_hits) {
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

    std::vector<uint8_t> hit(c.rows(), 0);
    auto contains = [&](const std::string& s) {
        if (s.size() < q.size()) return false;
        return std::search(s.begin(), s.end(), q.begin(), q.end(), [](char a, char b) {
                   return std::tolower(static_cast<unsigned char>(a)) == b;
               }) != s.end();
    };
    for (const auto& [row, nm] : names)
        if (row < hit.size() && (contains(nm.text) || contains(nm.path))) hit[row] = 1;
    for (uint32_t base : name_hits)
        if (auto it = c.row_of_base.find(base); it != c.row_of_base.end()) hit[it->second] = 1;
    for (uint32_t r : order)
        if (hit[r] && leaf_on[c.leaf[r]] && in_allowed(r)) out.push_back(r);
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
