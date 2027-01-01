/// @file
/// @brief The entry taxonomy (castlemist/db/entry_kind.h): the kinds as one table, the
///        classification of an entry from what the index stores, the extension its
///        bytes are saved with, and the index read that feeds the catalogue.

#include "castlemist/db/entry_kind.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <unordered_set>

#include "castlemist/db/catalog_facts.h"
#include "castlemist/db/catalog_table.h"
#include "castlemist/db/index_db.h"
#include "castlemist/db/type_names.h"

namespace castlemist::db {
namespace {

// ---- the taxonomy, as one table ------------------------------------------------
//
// One row per Kind, in Kind order: its place in the tree (up to three labels), its
// tone, whether its entries are split by size, and what the preview says of it. A
// kind's place can be another kind's parent: Meshes holds the models the index has no
// parts for, and is the parent of the four sorted kinds.
//
// The grouping follows a reference browser; the labels
// in the list's Type column come from castlemist::db's type_names.cpp. hvkC is per-model
// collision (every hvkC is the collision_file_id of a cmaC model row) that maps place,
// so it sits under Maps as "Model collision".

constexpr int kKinds = static_cast<int>(Kind::Count);

constexpr KindDef kDefs[kKinds] = {
    {{"Binaries", "DLL"}, kOther, false, ""},
    {{"Binaries", "EXE"}, kOther, false, ""},
    {{"Bink Videos"}, kCinematics, false, ""},
    {{"Cinematics"}, kCinematics, false, ""},
    {{"Composite Data"}, kOther, false, ""},
    {{"Fonts", "Bitmap", "Font table (AFNT)"}, kOther, false, ""},
    {{"Fonts", "Bitmap", "Glyph pages"}, kOther, false,
     "Letters of one of the game's fonts, as pictures."},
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
    {{"Models", "Animation", "Animation sequences"}, kModels, false, ""},
    {{"Models", "Animation", "Animation sets"}, kModels, false,
     "Only animations. Their skeleton is in another file."},
    {{"Models", "Animation", "Animations"}, kModels, false, ""},
    {{"Models", "Animation", "Bone scales"}, kModels, false, ""},
    {{"Models", "Animation", "Emote animations"}, kModels, false, ""},
    {{"Models", "Animation", "Skeletons"}, kModels, false,
     "Only a skeleton. It can have animations, too."},
    {{"Models", "Meshes"}, kModels, false, ""},
    {{"Models", "Meshes", "Empty"}, kModels, false,
     "Empty: there is nothing in it to show."},
    {{"Models", "Meshes", "Models with animation"}, kModels, false,
     "Can move: it has animations, or its skeleton has some."},
    {{"Models", "Meshes", "Models without animation"}, kModels, false, ""},
    {{"Models", "Meshes", "Only materials"}, kModels, false,
     "Only materials: it has no shape of its own."},
    {{"Shaders"}, kShaders, false, ""},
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

int path_depth(const KindDef& d) { return d.path[2] ? 3 : d.path[1] ? 2 : 1; }

bool starts_with_ci(const std::string& s, const char* p) {
    const size_t n = std::strlen(p);
    if (s.size() < n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(static_cast<unsigned char>(s[i])) != std::tolower(static_cast<unsigned char>(p[i]))) return false;
    return true;
}

} // namespace

const KindDef& kind_def(Kind k) {
    const int i = static_cast<int>(k);
    return kDefs[i < 0 || i >= kKinds ? static_cast<int>(Kind::Unknown) : i];
}

int kind_depth(Kind k) { return path_depth(kind_def(k)); }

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

namespace {

const CatalogInput& input_of(const CatalogInput& e) { return e; }
CatalogInput input_of(const CatalogTable::Row& e) { return e.input(); }

template <class Row>
std::vector<Kind> classify_all(std::vector<Row>& rows, int clue_revision, std::vector<uint8_t>* rig_animated) {
    std::unordered_set<uint32_t> rigs_with_animation_sets;
    for (Row& e : rows) {
        // Before r5, meshes lacked clip facts and an animation bank with materials
        // could be just an import list (axm vs aixm). Keep these at the parent
        // until rebuilt. Inline skeletons still have an unambiguous category.
        if (clue_revision < kModelAnimationClueRevision && e.container == "MODL") {
            const auto has = [&](char part) { return e.fact.find(part) != std::string::npos; };
            if (has('g') || (has('a') && has('m') && !has('s'))) e.fact = {};
        }
        // All banks that reference an external rig without a mesh or inline skeleton
        // contribute the rig, including the materials lists that only import clips.
        if (e.rig_file_id && e.geom && e.fact.find('a') != std::string::npos &&
            e.fact.find('x') != std::string::npos && e.fact.find('g') == std::string::npos)
            rigs_with_animation_sets.insert(e.rig_file_id);
    }
    std::vector<Kind> kinds(rows.size());
    if (rig_animated) rig_animated->assign(rows.size(), 0);
    for (size_t r = 0; r < rows.size(); ++r) {
        const CatalogInput& e = input_of(rows[r]);
        const bool rig = e.rig_file_id && rigs_with_animation_sets.contains(e.rig_file_id);
        kinds[r] = classify(e, rig);
        if (rig_animated) (*rig_animated)[r] = rig;
    }
    return kinds;
}

} // namespace

std::vector<Kind> classify_rows(std::vector<CatalogInput>& rows, int clue_revision, std::vector<uint8_t>* rig_animated) {
    return classify_all(rows, clue_revision, rig_animated);
}

std::vector<Kind> classify_rows(std::vector<CatalogTable::Row>& rows, int clue_revision) {
    return classify_all(rows, clue_revision, nullptr);
}

std::string file_extension(const CatalogInput& e) {
    const std::string& t = e.type;
    // A fourcc as an extension: lower case, letters and digits only.
    const auto from_fourcc = [](const std::string& s) {
        std::string out = ".";
        for (const char ch : s) {
            if (!std::isalnum(static_cast<unsigned char>(ch))) return std::string();
            out += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        return out.size() > 1 ? out : std::string();
    };
    if (t == "packfile") {
        const std::string ext = from_fourcc(e.container);
        return ext.empty() ? ".pf" : ext;
    }
    if (t == "texture") {
        const std::string ext = from_fourcc(e.magic);
        return ext.empty() ? ".atex" : ext;
    }
    if (t == "text") {
        static const std::map<std::string, const char*> by_fact = {
            {"actionscript", ".as"}, {"css", ".css"}, {"html", ".html"}, {"javascript", ".js"},
            {"json", ".json"}, {"php", ".php"}, {"xml", ".xml"},
        };
        const auto it = by_fact.find(e.fact);
        return it == by_fact.end() ? ".txt" : it->second;  // documentation, license, plain
    }
    if (t == "bink") return e.magic.rfind("KB2", 0) == 0 ? ".bk2" : ".bik";
    if (t == "ttf") return e.magic == "OTTO" ? ".otf" : ".ttf";
    if (t == "woff") return e.magic == "wOF2" ? ".woff2" : ".woff";
    static const std::map<std::string, const char*> by_type = {
        {"dds", ".dds"}, {"strs", ".strs"}, {"riff", ".riff"}, {"webp", ".webp"}, {"png", ".png"},
        {"jpeg", ".jpg"}, {"exe", ".exe"}, {"dll", ".dll"}, {"asnd", ".asnd"}, {"ogg", ".ogg"},
        {"mp3", ".mp3"}, {"eot", ".eot"}, {"swf", ".swf"}, {"pak", ".pak"}, {"icu", ".dat"},
    };
    const auto it = by_type.find(t);
    return it == by_type.end() ? ".bin" : it->second;  // v8, binary, empty, unknown
}

template <class Row, class Store>
static const char* read_inputs(std::vector<Row>& rows, const std::function<void(const char*, float)>& step, Store store) {
    const auto tell = [&](const char* stage, float fraction) {
        if (step) step(stage, fraction);
    };
    rows.clear();
    // Only a capacity hint. The guarded read below still decides which rows may answer.
    rows.reserve(status().rows);
    // Each loader streams in base-id order; any SQLite failure leaves the rows
    // incomplete (the caller reports it) rather than ready with part of the archive.
    tell("Reading entries", 0.05f);
    if (!load_catalog_entries([&](const CatalogEntryRow& r) {
            Row e;
            e.base_id = r.base_id;
            e.type = store(r.type);
            e.container = store(r.container);
            // The magic where a kind, a label or an extension reads it.
            if (e.type == "texture" || e.type == "text" || e.type == "bink" || e.type == "ttf" || e.type == "woff")
                e.magic = store(r.magic);
            e.size = r.size > 0 ? static_cast<uint64_t>(r.size) : 0;
            e.geom = r.geom;
            rows.push_back(std::move(e));
        }))
        return "entries";
    // The rows are in base-id order and so is every stream below: a cursor that only moves
    // forward finds each row, with a search only when a stream is out of step.
    size_t at = 0;
    auto find = [&](uint32_t base) -> Row* {
        if (at >= rows.size() || rows[at].base_id > base) at = 0;
        if (at < rows.size() && rows[at].base_id < base) {
            if (at + 1 < rows.size() && rows[at + 1].base_id >= base) {
                ++at;
            } else {
                at = static_cast<size_t>(std::lower_bound(rows.begin() + static_cast<long>(at), rows.end(), base,
                                                          [](const Row& e, uint32_t b) { return e.base_id < b; }) -
                                         rows.begin());
            }
        }
        return at < rows.size() && rows[at].base_id == base ? &rows[at] : nullptr;
    };

    tell("Reading texture sizes", 0.40f);
    at = 0;
    if (!load_texture_sizes([&](uint32_t base, uint32_t w, uint32_t h) {
            if (Row* e = find(base)) {
                e->width = w;
                e->height = h;
            }
        }))
        return "texture sizes";

    tell("Reading what each entry holds", 0.55f);
    at = 0;
    if (!load_entry_facts([&](uint32_t base, const char* kind, uint32_t w, uint32_t h) {
            Row* e = find(base);
            if (!e) return;
            e->fact = store(kind ? kind : "");
            if (w && h) {
                e->width = w;
                e->height = h;
            }
        }))
        return "entry facts";
    at = 0;
    if (!load_model_rig_links([&](uint32_t base, uint32_t rig_file_id) {
            if (Row* e = find(base)) e->rig_file_id = rig_file_id;
        }))
        return "model rig links";
    at = 0;
    if (!load_font_glyph_files([&](uint32_t base) {
            if (Row* e = find(base)) e->glyphs = true;
        }))
        return "font links";
    at = 0;
    if (!load_string_languages([&](uint32_t base, int language) {
            Row* e = find(base);
            if (e && e->type == "strs") e->fact = store(language_code(language));
        }))
        return "string languages";
    return nullptr;
}

const char* load_catalog_inputs(std::vector<CatalogInput>& rows, const std::function<void(const char*, float)>& step) {
    return read_inputs(rows, step, [](const char* s) { return s; });
}

const char* CatalogTable::read(const std::function<void(const char*, float)>& step) {
    rows.clear();
    strings_.clear();
    // Rehashing an unordered_set preserves references to its strings.
    return read_inputs(rows, step, [this](const char* s) -> Text {
        if (!*s) return {};
        return Text(*strings_.insert(s).first);
    });
}

} // namespace castlemist::db
