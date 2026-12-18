/// @file
/// @brief guess_model_name() and the clue adapters (name_guess.h).
///
/// The generic-token lists below come from a sample of 602 MODL+GEOM entries of a
/// retail Gw2.dat (one in every ~307 by baseId, 2026-12-05): 48% name at least one
/// mesh, 24% a material. The most common mesh names were Maya defaults
/// ("polysurface" 159, "panel"/"pannel" 70, "lod" 31, "pasted", "pcube",
/// "extrudedsurf", "clothstatic<x>"), and the most common material names were
/// shader slots ("AmatShader<n>" in most models that name one, "DIFFUSE",
/// "Alpha", "LOD_MAT", "lambert1", "ArmorSingle"/"ArmorDouble1").

#include "castlemist/extract/name_guess.h"

#include "castlemist/format/content_map.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <map>
#include <span>
#include <tuple>

namespace castlemist::extract {

namespace {

constexpr size_t kMaxRaw = 256;    // longer inputs are cut here before they are read
constexpr size_t kMaxLabel = 48;   // longest label shown
constexpr size_t kMaxName = 64;    // longest sibling / map name shown

std::string lower(std::string_view s) {
    std::string r(s);
    for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return r;
}

bool in(std::string_view word, std::span<const std::string_view> list) {
    return std::find(list.begin(), list.end(), word) != list.end();
}

// Words that only ever describe the tool or the shader slot, dropped from a label.
constexpr std::string_view kGenericWords[] = {
    "amat", "shader", "shaders", "mat", "mtl", "material", "materials", "tex", "texture",
    "textures", "diffuse", "alpha", "lod", "lambert", "blinn", "phong", "default", "test",
    "temp", "tmp", "pasted", "import", "orig", "copy", "new", "old", "final", "double", "single",
    "geo", "mesh", "sg", "standard", "shading", "group", "main", "mask", "masks", "low", "high",
    "med", "res",
};

bool generic_word(const std::string& w) {
    return in(w, kGenericWords);
}

// Labels that are a word or two of tool output on their own: no guess from them.
constexpr std::string_view kWeakLabels[] = {
    "armor", "skin", "icon", "decal", "glow", "tile", "solid", "opaque", "transparent", "cutout",
    "add", "fx", "vfx", "light", "dark", "base", "body", "default", "color", "colour", "black",
    "white", "blank", "dummy", "null", "unknown", "untitled", "object", "model",
};

bool weak_label(const std::string& joined_lower) {
    return in(joined_lower, kWeakLabels);
}

// A label that names a surface rather than a thing: kept, but outranked by any other.
constexpr std::string_view kSurfaceLabels[] = {
    "wood", "metal", "stone", "brick", "rock", "rocks", "grass", "leaves", "leaf", "plaster",
    "thatch", "rope", "ropes", "trim", "water", "mud", "glass", "fur", "hair", "eyes", "cloth",
    "leather", "gold", "iron", "sand", "dirt", "moss", "ivy", "bark", "roof", "tiles", "plank",
    "planks", "fabric", "paper", "crystal", "ice", "snow", "lava", "steel", "bone", "bones",
    "teeth", "tooth",
};

bool surface_label(const std::string& joined_lower) {
    return in(joined_lower, kSurfaceLabels);
}

constexpr std::string_view kWeakMeshLabels[] = {
    "panel", "pannel", "lod", "mesh", "pasted", "base", "import", "pcube", "pcylinder",
    "psphere", "pplane", "ptorus", "pcone", "ppipe", "conegeo", "decalvolume", "decal", "asset",
    "root", "roots", "clean", "glow", "lines", "shell", "geo", "object", "group", "model",
    "null", "default", "temp", "poly", "shape", "transform", "node", "surface", "plane", "cube",
    "sphere", "cylinder", "box", "collision", "coll", "shadow", "cloth", "body", "polysurf",
    "combined", "merged", "polys",
};

// Tool output a mesh word starts with ("polysurface12" decodes as "polysurface").
constexpr std::string_view kToolMeshPrefixes[] = {
    "polysurface", "clothstatic", "extrudedsurf", "temppoly", "polygon", "nurbs",
};

// Marks an exporter or Maya adds after the name, measured over every model on 2026-12-16
// (name_guess_dat's label64_change_count): the export's "<name>_file_<n>" (33254 "wings
// file h", 37985 "reptile file") and Maya's duplicates ("bow dup", "saddle  dupe", "furr
// dupextr", cut from "dupextract"). Only after another word: "file cabinet" and a whole
// name "file" or "dupeguard" keep their word (review R47 L4).
bool mesh_marker(std::string_view w) {
    return w == "file" || w == "dup" || w == "dupe" || w.rfind("dupex", 0) == 0;
}

// kGenericWords that qualify the word after them ("old gate", "new gate", "double door",
// "high wall"): beside other words such a word stays before a word that is kept and goes
// anywhere else ("choya    low10": a trailing level-of-detail mark; "main group09":
// nothing left to qualify). The other kGenericWords name the tool or slot and always go
// beside other words (review R47 L4). Over every model's whole mesh names (2026-12-17)
// these words lead a name as a qualifier ("new eyes", "low fabric", "main gems") and end
// one as a mark ("bodytop low" 126 times, "armor final", "orb new", "wing single").
constexpr std::string_view kMeshQualifiers[] = {
    "old", "new", "high", "low", "double", "single", "final", "main",
};

// One word of a mesh label (lowercase letters) as a label word, or "" when generic.
// `among`: the name has other words, so a word that only names the tool or slot
// (kGenericWords but kMeshQualifiers, which mesh_words() places) goes, as in a material
// name, and so does a marker after the first word (mesh_marker). A name of one word
// keeps the rules it had before the split.
std::string mesh_word(std::string_view word, bool among, bool after_first) {
    if (word.size() < 3) return {};
    std::string w(word.substr(0, kMaxLabel));
    for (const char* p : {"pasted", "import"})
        if (w.rfind(p, 0) == 0 && w.size() >= std::char_traits<char>::length(p) + 4)
            w = w.substr(std::char_traits<char>::length(p));
    for (std::string_view p : kToolMeshPrefixes)
        if (w.rfind(p, 0) == 0) return {};
    if (in(w, kWeakMeshLabels)) return {};
    if (among && after_first && mesh_marker(w)) return {};
    if (among && generic_word(w) && !in(w, kMeshQualifiers)) return {};
    return w;
}

// A mesh label every word of which names a surface ("teeth", "hair eyes").
bool surface_mesh_label(const std::string& label_lower) {
    for (size_t at = 0; at < label_lower.size();) {
        size_t end = label_lower.find(' ', at);
        if (end == std::string::npos) end = label_lower.size();
        if (!surface_label(label_lower.substr(at, end - at))) return false;
        at = end + 1;
    }
    return !label_lower.empty();
}

// Up to the first NUL (the file stores C strings) and kMaxRaw bytes.
std::string_view c_string(std::string_view s) {
    const size_t nul = s.find('\0');
    if (nul != std::string_view::npos) s = s.substr(0, nul);
    return s.substr(0, std::min(s.size(), kMaxRaw));
}

bool printable_ascii(std::string_view s) {
    for (char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || u > 0x7E) return false;
    }
    return true;
}

// Strip one of `suffixes` from a lower-case word when enough is left ("woodmat" -> "wood").
std::string strip_suffix(const std::string& w) {
    for (const char* s : {"material", "texture", "shader", "amat", "mat", "tex"}) {
        const size_t n = std::char_traits<char>::length(s);
        if (w.size() >= n + 3 && w.compare(w.size() - n, n, s) == 0) return w.substr(0, w.size() - n);
    }
    return w;
}

// "KiteCityBoat_02" -> {"Kite","City","Boat"}; "LODMat" -> {"LOD","Mat"}; digits and
// separators split words and are dropped.
std::vector<std::string> split_words(std::string_view seg) {
    std::vector<std::string> words;
    std::string cur;
    auto flush = [&] {
        if (!cur.empty()) words.push_back(cur);
        cur.clear();
    };
    for (size_t i = 0; i < seg.size(); ++i) {
        const char c = seg[i];
        if (!std::isalpha(static_cast<unsigned char>(c))) {
            flush();
            continue;
        }
        if (!cur.empty() && std::isupper(static_cast<unsigned char>(c))) {
            const bool prev_lower = std::islower(static_cast<unsigned char>(cur.back()));
            const bool next_lower = i + 1 < seg.size() && std::islower(static_cast<unsigned char>(seg[i + 1]));
            // aB -> a|B; ABc -> A|Bc (the end of an acronym)
            if (prev_lower || (next_lower && cur.size() > 1)) flush();
        }
        cur.push_back(c);
    }
    flush();
    return words;
}

std::string title_word(const std::string& w) {
    bool all_upper = true;
    for (char c : w) all_upper &= std::isupper(static_cast<unsigned char>(c)) != 0;
    if (all_upper && w.size() <= 3) return w;  // an acronym: AOE, FX
    std::string r = lower(w);
    r[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(r[0])));
    return r;
}

// A whole name Maya or another tool gives by default ("pCube1", "polySurface12",
// "lambert3SG", "initialShadingGroup", "polySurfaceShape4"): compared in lower case,
// without its digit suffix, an "sg" (shading group) or "shape" suffix and the digits
// before that. Only a whole '_'-separated part matches, so a real compound name
// that merely contains such a word ("CubeHouse", "BlinnLantern") is kept.
constexpr std::string_view kToolDefaults[] = {
    "pcube", "pcylinder", "psphere", "pplane", "ptorus", "pcone", "ppipe", "pprism", "ppyramid",
    "phelix", "psoccerball", "polysurface", "polysurf", "polygon", "nurbssphere", "nurbscube",
    "nurbsplane", "nurbscylinder", "nurbscone", "nurbstorus", "nurbscircle", "extrudedsurface",
    "lambert", "blinn", "phong", "phonge", "anisotropic", "rampshader", "surfaceshader",
    "layeredshader", "usebackground", "standardsurface", "aistandardsurface", "aistandard",
    "initialshadinggroup", "initialparticlese", "initialmaterialinfo", "defaultmaterial",
    "default", "material", "transform", "group", "null", "mesh", "shader", "stingraypbs",
};

bool tool_default(std::string_view part) {
    std::string w = lower(part);
    auto strip_digits = [&] {
        while (!w.empty() && std::isdigit(static_cast<unsigned char>(w.back()))) w.pop_back();
    };
    strip_digits();
    for (const char* sfx : {"sg", "shape"}) {
        const size_t n = std::char_traits<char>::length(sfx);
        if (w.size() > n && w.compare(w.size() - n, n, sfx) == 0) {
            w.resize(w.size() - n);
            strip_digits();
        }
    }
    return in(w, kToolDefaults);
}

// Whether a last word that may be cut short could be the start of a tool word ("polysur"
// of "polysurface", "pcyl" of "pcylinder", "fil" of "file"): then mesh_words() never
// keeps it.
bool tool_word_start(std::string_view w) {
    constexpr std::string_view kMarkerWords[] = {"file", "dupextract"};  // mesh_marker's
    auto starts = [&](std::span<const std::string_view> list) {
        for (std::string_view v : list)
            if (v.size() > w.size() && v.compare(0, w.size(), w) == 0) return true;
        return false;
    };
    return starts(kToolMeshPrefixes) || starts(kWeakMeshLabels) || starts(kGenericWords) ||
           starts(kToolDefaults) || starts(kMarkerWords);
}

// mesh_label()'s label, and whether it rests on a last word that may be cut short.
struct MeshWords {
    std::string label;
    bool tentative = false;
};

MeshWords mesh_words(std::string_view raw) {
    raw = c_string(raw);
    // labelName64's suffix (the token's top nibble) belongs to no word.
    if (raw.size() >= 2 && std::isdigit(static_cast<unsigned char>(raw[raw.size() - 1])) &&
        std::isdigit(static_cast<unsigned char>(raw[raw.size() - 2])))
        raw.remove_suffix(2);
    for (char c : raw)
        if ((c < 'a' || c > 'z') && c != ' ') return {};  // labelName64 yields lowercase letters and spaces
    std::vector<std::string_view> words;
    for (size_t at = 0; at < raw.size();) {
        if (raw[at] == ' ') {
            ++at;
            continue;
        }
        size_t end = raw.find(' ', at);
        if (end == std::string_view::npos) end = raw.size();
        words.push_back(raw.substr(at, end - at));
        at = end;
    }
    if (words.empty()) return {};
    if (words.size() == 1) return {mesh_word(words[0], false, false).substr(0, kMaxLabel), false};
    // A token holds twelve letters: when all twelve are used, the last word may be cut
    // short. Beside a word that names the mesh it is a fragment of unknown length and goes
    // ("astral manti", "lantern pcyl"). When nothing else names it ("mesh lantern", "new
    // pandafur") it stays, as a weaker vote (review R47 M3), unless it could be the start
    // of a tool word ("mesh polysur") or has under six letters: the archive's four- and
    // five-letter last words are mostly what Maya's "pasted__" or "merged_" left of a name
    // ("pasted  wiza", "pasted  sacr", " merged bill"; 2026-12-17).
    const bool cut_last = raw.size() == 12;
    std::vector<std::string> kept(words.size());  // each word as a label word, "" when it goes
    bool named = false;                            // a word other than a qualifier is kept
    auto qualifier = [](const std::string& w) { return in(w, kMeshQualifiers); };
    for (size_t k = 0; k + (cut_last ? 1 : 0) < words.size(); ++k) {
        kept[k] = mesh_word(words[k], true, k > 0);
        named |= !kept[k].empty() && !qualifier(kept[k]);
    }
    bool tentative = false;
    if (cut_last && !named && !tool_word_start(words.back())) {
        std::string w = mesh_word(words.back(), true, true);  // "b pastedarro" -> "arro": too short
        if (w.size() >= 6 && !qualifier(w)) {
            kept.back() = std::move(w);
            tentative = true;
        }
    }
    // A qualifier stays only before a word that names the mesh.
    std::vector<std::string> label_words;
    for (size_t k = 0; k < words.size(); ++k) {
        if (kept[k].empty()) continue;
        if (qualifier(kept[k])) {
            bool before = false;
            for (size_t j = k + 1; j < words.size() && !before; ++j)
                before = !kept[j].empty() && !qualifier(kept[j]);
            if (!before) continue;
        }
        if (std::find(label_words.begin(), label_words.end(), kept[k]) == label_words.end())
            label_words.push_back(kept[k]);
    }
    MeshWords m;
    for (const std::string& w : label_words) m.label += (m.label.empty() ? "" : " ") + w;
    m.label = m.label.substr(0, kMaxLabel);
    m.tentative = tentative && !m.label.empty();
    return m;
}

// One ':'-separated part of a material name as a label, or "".
std::string segment_label(std::string_view seg) {
    // Maya's paste/import prefixes, repeated: "pasted__pasted__AmatShader98".
    for (bool again = true; again;) {
        again = false;
        for (const char* p : {"pasted_", "import_", "temp_", "tmp_"}) {
            const size_t n = std::char_traits<char>::length(p);
            if (seg.size() > n && lower(seg.substr(0, n)) == p) {
                seg.remove_prefix(n);
                while (!seg.empty() && seg.front() == '_') seg.remove_prefix(1);
                again = true;
            }
        }
    }
    // Whole tool defaults go before the words are split ("pCube1" would else be "Cube").
    std::string rest;
    for (size_t at = 0; at <= seg.size();) {
        size_t end = seg.find('_', at);
        if (end == std::string_view::npos) end = seg.size();
        const std::string_view part = seg.substr(at, end - at);
        if (!part.empty() && !tool_default(part)) {
            if (!rest.empty()) rest += '_';
            rest.append(part);
        }
        at = end + 1;
    }
    std::vector<std::string> kept;
    size_t letters = 0;
    for (const std::string& w : split_words(rest)) {
        std::string lw = lower(w);
        const std::string stem = strip_suffix(lw);
        const bool stripped = stem.size() != lw.size();
        if (generic_word(lw) || generic_word(stem)) continue;
        bool acronym = true;
        for (char c : w) acronym &= std::isupper(static_cast<unsigned char>(c)) != 0;
        if (w.size() < 3 && !(acronym && w.size() == 2)) continue;  // "t_rug" -> "rug"; keeps "FX"
        kept.push_back(stripped ? title_word(stem) : title_word(w));
        letters += kept.back().size();
    }
    if (kept.empty() || letters < 3) return {};
    std::string label;
    for (const std::string& w : kept) {
        if (label.size() + 1 + w.size() > kMaxLabel) break;
        if (!label.empty()) label += ' ';
        label += w;
    }
    if (label.empty() || weak_label(lower(label))) return {};
    return label;
}

// A display string from outside the file (an API name): valid UTF-8, control
// characters removed, cut to kMaxName bytes on a character boundary. "" if invalid.
std::string clean_utf8(std::string_view raw) {
    raw = c_string(raw);
    std::string out;
    for (size_t i = 0; i < raw.size();) {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (n == 0 || i + n > raw.size()) return {};
        for (size_t k = 1; k < n; ++k)
            if ((static_cast<unsigned char>(raw[i + k]) & 0xC0) != 0x80) return {};
        // Only the shortest form of a Unicode scalar value: no overlong encoding
        // (C0, C1, E0 80..9F, F0 80..8F), no surrogate (ED A0..BF) and nothing past
        // U+10FFFF (F4 90.., F5..F7).
        const unsigned char c1 = n > 1 ? static_cast<unsigned char>(raw[i + 1]) : 0;
        if ((n == 2 && c < 0xC2) || (n == 3 && c == 0xE0 && c1 < 0xA0) || (n == 3 && c == 0xED && c1 >= 0xA0) ||
            (n == 4 && c == 0xF0 && c1 < 0x90) || (n == 4 && c == 0xF4 && c1 >= 0x90) || (n == 4 && c > 0xF4))
            return {};
        if (out.size() + n > kMaxName) break;
        if (n == 1 && (c < 0x20 || c == 0x7F)) {
            if (!out.empty() && out.back() != ' ') out += ' ';
        } else {
            out.append(raw.substr(i, n));
        }
        i += n;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    size_t b = 0;
    while (b < out.size() && out[b] == ' ') ++b;
    return out.substr(b);
}

std::string quote_raw(std::string_view raw) {
    // For the reason text: the raw value, made safe to show.
    std::string s;
    for (char c : c_string(raw)) {
        const unsigned char u = static_cast<unsigned char>(c);
        s += (u < 0x20 || u > 0x7E) ? '?' : c;
        if (s.size() >= 80) {
            s += "...";
            break;
        }
    }
    return "'" + s + "'";
}

// A display name cut to @p max bytes on a UTF-8 character boundary, with an ellipsis
// when cut. @p s is clean_utf8() output (valid UTF-8).
std::string cut_utf8(const std::string& s, size_t max) {
    if (s.size() <= max) return s;
    static const char kEllipsis[] = "\xE2\x80\xA6";  // U+2026
    size_t n = max >= 3 ? max - 3 : 0;
    while (n > 0 && (static_cast<unsigned char>(s[n]) & 0xC0) == 0x80) --n;  // not inside a character
    std::string out = s.substr(0, n);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out + kEllipsis;
}

// The longest sibling name shown beside a label: "bow (like: Verdant Bow)".
constexpr size_t kMaxBesideLabel = 32;

// A sibling's strength, for best_sibling(): shared entries, rarest, sum of uses.
struct Strength {
    size_t shared = 0;
    uint32_t rarest = UINT32_MAX;
    uint64_t uses = 0;
};

Strength strength_of(const GuessSibling& s) {
    Strength k;
    for (uint32_t u : s.users) {
        if (u < 2 || u > kSiblingMaxModels) continue;  // not shared, or not rare
        ++k.shared;
        k.rarest = std::min(k.rarest, u);
        k.uses += u;
    }
    return k;
}

std::string sibling_who(const GuessSibling& s, const std::string& name) {
    const std::string kind = clean_utf8(s.kind);
    return (kind.empty() ? std::string("named object") : kind) + " '" + name + "'";
}

std::string sibling_reason(const GuessSibling& s, const std::string& name) {
    const Strength k = strength_of(s);
    std::string r = sibling_who(s, name) + " names model " + std::to_string(s.model) + ", which shares ";
    if (k.shared == 1) {
        r += "texture " + (s.texture_file_id ? std::to_string(s.texture_file_id) + " " : std::string()) + "with this one";
    } else {
        r += std::to_string(k.shared) + " textures with this one";
        if (s.texture_file_id) r += " (the rarest " + std::to_string(s.texture_file_id) + ")";
    }
    r += "; " + std::to_string(k.rarest) + " models use " + (k.shared == 1 ? "it" : "the rarest");
    return r;
}

NameGuess from_siblings(const std::vector<GuessSibling>& siblings, SiblingRule rule) {
    const GuessSibling* best = best_sibling(siblings, rule);
    if (!best) return {};
    const std::string name = clean_utf8(best->name);
    NameGuess g;
    g.source = GuessSource::Sibling;
    g.text = "like: " + name;
    g.reason = sibling_reason(*best, name);
    return g;
}

// A label with a sibling beside it, when one passes AnyRare (owner decision on review
// R25 M3: the sibling never replaces the label). The label alone otherwise.
NameGuess label_with_sibling(const NameGuess& label, const std::vector<GuessSibling>& siblings) {
    const GuessSibling* best = best_sibling(siblings, SiblingRule::AnyRare);
    if (!best) return label;
    const std::string name = clean_utf8(best->name);
    NameGuess g;
    g.source = GuessSource::LabelAndSibling;
    g.text = label.text + " (like: " + cut_utf8(name, kMaxBesideLabel) + ")";
    g.reason = label.reason + "; also " + sibling_reason(*best, name);
    return g;
}

NameGuess from_labels(const std::vector<std::string>& materials, const std::vector<std::string>& meshes) {
    struct Cand {
        std::string label, raw;
        bool from_material = false;
        bool mesh_vote = false;   // a mesh name voted for it
        bool tentative = true;    // every vote was a last word that may be cut short
        bool implicit = false;    // no label: the first words two mesh phrases share
        int score = 0;
        size_t order = 0;
        std::vector<std::string> words;  // the key's words, in order
    };
    std::map<std::string, Cand> cands;
    size_t order = 0;
    auto add = [&](const std::string& label, const std::string& raw, bool material, bool tentative) {
        if (label.empty()) return;
        const std::string key = lower(label);
        Cand& c = cands[key];
        if (c.label.empty()) {
            c.label = label;
            c.raw = raw;
            c.from_material = material;
            c.order = order;
            for (size_t at = 0; at < key.size();) {
                size_t end = key.find(' ', at);
                if (end == std::string::npos) end = key.size();
                if (end > at) c.words.push_back(key.substr(at, end - at));
                at = end + 1;
            }
        }
        c.mesh_vote |= !material;
        c.tentative &= tentative;
        // A mesh label is words (mesh_label); it names a surface when all its words do. A last
        // word kept although it may be cut short (MeshWords::tentative) counts as a surface.
        c.score += (tentative || (material ? surface_label(key) : surface_mesh_label(key))) ? 1 : 2;
        ++order;
    };
    const size_t n = std::max(materials.size(), meshes.size());
    for (size_t i = 0; i < n; ++i) {
        if (i < meshes.size()) {
            const MeshWords m = mesh_words(meshes[i]);
            add(m.label, meshes[i], false, m.tentative);
        }
        if (i < materials.size()) add(material_label(materials[i]), materials[i], true, false);
    }
    // The whole mesh name splits a phrase off a shorter label: "bike  sets m" is "bike sets"
    // beside the "bike" of the model's other meshes and materials, which used to share its
    // votes (review R47 M1: 3720497's six "bike" votes became four, and "actionpoint" won).
    // So a candidate counts the votes of those that agree with it: a label that is a mesh
    // phrase's first words agrees with that phrase, both ways (but a surface gathers no
    // phrase's votes: lends) -- the cut-off decode gave the first word, so these are the
    // votes the phrase had before the split. A later word is no
    // such evidence: "fur" does not gather "neck fur" and "tail fur" (3376289). A
    // candidate's group is itself and those that agree with it; the group with the most
    // votes wins, then the one seen first, then the longer phrase. A root shared by two
    // phrases ("rig shield", "rig door") outvotes either of them, so the guess falls back to
    // the shorter "rig", as before the split. When no label is that root ("ear fur" and
    // "ear tuffs", 3376289), the first words the phrases share stand in for it, with no
    // vote of their own (Cand::implicit); a root of qualifiers or surfaces only ("old gate"
    // and "old door", "hair teeth" and "hair door") is none. With one phrase the phrase wins: same votes, seen as early, longer. A
    // phrase of materials only ("Kite City Boat") groups with nothing, as before the split.
    auto agrees = [](const Cand& shorter, const Cand& longer) {  // shorter: longer's first words
        return longer.mesh_vote && shorter.words.size() < longer.words.size() &&
               std::equal(shorter.words.begin(), shorter.words.end(), longer.words.begin());
    };
    std::map<std::string, Cand> roots;
    for (const auto& [k, c] : cands) {
        if (!c.mesh_vote) continue;
        std::string key;
        bool qualifiers_only = true;
        for (size_t w = 0; w + 1 < c.words.size(); ++w) {
            key += (w ? " " : "") + c.words[w];
            qualifiers_only &= in(c.words[w], kMeshQualifiers);
            if (qualifiers_only || surface_mesh_label(key) || cands.count(key)) continue;
            Cand& r = roots[key];
            if (!r.implicit || c.order < r.order) {
                r.label = key;
                r.raw = c.raw;
                r.order = c.order;
                r.words.assign(c.words.begin(), c.words.begin() + static_cast<std::ptrdiff_t>(w + 1));
            }
            r.implicit = true;
            r.tentative = false;
        }
    }
    cands.merge(roots);
    // `d` lends its votes to `c`: d is c's first words, or c is d's and names a thing, not a
    // surface ("ice" gathers no "ice tail" and "ice legs", 3376248), as a surface counts half.
    auto lends = [&](const std::string& c_key, const Cand& c, const Cand& d) {
        return agrees(d, c) || (agrees(c, d) && !surface_mesh_label(c_key));
    };
    // A group whose votes all rest on a last word that may be cut short ranks below any
    // other: it is the fallback for a file with no whole label, never a rival to one (half
    // votes of "humanma" outvoted the material "IMP Hair", 196066).
    struct Group {
        const Cand* c;
        bool firm;  // a member has a vote of whole words
        int score;
        size_t order;
    };
    std::vector<Group> groups;
    for (const auto& [k, c] : cands) {
        Group g{&c, false, 0, c.order};
        for (const auto& [k2, d] : cands)
            if (&d == &c || lends(k, c, d)) {
                g.firm |= !d.implicit && !d.tentative;
                g.score += d.score;
                g.order = std::min(g.order, d.order);
            }
        groups.push_back(g);
    }
    const Group* best = nullptr;
    for (const Group& g : groups)
        if (!best || (g.firm && !best->firm) ||
            (g.firm == best->firm && g.score > best->score) ||
            (g.firm == best->firm && g.score == best->score &&
             (g.order < best->order ||
              (g.order == best->order &&
               (g.c->words.size() > best->c->words.size() ||
                (g.c->words.size() == best->c->words.size() && g.c->order < best->c->order))))))
            best = &g;
    if (!best) return {};
    const Cand& won = *best->c;
    const std::string won_key = lower(won.label);
    NameGuess g;
    g.source = GuessSource::ArtistLabel;
    g.text = won.label;
    g.reason = std::string(won.implicit ? "the start of mesh name " : won.from_material ? "material name " : "mesh name ") +
               quote_raw(won.raw);
    if (won.tentative) g.reason += " (its last word may be cut short)";
    // The labels that lent it their votes, then the rest.
    for (const bool agreeing : {true, false}) {
        size_t shown = 0;
        for (const auto& [k, c] : cands) {
            if (&c == &won || c.implicit || lends(won_key, won, c) != agreeing) continue;
            if (shown++ == 3) {
                g.reason += " ...";
                break;
            }
            g.reason += (shown == 1 ? (agreeing ? "; agreeing labels: " : "; other labels: ") : ", ") + c.label;
        }
    }
    return g;
}

// Up to this many maps, the map that places the model most is named; past it the
// model is a shared prop and the text says how many maps place it.
constexpr uint32_t kMapsNamed = 3;

NameGuess from_maps(const std::vector<GuessMap>& maps, uint32_t map_total, bool map_total_capped) {
    struct Agg {
        std::string name;
        bool named = false;
        uint64_t placements = 0;
        size_t order = 0;
    };
    // One map per API map id (its map files: instances, variants of one map), else per
    // map file; names are shown as the API gives them (owner decision on review R25 L1:
    // no placeholder or private-variant rewriting).
    std::map<std::tuple<int, uint32_t, std::string>, Agg> by_map;
    size_t order = 0, given = 0;
    for (const GuessMap& m : maps) {
        std::string n = clean_utf8(m.name);
        if (n.empty()) continue;
        ++given;
        const std::tuple<int, uint32_t, std::string> key =
            m.named && m.map_id ? std::make_tuple(0, m.map_id, std::string())
            : m.entry           ? std::make_tuple(1, m.entry, std::string())
                                : std::make_tuple(2, 0u, n);
        Agg& a = by_map[key];
        if (a.name.empty()) {
            a.name = n;
            a.named = m.named;
            a.order = order++;
        }
        a.placements += std::max<uint32_t>(1, m.placements);
    }
    if (by_map.empty()) return {};
    // A named map before a stand-in, then the most placements, then the first given.
    const Agg* best = nullptr;
    for (const auto& [k, a] : by_map)
        if (!best || (a.named && !best->named) ||
            (a.named == best->named &&
             (a.placements > best->placements || (a.placements == best->placements && a.order < best->order))))
            best = &a;
    const uint64_t files = std::max<uint64_t>(map_total, given);
    // Every map file was looked at: count maps. Otherwise only the map files are counted.
    const bool all_seen = files <= given && !map_total_capped;
    const uint64_t distinct = by_map.size();
    NameGuess g;
    g.source = GuessSource::MapUsage;
    const std::string count = std::to_string(best->placements) + (best->placements == 1 ? " time" : " times");
    if (all_seen && distinct <= kMapsNamed) {
        g.text = "prop from " + best->name;
        g.reason = "placed in map '" + best->name + "' " + count;
        if (distinct > 1)
            g.reason += " and in " + std::to_string(distinct - 1) + " other map" + (distinct == 2 ? "" : "s");
    } else if (all_seen) {
        g.text = "prop in " + std::to_string(distinct) + " maps";
        g.reason = "placed in " + std::to_string(distinct) + " maps, most often in '" + best->name + "' (" + count + ")";
    } else {
        const std::string n = std::to_string(files) + (map_total_capped ? "+" : "");
        g.text = "prop in " + n + " map entries";
        g.reason = "placed by " + n + " map files (several can belong to one map), most often in '" + best->name +
                   "' (" + count + ")";
    }
    return g;
}

NameGuess from_shape(const ModelShape& s) {
    if (!s.known || s.meshes == 0) return {};
    float ext = 0;
    for (float v : s.size)
        if (v == v && v > ext && v < 1e7f) ext = v;  // NaN and absurd extents ignored
    char dims[96] = "";
    if (ext > 0) std::snprintf(dims, sizeof dims, "; about %.0f x %.0f x %.0f units", s.size[0], s.size[1], s.size[2]);
    NameGuess g;
    g.source = GuessSource::Shape;
    if (s.external_rig) {
        g.text = "worn piece";
        if (!s.rig_trait.empty()) g.text += " (" + s.rig_trait + " rig)";
        g.reason = "binds to the shared rig fileId " + std::to_string(s.external_rig);
        if (!s.rig_trait.empty()) g.reason += ", whose bones show a " + s.rig_trait;
        g.reason += dims;
        return g;
    }
    // Weapon attach points name what the model is, whatever its bone count (a weapon
    // with animated parts has more than 20).
    if (s.inline_bones && !s.weapon_trait.empty()) {
        g.text = s.weapon_trait;
        g.reason = "the attach points of its own skeleton (" + std::to_string(s.inline_bones) +
                   (s.inline_bones == 1 ? " bone" : " bones") + ") show a " + s.weapon_trait;
        g.reason += dims;
        return g;
    }
    // In the 602-model sample, 440 had meshes and a skeleton of their own: half had
    // 1 bone, 90% fewer than 18. The 41 with 20 or more mix creatures (207, 146, 61
    // bones) with capes, cloth and effects, so the text says "rigged", not "creature".
    if (s.inline_bones >= 20) {
        g.text = "rigged model (" + std::to_string(s.inline_bones) + " bones)";
        g.reason = "its own skeleton of " + std::to_string(s.inline_bones) + " bones";
        g.reason += dims;
        return g;
    }
    const char* size = ext <= 0 ? "" : ext < 50 ? "small " : ext < 300 ? "" : ext < 1500 ? "large " : "very large ";
    g.text = std::string(size) + "prop";
    g.reason = s.inline_bones == 0 ? std::string("no skeleton")
                                   : std::to_string(s.inline_bones) + (s.inline_bones == 1 ? " bone" : " bones") +
                                         " of its own, too few for a character";
    g.reason += dims;
    return g;
}

// The trait a guess may stand beside: one read from the model's own skeleton, as
// from_shape() reads it (a worn piece's skeleton is its rig's).
const std::string& own_weapon_trait(const ModelShape& s) {
    static const std::string none;
    return s.known && s.inline_bones ? s.weapon_trait : none;
}

// The text already says what the trait would. The two-handed / one-handed spellings
// match anywhere in any letter case; the short key words match a whole word (a run of
// letters) or a listed compound only, so "rainbow", "elbow", "background" and
// "shieldless" do not hide the trait while "Verdant Bow", "longbow" and "Shield Rim" do.
// The shield compounds are those retail mesh labels hold with a generic word after
// "shield" (2026-12-17); one with an owner's name ("shieldebonva") keeps the trait.
bool names_trait(const std::string& text, const std::string& trait) {
    const std::string l = lower(text);
    std::vector<std::string> words;
    for (size_t i = 0; i < l.size();) {
        if (l[i] < 'a' || l[i] > 'z') { ++i; continue; }
        size_t j = i;
        while (j < l.size() && l[j] >= 'a' && l[j] <= 'z') ++j;
        words.push_back(l.substr(i, j - i));
        i = j;
    }
    const auto any_word = [&](std::initializer_list<std::string_view> forms) {
        for (const std::string& w : words)
            for (std::string_view f : forms)
                if (w == f) return true;
        return false;
    };
    if (trait == "shield") return any_word({"shield", "shields", "shieldmesh", "shieldweapon"});
    if (trait == "bow")
        return any_word({"bow", "bows", "longbow", "longbows", "shortbow", "shortbows"});
    if (trait == "back item")
        return any_word({"back", "backpack", "backpacks", "backpiece", "backpieces"});
    if (trait == "two-handed weapon")
        return l.find("two-handed") != std::string::npos || l.find("twohanded") != std::string::npos ||
               l.find("two handed") != std::string::npos;  // material labels split words
    if (trait == "one-handed weapon")
        return l.find("one-handed") != std::string::npos || l.find("onehanded") != std::string::npos ||
               l.find("one handed") != std::string::npos;
    return l.find(lower(trait)) != std::string::npos;
}

std::string trait_reason(const std::string& trait) {
    return "; the attach points of its own skeleton show a " + trait;
}

// A label, sibling or map guess with the weapon trait beside it: "greatsword blade
// (two-handed weapon)". The shape guess already is the trait; no guess stays none.
NameGuess with_weapon_trait(NameGuess g, const std::string& trait) {
    g.weapon_trait = trait;
    if (trait.empty() || g.empty() || g.source == GuessSource::Shape || g.source == GuessSource::None) return g;
    if (!names_trait(g.text, trait)) {
        g.text += " (" + trait + ")";
        g.trait_in_text = true;
    }
    g.reason += trait_reason(trait);
    g.trait_in_reason = true;
    return g;
}

// with_weapon_trait() undone; the trait itself is kept. A reason a caller cleared
// (a pending guess's) stays empty.
NameGuess without_weapon_trait(NameGuess g) {
    auto cut = [](std::string& s, const std::string& end) {
        if (s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0)
            s.resize(s.size() - end.size());
    };
    if (g.trait_in_text) cut(g.text, " (" + g.weapon_trait + ")");
    if (g.trait_in_reason) cut(g.reason, trait_reason(g.weapon_trait));
    g.trait_in_text = g.trait_in_reason = false;
    return g;
}

NameGuess guess_without_trait(const NameClues& clues) {
    if (NameGuess g = from_labels(clues.material_names, clues.mesh_names); !g.empty())
        return label_with_sibling(g, clues.siblings);
    if (NameGuess g = from_siblings(clues.siblings, kSiblingRule); !g.empty()) return g;
    if (NameGuess g = from_maps(clues.maps, clues.map_total, clues.map_total_capped); !g.empty()) return g;
    return from_shape(clues.shape);
}

} // namespace

std::vector<std::string_view> name_guess_vocabulary() {
    std::vector<std::string_view> words;
    for (const std::span<const std::string_view> group : {
             std::span<const std::string_view>(kGenericWords),
             std::span<const std::string_view>(kWeakLabels),
             std::span<const std::string_view>(kSurfaceLabels),
             std::span<const std::string_view>(kToolDefaults),
             std::span<const std::string_view>(kWeakMeshLabels),
         }) {
        words.insert(words.end(), group.begin(), group.end());
    }
    return words;
}

std::string material_label(std::string_view raw) {
    raw = c_string(raw);
    if (raw.empty() || !printable_ascii(raw)) return {};
    size_t at = 0;
    while (at <= raw.size()) {
        size_t end = raw.find_first_of(":|", at);
        if (end == std::string_view::npos) end = raw.size();
        std::string label = segment_label(raw.substr(at, end - at));
        if (!label.empty()) return label;
        at = end + 1;
    }
    return {};
}

std::string mesh_label(std::string_view raw) {
    return mesh_words(raw).label;
}

MeshLabel mesh_label_info(std::string_view raw) {
    MeshWords m = mesh_words(raw);
    return {std::move(m.label), m.tentative};
}

NameGuess guess_model_name(const NameClues& clues) {
    return with_weapon_trait(guess_without_trait(clues), own_weapon_trait(clues.shape));
}

NameGuess guess_with_index_clues(const NameGuess& file_guess, const std::vector<GuessSibling>& siblings,
                                 const std::vector<GuessMap>& maps, uint32_t map_total, bool map_total_capped) {
    // Ranked as guess_without_trait() ranks, then the trait beside it as guess_model_name().
    const NameGuess file = without_weapon_trait(file_guess);
    auto ranked = [&]() -> NameGuess {
        if (file.source == GuessSource::ArtistLabel) return label_with_sibling(file, siblings);
        if (file.source == GuessSource::Sibling || file.source == GuessSource::LabelAndSibling) return file;
        if (NameGuess g = from_siblings(siblings, kSiblingRule); !g.empty()) return g;
        if (NameGuess g = from_maps(maps, map_total, map_total_capped); !g.empty()) return g;
        return file;
    };
    return with_weapon_trait(ranked(), file_guess.weapon_trait);
}

bool sibling_passes(const GuessSibling& s, SiblingRule rule) {
    const Strength k = strength_of(s);
    if (k.shared == 0) return false;
    if (rule == SiblingRule::AnyRare) return true;
    return (k.shared >= 2 && k.rarest <= 3) || k.rarest == 2;
}

const GuessSibling* best_sibling(const std::vector<GuessSibling>& siblings, SiblingRule rule) {
    // The ranking key: more shared entries, then a rarer one, then fewer uses in all,
    // then the lower model baseId, the caller's name order and the name itself.
    auto key = [](const GuessSibling& s, const Strength& k) {
        return std::make_tuple(~static_cast<uint64_t>(k.shared), k.rarest, k.uses, s.model, s.name_order,
                               clean_utf8(s.name));
    };
    const GuessSibling* best = nullptr;
    Strength bk;
    for (const GuessSibling& s : siblings) {
        if (clean_utf8(s.name).empty() || !sibling_passes(s, rule)) continue;
        const Strength k = strength_of(s);
        if (!best || key(s, k) < key(*best, bk)) {
            best = &s;
            bk = k;
        }
    }
    return best;
}

bool sibling_kind_allowed(uint32_t content_type) {
    namespace cmap = castlemist::cmap;
    return content_type == cmap::CONTENT_TYPE_SKIN || content_type == cmap::CONTENT_TYPE_MOUNT_SKIN;
}

std::string rig_trait_from_bones(const std::vector<std::string>& bone_names) {
    bool female = false, male = false, tail = false;
    for (const std::string& b : bone_names) {
        std::string l = lower(b);
        if (l.rfind("bone:", 0) == 0) l = l.substr(5);
        female |= l == "breasts";
        male |= l.rfind("beard", 0) == 0;
        tail |= l.rfind("tail", 0) == 0;
    }
    if (female != male) return female ? "female body" : "male body";
    if (tail) return "tail";
    return {};
}

std::string weapon_trait_from_points(const std::vector<std::string>& point_names) {
    bool shield = false, bow = false, back = false, hip = false, holster = false, centre_back = false;
    for (const std::string& p : point_names) {
        const std::string low = lower(p);
        std::string_view l = low;
        // "actionpoint:", "actionpoint1:" (one retail greatsword, 3584469) or "bone:".
        if (l.rfind("actionpoint", 0) == 0) {
            size_t at = 11;
            while (at < l.size() && l[at] >= '0' && l[at] <= '9') ++at;
            if (at < l.size() && l[at] == ':') l.remove_prefix(at + 1);
        } else if (l.rfind("bone:", 0) == 0) {
            l.remove_prefix(5);
        }
        // One optional side letter: l, r or c (centre).
        const char side = l.empty() ? '\0' : l[0];
        const std::string_view rest = side == 'l' || side == 'r' || side == 'c' ? l.substr(1) : l;
        const bool lr = side == 'l' || side == 'r';
        bow |= l.rfind("bowstring", 0) == 0;  // BowStringTop, BowStringMid, BowStringBot
        shield |= l == "shieldgrip";
        // The weapon stows are L or R only, as on every retail weapon. CStowBack is not
        // a two-handed weapon's: back items carry it alone, shields beside ShieldGrip.
        // A stow without an L or R (StowBack, StowHip, CStowHip) gives nothing.
        back |= lr && rest == "stowback";
        centre_back |= side == 'c' && rest == "stowback";
        hip |= lr && rest == "stowhip";
        holster |= rest.rfind("holster", 0) == 0;
    }
    // A skeleton with holster points is the wearer's (race and creature skeletons carry
    // L/R/CHolsterBack and L/RHolsterHip, where weapons go), never a weapon.
    if (holster) return {};
    // Shields carry ShieldGrip and CStowBack only; bundles (environment weapons) carry
    // ShieldGrip beside every L/R stow point, and fit no one slot.
    if (shield) return back || hip ? std::string() : "shield";
    if (bow) return "bow";  // bows also carry RStowBack
    if (back) return "two-handed weapon";
    if (hip) return "one-handed weapon";
    // Back items carry CStowBack and no other weapon point (all 12 the manifest names).
    if (centre_back) return "back item";
    return {};
}

} // namespace castlemist::extract
