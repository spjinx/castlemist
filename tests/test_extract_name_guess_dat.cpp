/// @file
/// @brief Name guesses (name_guess.h) on real models of a Gw2.dat.
///
/// Prints the guess for a fixed set of models, so a person can judge the rules'
/// output -- including the cases where it is wrong or absent -- and checks only
/// what must hold whatever the art says (review R23 L10): a guess exists, or the
/// read says why not; the tier is a valid one and matches the text; no generic tool
/// token leaks into the text. Exact rule expectations live in the data-free tests
/// (test_extract_name_guess*.cpp), so a patch that renames a material cannot fail
/// this suite.
///
/// It also checks the bounded reader (read_guess_clues) against the full model
/// extractor on the fixtures and on a spread sample of the archive's models: the
/// same names, bounds and skeleton. And it times both paths on that sample (read,
/// decompress and parse, separately) for the branch report.
///
/// The index's clue reader (read_model_textures, read_map_models) is checked against
/// the extractor the same way (materials' textures, parseMapProps), and an index built
/// with clue tables (GW2_TEST_INDEX_DB) is checked for what must hold of its clues;
/// GW2_CLUE_ANALYSIS=1 also measures the sibling tier over every model: the two
/// candidate rules (SiblingRule), with and without a label (review R25 M3).
///
/// Weapons, shields, bows and back items are checked by the trait of their own attach
/// points (weapon_trait_from_points); GW2_WEAPON_ANALYSIS=1 measures that trait over
/// every model, and against the collision manifest's asset paths.
///
/// Skips without a Gw2.dat; each fixture is a fileId (gw2_fixture.h).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/exportgltf/world_lods.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/extract/shader_recipe.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/cmp_decompress_method0.hpp"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace ex = castlemist::extract;

constexpr const char* kDefaultDat = R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if (!::castlemist::test::gate_data_free()) {
            const char* env = std::getenv("GW2_TEST_DAT");
            const std::string path = (env && *env) ? env : kDefaultDat;
            if (FILE* f = std::fopen(path.c_str(), "rb")) {
                std::fclose(f);
                try {
                    load_dat_file(dat, path);
                    ok = !dat.mft_data_list.empty();
                } catch (const std::exception&) {
                    ok = false;
                }
            }
        }
    }
    if (!ok) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

const char* source_name(ex::GuessSource s) {
    switch (s) {
    case ex::GuessSource::Sibling: return "sibling";
    case ex::GuessSource::LabelAndSibling: return "label+sib";
    case ex::GuessSource::ArtistLabel: return "label";
    case ex::GuessSource::MapUsage: return "map";
    case ex::GuessSource::Shape: return "shape";
    default: return "none";
    }
}

// The clues the full extractor gives (what the worker used before review R23), for
// the parity check: the same fields read_guess_clues() reads.
ex::NameClues clues_from_extractor(const castlemist::model::Model& model) {
    ex::NameClues c;
    float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
    bool any = false;
    for (const castlemist::model::Mesh& m : model.meshes) {
        c.mesh_names.push_back(m.meshLabel);  // the reader reads labelName64, as Mesh::meshLabel
        c.material_names.push_back(m.materialName.substr(0, 256));  // the reader reads 256 bytes
        if (m.vertexCount == 0 && m.vertices.empty()) continue;
        for (int k = 0; k < 3; ++k) {
            lo[k] = any ? std::min(lo[k], m.minB[k]) : m.minB[k];
            hi[k] = any ? std::max(hi[k], m.maxB[k]) : m.maxB[k];
        }
        any = true;
    }
    c.shape.known = true;
    c.shape.meshes = static_cast<uint32_t>(model.meshes.size());
    c.shape.external_rig = model.skeleton.externalRef;
    c.shape.inline_bones = c.shape.external_rig ? 0 : static_cast<uint32_t>(model.skeleton.bones.size());
    if (c.shape.inline_bones) {
        // The names unshortened: the extractor reads up to 256 bytes of each, as the
        // reader's weapon pass does. A name of 256 bytes may have been cut there, and
        // the reader gives no trait for it (review W1b).
        std::vector<std::string> names;
        bool whole = true;
        for (const castlemist::model::Bone& b : model.skeleton.bones) {
            names.push_back(b.name);
            whole = whole && b.name.size() < 256;
        }
        if (whole) c.shape.weapon_trait = ex::weapon_trait_from_points(names);
    }
    if (any)
        for (int k = 0; k < 3; ++k) c.shape.size[k] = hi[k] - lo[k];
    return c;
}

// "" when equal, else what differs.
std::string clue_diff(const ex::NameClues& a, const ex::NameClues& b) {
    if (a.mesh_names != b.mesh_names) return "mesh names";
    if (a.material_names != b.material_names) return "material names";
    if (a.shape.meshes != b.shape.meshes) return "mesh count";
    if (a.shape.external_rig != b.shape.external_rig) return "external rig";
    if (a.shape.inline_bones != b.shape.inline_bones)
        return "bones " + std::to_string(a.shape.inline_bones) + " vs " + std::to_string(b.shape.inline_bones);
    if (a.shape.weapon_trait != b.shape.weapon_trait)
        return "weapon trait '" + a.shape.weapon_trait + "' vs '" + b.shape.weapon_trait + "'";
    for (int k = 0; k < 3; ++k)
        if (!(a.shape.size[k] == b.shape.size[k]) && !(a.shape.size[k] != a.shape.size[k] && b.shape.size[k] != b.shape.size[k]))
            return "size";
    return {};
}

// Words that only ever come from tools and slots: none may reach a guess's text.
bool leaks_generic_token(const std::string& text) {
    std::string w;
    auto bad = [](const std::string& x) {
        for (const char* g : {"amatshader", "amat", "polysurface", "polysurf", "lambert", "blinn", "phong", "pcube",
                              "pcylinder", "psphere", "pplane", "lod", "pasted", "initialshadinggroup", "diffuse",
                              "shader", "material"})
            if (x == g) return true;
        return false;
    };
    for (char c : text + " ") {
        if (std::isalpha(static_cast<unsigned char>(c))) {
            w += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            continue;
        }
        if (bad(w)) return true;
        w.clear();
    }
    return false;
}

bool valid_tier(ex::NameGuess g) {
    // A weapon trait beside a label, sibling or map guess comes last: " (bow)".
    if (g.trait_in_text) {
        const std::string end = " (" + g.weapon_trait + ")";
        if (g.source == ex::GuessSource::Shape || g.text.size() <= end.size() ||
            g.text.compare(g.text.size() - end.size(), end.size(), end) != 0)
            return false;
        g.text.resize(g.text.size() - end.size());
    }
    switch (g.source) {
    case ex::GuessSource::None: return g.text.empty();
    case ex::GuessSource::Sibling: return g.text.rfind("like: ", 0) == 0;
    case ex::GuessSource::MapUsage: return g.text.rfind("prop from ", 0) == 0 || g.text.rfind("prop in ", 0) == 0;
    case ex::GuessSource::Shape:
        return g.text.find("prop") != std::string::npos || g.text.rfind("worn piece", 0) == 0 ||
               g.text.rfind("rigged model (", 0) == 0 || g.text == "shield" || g.text == "bow" ||
               g.text == "two-handed weapon" || g.text == "one-handed weapon" || g.text == "back item";
    case ex::GuessSource::ArtistLabel: return !g.text.empty() && g.text.size() <= 48;
    case ex::GuessSource::LabelAndSibling: {
        // "<label> (like: <name>)": a label of at most 48 bytes, a name of at most 32.
        const size_t at = g.text.find(" (like: ");
        return at != std::string::npos && at > 0 && at <= 48 && g.text.back() == ')' &&
               g.text.size() - at - 9 <= 32;
    }
    }
    return false;
}

// The rig's trait, when the rig's fileId resolves in this archive; empty otherwise.
std::string rig_trait_of(Gw2Dat& dat, uint32_t rig_file_id, const nlohmann::json& tpl) {
    const uint32_t base = get_by_base_id(dat, rig_file_id);
    if (base == 0 || base > dat.mft_data_list.size()) {
        std::printf("    (rig %u is not in this archive)\n", rig_file_id);
        return {};
    }
    std::vector<uint8_t> b;
    std::string trait;
    if (ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[base - 1], b) == ex::GuessRead::Ok)
        ex::read_guess_rig_trait(b, tpl, trait);
    return trait;
}

using Clock = std::chrono::steady_clock;
double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

} // namespace

CM_TEST(name_guess_dat, sample_models) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const struct {
        uint32_t file_id;
        const char* note;  // what its labels and shape suggest (2026-12-05) -- printed, not checked
    } fixtures[] = {
        {233564, "tombstone with an epitaph"},
        {3711745, "balloon crate"},
        {606166, "outrigger boat (Kite City)"},
        {75804, "broken tree with rubble"},
        {909029, "carved doorway building"},
        {85124, "hut with water, thatch and a bucket"},
        {37985, "worn piece; labels say 'reptile'"},
        {3790332, "control: API skin 14066 'Bucket Hat'"},
        {3690380, "control: API skin 13213 'Traveling Knight's Hooded Helm'"},
        {227478, "a rock; the label says 'Sandy Rock'"},
        {1945045, "mount skin 73, not in the API; 146 bones"},
        {2138143, "only 'polysurface' meshes, 5 bones: shape only"},
        {2144888, "polysurface + AmatShader1: shape only"},
        {33254, "wings (charr rig)"},
        {2074608, "worn piece 'wanticeh'"},
        {1389911, "unlabelled single mesh, 1 bone"},
        {1234895, "a GEOM chunk but no meshes: no guess"},
    };
    std::printf("\n  %-8s %-11s %-6s %-34s %s\n", "fileId", "read", "clue", "guess", "reason");
    for (const auto& f : fixtures) {
        const uint32_t row = FIXTURE_ROW(dat, f.file_id, "MODL");
        std::vector<uint8_t> bytes;
        ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes);
        ex::NameClues clues;
        if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, clues);
        if (clues.shape.external_rig) clues.shape.rig_trait = rig_trait_of(dat, clues.shape.external_rig, *tpl);
        const ex::NameGuess g = ex::guess_model_name(clues);
        std::printf("  %-8u %-11s %-6s %-34s %s   [%s]\n", f.file_id, ex::guess_read_name(r), source_name(g.source),
                    g.empty() ? "(no guess)" : ("~ " + g.text).c_str(), g.reason.c_str(), f.note);
        // A guess, or a reason there is none: a read that did not succeed, or a model
        // with nothing to go on (no label and no meshes to measure).
        CHECK(!g.empty() || r != ex::GuessRead::Ok || !clues.shape.known || clues.shape.meshes == 0);
        CHECK(r == ex::GuessRead::Ok || r == ex::GuessRead::NoMeshes);  // fixtures are well-formed models
        CHECK(valid_tier(g));
        CHECK(!leaks_generic_token(g.text));
        // The extractor reads the same clues.
        if (r == ex::GuessRead::Ok) {
            const castlemist::model::Model m = castlemist::model::Extractor(bytes, *tpl).extract();
            const std::string d = clue_diff(clues, clues_from_extractor(m));
            if (!d.empty()) std::printf("    reader != extractor: %s\n", d.c_str());
            CHECK(d.empty());
        }
    }
}

// The rigs worn pieces bind to: what their bones show. A rig's bones are its
// identity, so these are checked exactly.
CM_TEST(name_guess_dat, rig_traits) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const struct {
        uint32_t file_id;
        const char* trait;
    } rigs[] = {
        {15212, "female body"}, {21551, "female body"}, {29383, "female body"},  // a "Breasts" bone
        {30305, "male body"},   {16150, "male body"},   {18454, "male body"},    // a "Beard01" bone
        {13869, "tail"},                                                         // Tail01..07, no either
        {27572, ""},                                                             // ears and toes only
    };
    for (const auto& r : rigs) {
        const uint32_t row = FIXTURE_ROW(dat, r.file_id, "MODL");
        std::vector<uint8_t> bytes;
        std::string got;
        ex::GuessRead st = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes);
        if (st == ex::GuessRead::Ok) st = ex::read_guess_rig_trait(bytes, *tpl, got);
        std::printf("  rig %-6u -> '%s' (%s)\n", r.file_id, got.c_str(), ex::guess_read_name(st));
        CHECK(st == ex::GuessRead::Ok);
        CHECK_EQ(got, std::string(r.trait));
    }
}

// Weapons, shields, bows and back items by their own attach points
// (weapon_trait_from_points), and models that carry other points: checked exactly, as
// a skeleton's points are its identity. The asset paths are the collision manifest's
// (2026-12-17); the reader must agree with the extractor's bones. The guess shows the
// trait as its text, beside a label, or named by the label already: the visible text
// is checked exactly (review W1 L4), so a guess that loses its " (trait)" fails.
CM_TEST(name_guess_dat, weapon_traits) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const struct {
        uint32_t file_id;
        const char* trait;
        const char* shown;  // the file's own guess, exactly
        const char* note;
    } models[] = {
        {64544, "shield", "shieldvigil (shield)", "a shield: CStowBack, ShieldGrip"},
        {3744953, "shield", "shield", "Item/Mtx/Weapon/Artisticbrilliance/Shield"},
        {2596247, "shield", "shieldweapon", "Item/Reward/Jadetech/Shield: a listed shield compound"},
        {1203592, "shield", "Shield Seat", "Item/Mtx/Weapon/Improvised/Shield: the whole word"},
        {296607, "shield", "shieldebonva (shield)", "a shield outside the manifest: an owner's name after 'shield'"},
        {61974, "bow", "bow", "a bow: BowStringTop/Mid/Bot beside RStowBack"},
        {3709267, "bow", "wildink (bow)", "a shortbow"},
        {3255429, "bow", "longbow", "a longbow"},
        {60213, "two-handed weapon", "greatsword (two-handed weapon)", "a greatsword: RStowBack"},
        {3584469, "two-handed weapon", "actionpoint (two-handed weapon)", "a greatsword whose points are actionpoint1:"},
        {3846192, "two-handed weapon", "basecorepsph (two-handed weapon)", "a staff: LStowBack"},
        {64549, "one-handed weapon", "swordvigil (one-handed weapon)", "a sword: LStowHip, RStowHip"},
        {64463, "one-handed weapon", "replace (one-handed weapon)", "a dagger"},
        {866527, "back item", "Hammer (back item)", "a back item: CStowBack alone"},
        {340862, "", "small prop", "a bundle (Dolyak horn): ShieldGrip beside every stow point"},
        {20824, "", "icenorn", "Creature Sonofsvanirb: holster points, 112 bones"},
        {19999, "", "oakheart", "Creature Oakheart: holster points"},
        {52150, "", "Big Ice Layer", "Prop Icewurm: holster points, 344 bones"},
    };
    int beside = 0, named = 0;
    for (const auto& m : models) {
        const uint32_t row = FIXTURE_ROW(dat, m.file_id, "MODL");
        std::vector<uint8_t> bytes;
        ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes);
        ex::NameClues c;
        if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, c);
        const ex::NameGuess g = ex::guess_model_name(c);
        std::printf("  %-8u %-3s bones %-4u -> '%s'  guess '%s'   [%s]\n", m.file_id, ex::guess_read_name(r),
                    c.shape.inline_bones, c.shape.weapon_trait.c_str(), g.text.c_str(), m.note);
        CHECK(r == ex::GuessRead::Ok);
        CHECK(c.shape.inline_bones > 0);
        CHECK_EQ(c.shape.weapon_trait, std::string(m.trait));
        CHECK_EQ(g.weapon_trait, std::string(m.trait));
        CHECK_EQ(g.text, std::string(m.shown));
        if (*m.trait) {
            CHECK(g.source == ex::GuessSource::Shape ? g.text == m.trait : g.trait_in_reason);
            // Beside the label exactly when the text ends with it.
            const std::string end = std::string(" (") + m.trait + ")";
            const bool ends =
                g.text.size() > end.size() && g.text.compare(g.text.size() - end.size(), end.size(), end) == 0;
            CHECK_EQ(g.trait_in_text, ends);
            if (g.source != ex::GuessSource::Shape) ++(ends ? beside : named);
        }
        CHECK(valid_tier(g));
        if (r == ex::GuessRead::Ok) {
            const castlemist::model::Model x = castlemist::model::Extractor(bytes, *tpl).extract();
            CHECK_EQ(clues_from_extractor(x).shape.weapon_trait, c.shape.weapon_trait);
        }
    }
    // Both kinds of label stay pinned: one the trait stands beside, one that names it.
    CHECK(beside >= 1);
    CHECK(named >= 1);
}

// The size caps on large models, timed: a read in flight bounds how long closing the
// window waits (decompression cannot be interrupted). Under the 8 MiB caps: read;
// over them: refused before the bytes are read or the output reserved. Sizes as of
// 2026-12-05; 2278397 (8,305,932 bytes) sits just under the decompressed cap.
CM_TEST(name_guess_dat, size_caps_on_the_largest_models) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const ex::GuessReadLimits lim;
    const struct {
        uint32_t file_id;
        const char* note;
    } models[] = {
        {3771517, "2.2 MB stored, 4.2 MB decompressed"},
        {2278397, "5.1 MB stored, 8.3 MB decompressed"},
        {3772131, "10.5 MB stored, 15.2 MB decompressed"},
        {1213614, "21.2 MB stored, 37.2 MB decompressed (the largest MODL)"},
    };
    for (const auto& m : models) {
        const uint32_t row = FIXTURE_ROW(dat, m.file_id, "MODL");
        std::vector<uint8_t> bytes;
        const auto t0 = Clock::now();
        ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes, lim);
        const double read_ms = ms_since(t0);
        ex::NameClues c;
        const auto t1 = Clock::now();
        if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, c);
        std::printf("  %-8u %-58s read+decompress %8.1f ms, parse %.2f ms: %s\n", m.file_id, m.note, read_ms,
                    ms_since(t1), ex::guess_read_name(r));
        // Over a cap: refused (a stored size before reading, a declared size before
        // reserving it), nothing kept; under both: read.
        if (bytes.size() > lim.max_decompressed_bytes || dat.mft_data_list[row].size > lim.max_raw_bytes) {
            CHECK(r == ex::GuessRead::TooLarge);
            CHECK(bytes.empty());
        }
        if (m.file_id == 1213614 || m.file_id == 3772131) CHECK(r == ex::GuessRead::TooLarge);
        if (m.file_id == 3771517 || m.file_id == 2278397) CHECK(r == ex::GuessRead::Ok || r == ex::GuessRead::NoMeshes);
    }
}

// A spread sample of the archive's models: the reader agrees with the extractor,
// and both paths are timed. Every 997th entry is read (GW2_NAME_GUESS_STRIDE=<n>
// reads every n-th instead, for a wider one-off run); the MODLs among them count.
CM_TEST(name_guess_dat, reader_matches_extractor_on_a_sample) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const ex::GuessReadLimits lim;
    std::map<std::string, int> statuses;
    std::vector<double> t_read, t_decomp, t_extract, t_reader;
    int models = 0, compared = 0, differ = 0, guessed = 0;
    size_t stride = 997;
    if (const char* env = std::getenv("GW2_NAME_GUESS_STRIDE"))
        if (std::strtoul(env, nullptr, 10) > 0) stride = std::strtoul(env, nullptr, 10);
    std::printf("\n  every %zu-th entry\n", stride);
    for (size_t row = 0; row < dat.mft_data_list.size(); row += stride) {
        const MftData& e = dat.mft_data_list[row];
        if (e.size == 0 || e.size > lim.max_raw_bytes) continue;
        auto t = Clock::now();
        std::vector<uint8_t> raw;
        try {
            raw = read_entry_bytes(dat.file_info.file_path, e);
        } catch (const std::exception&) {
            continue;
        }
        const double read_ms = ms_since(t);
        t = Clock::now();
        std::vector<uint8_t> bytes;
        if (ex::decompress_for_guess(raw, e.compression_flag != 0, bytes, lim) != ex::GuessRead::Ok) continue;
        const double decomp_ms = ms_since(t);
        if (bytes.size() < 12 || std::memcmp(bytes.data(), "PF", 2) != 0 || std::memcmp(bytes.data() + 8, "MODL", 4) != 0)
            continue;
        ++models;
        t = Clock::now();
        ex::NameClues mine;
        const ex::GuessRead r = ex::read_guess_clues(bytes, *tpl, mine);
        const double reader_ms = ms_since(t);
        ++statuses[ex::guess_read_name(r)];
        t = Clock::now();
        castlemist::model::Model m;
        bool extracted = true;
        try {
            m = castlemist::model::Extractor(bytes, *tpl).extract();
        } catch (const std::exception&) {
            extracted = false;
        }
        const double extract_ms = ms_since(t);
        t_read.push_back(read_ms);
        t_decomp.push_back(decomp_ms);
        t_extract.push_back(extract_ms);
        t_reader.push_back(reader_ms);
        // The reader yields clues exactly when the extractor yields meshes.
        const bool theirs = extracted && !m.meshes.empty();
        if (theirs != (r == ex::GuessRead::Ok)) {
            ++differ;
            std::printf("    row %zu: reader %s, extractor %zu meshes\n", row, ex::guess_read_name(r),
                        theirs ? m.meshes.size() : size_t(0));
            continue;
        }
        if (!theirs) continue;
        ++compared;
        guessed += !ex::guess_model_name(mine).empty();
        const std::string d = clue_diff(mine, clues_from_extractor(m));
        if (!d.empty()) {
            ++differ;
            std::printf("    row %zu: reader != extractor (%s)\n", row, d.c_str());
        }
    }
    auto stat = [](std::vector<double> v, const char* what) {
        if (v.empty()) return;
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (double x : v) sum += x;
        std::printf("  %-22s mean %7.3f ms  median %7.3f ms  p95 %7.3f ms  max %8.3f ms\n", what, sum / v.size(),
                    v[v.size() / 2], v[v.size() * 95 / 100], v.back());
    };
    std::printf("\n  %d models sampled, %d compared, %d differ, %d guessed\n", models, compared, differ, guessed);
    for (const auto& [k, n] : statuses) std::printf("    %-12s %d\n", k.c_str(), n);
    stat(t_read, "read (both paths)");
    stat(t_decomp, "decompress (both)");
    stat(t_extract, "full extractor (old)");
    stat(t_reader, "bounded reader (new)");
    CHECK(models > 50);
    CHECK_EQ(differ, 0);
}

// ---- the index's clues

namespace {

// Nonzero, distinct, ascending.
std::vector<uint32_t> distinct(std::vector<uint32_t> v) {
    v.erase(std::remove(v.begin(), v.end(), 0u), v.end());
    std::sort(v.begin(), v.end());
    v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}

// The textures the extractor's materials list (parseMaterials: permutation 0).
bool extractor_textures(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl, std::vector<uint32_t>& out) {
    try {
        const castlemist::model::Model m = castlemist::model::Extractor(bytes, tpl).extract();
        out.clear();
        for (const castlemist::model::Material& mat : m.materials)
            for (uint32_t f : mat.textureFileIds()) out.push_back(f);
        out = distinct(std::move(out));
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// The models parseMapProps places, with how often (a transform is a placement).
bool extractor_placements(const std::vector<uint8_t>& bytes, const nlohmann::json& tpl,
                          std::vector<std::pair<uint32_t, uint32_t>>& out) {
    try {
        std::map<uint32_t, uint32_t> n;
        for (const auto& p : castlemist::model::Extractor(bytes, tpl).parseMapProps())
            if (p.fileId) ++n[p.fileId];
        out.assign(n.begin(), n.end());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// The sibling tier's cutoff (name_guess.h; the list uses the same constant).
constexpr uint32_t kSiblingN = ex::kSiblingMaxModels;

// GW2_TEST_INDEX_DB, open and bound to this archive (else a data skip). True: it has
// clue tables.
bool open_clue_index(Gw2Dat& dat) {
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB (an index built with clue tables)");
    std::string err;
    const std::string s(idx);
    if (!castlemist::db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    std::string why;
    if (!castlemist::db::usable_for_archive(&why)) SKIP_NO_DATA("GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);
    return castlemist::db::status().clue_tables;
}

// The content map of this archive, built once from the index's content packs.
double ensure_content_map(Gw2Dat& dat) {
    static double built_s = -1;
    if (built_s >= 0) return built_s;
    const auto t = Clock::now();
    std::vector<MftData> entries;
    std::vector<uint32_t> file_ids;
    for (uint32_t b : castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000)) {
        if (b == 0 || b > dat.mft_data_list.size()) continue;
        entries.push_back(dat.mft_data_list[b - 1]);
        const std::vector<uint32_t> f = get_by_file_id(dat, b);
        file_ids.push_back(f.empty() ? 0 : *std::min_element(f.begin(), f.end()));
    }
    castlemist::cmap::clear();
    castlemist::cmap::build(dat.file_info.file_path, entries, file_ids, nullptr);
    built_s = ms_since(t) / 1000.0;
    return built_s;
}

// Objects of an allowed sibling kind listing any fileId of entry @p base, ascending.
std::vector<std::pair<uint32_t, uint32_t>> appearance_objects(Gw2Dat& dat, uint32_t base) {
    std::set<std::pair<uint32_t, uint32_t>> out;
    for (uint32_t f : get_by_file_id(dat, base))
        for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(f))
            if (ex::sibling_kind_allowed(r.type)) out.emplace(r.type, r.id);
    return {out.begin(), out.end()};
}

std::string object_label(uint32_t type, uint32_t id) {
    const castlemist::cmap::ContentKind* k = castlemist::cmap::content_kind(type);
    return std::string(k ? k->name : "object") + " " + std::to_string(id);
}

uint32_t min_file_id(Gw2Dat& dat, uint32_t base) {
    const std::vector<uint32_t> f = get_by_file_id(dat, base);
    return f.empty() ? 0 : *std::min_element(f.begin(), f.end());
}

// The worker's sibling candidates (resolve_index_clues): one per other model that an
// allowed object names, with the user counts of the texture entries it shares, named
// by its lowest object -- here as a stand-in, "<kind> <id>", which is also how the
// leave-one-out tells whether the pick is one of the model's own objects.
std::vector<ex::GuessSibling> sibling_candidates(Gw2Dat& dat, const std::vector<castlemist::db::TextureShare>& shares) {
    std::map<uint32_t, ex::GuessSibling> by_model;
    for (const auto& s : shares)
        for (uint32_t o : s.others) {
            ex::GuessSibling& g = by_model[o];
            g.model = o;
            // The rarest shared texture names the reason (shares come rarest first).
            if (g.users.empty() || s.models < *std::min_element(g.users.begin(), g.users.end()))
                g.texture_file_id = s.texture_file_id;
            g.users.push_back(s.models);
        }
    std::vector<ex::GuessSibling> out;
    for (auto& [o, g] : by_model) {
        const auto objs = appearance_objects(dat, o);
        if (objs.empty()) continue;
        g.name = object_label(objs[0].first, objs[0].second);
        g.kind = castlemist::cmap::content_kind(objs[0].first)->name;
        out.push_back(std::move(g));
    }
    return out;
}

// The worker's map resolution with stand-in names: "map <id>" from its Map object,
// else its fileId.
std::vector<ex::GuessMap> map_inputs(Gw2Dat& dat, const std::vector<castlemist::db::MapPlacement>& maps) {
    std::vector<ex::GuessMap> out;
    for (const auto& m : maps) {
        ex::GuessMap g;
        g.placements = m.placements;
        g.entry = m.map_base_id;
        for (uint32_t f : get_by_file_id(dat, m.map_base_id))
            for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(f))
                if (r.type == 45 && (!g.named || r.id < g.map_id)) {
                    g.name = "map " + std::to_string(r.id);
                    g.named = true;
                    g.map_id = r.id;
                }
        if (!g.named) g.name = "map file " + std::to_string(min_file_id(dat, m.map_base_id));
        out.push_back(std::move(g));
    }
    return out;
}

// The list's lookup, with the worker's limits by default.
castlemist::db::ModelClues list_clues(uint32_t b,
                                    size_t max_textures = castlemist::db::ModelClueLimits{}.max_textures) {
    castlemist::db::ModelClueLimits lim;
    lim.max_models = kSiblingN;
    lim.max_textures = max_textures;
    // A diagnostic full-window lookup must scan all the builder can store.
    if (max_textures == castlemist::db::kMaxClueTextures)
        lim.max_texture_rows = castlemist::db::kMaxClueTextures;
    lim.max_maps = 64;
    return castlemist::db::model_clues(b, lim);
}

} // namespace

// The clue reader against the extractor: the same textures for every sampled model
// (and the fixtures), the same placements for a spread of maps.
CM_TEST(index_clues_dat, clue_reader_matches_extractor) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const ex::GuessReadLimits lim = ex::index_clue_limits();
    int models = 0, with_textures = 0, maps = 0, differ = 0;
    std::map<std::string, int> statuses;
    std::vector<double> t_reader, t_extractor;
    auto check_model = [&](size_t row, const std::vector<uint8_t>& bytes) {
        ++models;
        std::vector<uint32_t> mine, theirs;
        auto t = Clock::now();
        const ex::GuessRead r = ex::read_model_textures(bytes, *tpl, mine, lim);
        t_reader.push_back(ms_since(t));
        t = Clock::now();
        const bool ok = extractor_textures(bytes, *tpl, theirs);
        t_extractor.push_back(ms_since(t));
        ++statuses[ex::guess_read_name(r)];
        with_textures += !mine.empty();
        // Where the extractor has textures the reader has the same; where the reader
        // fails the extractor has none to give either.
        if ((r == ex::GuessRead::Ok && ok && mine != theirs) || (r != ex::GuessRead::Ok && ok && !theirs.empty())) {
            ++differ;
            std::printf("    model row %zu: reader %s %zu textures, extractor %zu\n", row, ex::guess_read_name(r),
                        mine.size(), theirs.size());
        }
    };
    auto check_map = [&](size_t row, const std::vector<uint8_t>& bytes) {
        ++maps;
        std::vector<std::pair<uint32_t, uint32_t>> mine, theirs;
        auto t = Clock::now();
        const ex::GuessRead r = ex::read_map_models(bytes, *tpl, mine, lim);
        const double reader_ms = ms_since(t);
        t = Clock::now();
        const bool ok = extractor_placements(bytes, *tpl, theirs);
        uint64_t placed = 0;
        for (const auto& [f, n] : mine) placed += n;
        std::printf("    map row %-7zu %s: %zu models, %llu placements; reader %.1f ms, parseMapProps %.1f ms\n", row,
                    ex::guess_read_name(r), mine.size(), static_cast<unsigned long long>(placed), reader_ms,
                    ms_since(t));
        if (!(r == ex::GuessRead::Ok && ok && mine == theirs)) {
            ++differ;
            std::printf("      differs: extractor %s, %zu models\n", ok ? "ok" : "threw", theirs.size());
        }
    };
    auto read = [&](size_t row, std::vector<uint8_t>& bytes) {
        return ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes, lim) ==
               ex::GuessRead::Ok;
    };
    for (uint32_t f : {233564u, 3711745u, 606166u, 3790332u, 3690380u, 1945045u, 33254u}) {
        const size_t row = FIXTURE_ROW(dat, f, "MODL");
        std::vector<uint8_t> b;
        if (read(row, b)) check_model(row, b);
    }
    // The largest map (by placements, 2026-12), two middling ones, the smallest.
    for (uint32_t f : {2645519u, 275474u, 2368400u, 197562u}) {
        const size_t row = FIXTURE_ROW(dat, f, "mapc");
        std::vector<uint8_t> b;
        if (read(row, b)) check_map(row, b);
    }
    for (size_t row = 0; row < dat.mft_data_list.size(); row += 997) {
        const MftData& e = dat.mft_data_list[row];
        if (e.size == 0 || e.size > (64u << 20)) continue;
        std::vector<uint8_t> b;
        if (!read(row, b) || b.size() < 12 || std::memcmp(b.data(), "PF", 2) != 0) continue;
        if (std::memcmp(b.data() + 8, "MODL", 4) == 0) check_model(row, b);
        else if (std::memcmp(b.data() + 8, "mapc", 4) == 0) check_map(row, b);
    }
    std::printf("\n  %d models (%d with textures), %d maps, %d differ\n", models, with_textures, maps, differ);
    for (const auto& [k, n] : statuses) std::printf("    %-12s %d\n", k.c_str(), n);
    auto stat = [](std::vector<double> v, const char* what) {
        if (v.empty()) return;
        std::sort(v.begin(), v.end());
        double sum = 0;
        for (double x : v) sum += x;
        std::printf("  %-22s mean %7.3f ms  median %7.3f ms  max %8.3f ms\n", what, sum / v.size(), v[v.size() / 2],
                    v.back());
    };
    stat(t_reader, "textures: reader");
    stat(t_extractor, "textures: extractor");
    CHECK(models > 50);
    CHECK(maps >= 4);
    CHECK_EQ(differ, 0);
}

// What must hold of an index's clues, whatever the art: shares are rare and point at
// other models, maps are maps, and a guess made with them is a valid tier with no tool
// token in it. Prints how often each tier fires on the sample and how many maps have a
// Map object to name them.
CM_TEST(index_clues_dat, index_clues_hold_on_real_data) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    if (!open_clue_index(dat)) {
        // An index built before the clue tables: it still answers, and answers no clue
        // (the list then guesses as it did before them).
        std::printf("\n  GW2_TEST_INDEX_DB has no clue tables: checking it answers none\n");
        const std::vector<uint32_t> models = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
        CHECK(models.size() > 1000);
        for (size_t i = 0; i < models.size(); i += 997) {
            CHECK(castlemist::db::lookup(models[i]).found);
            CHECK(castlemist::db::rare_texture_shares(models[i], kSiblingN, 32).empty());
            size_t total = 1;
            CHECK(castlemist::db::maps_placing(models[i], 16, &total).empty());
            CHECK_EQ(total, size_t{0});
        }
        castlemist::db::bind_archive("");
        castlemist::db::close();
        return;
    }
    const double cmap_s = ensure_content_map(dat);
    const std::vector<uint32_t> all_models = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    const std::vector<uint32_t> all_maps = castlemist::db::query_base_ids("", "mapc", 0, false, false, 100000);
    std::printf("\n  %zu models, %zu maps; content map %.1f s, %zu objects\n", all_models.size(), all_maps.size(), cmap_s,
                castlemist::cmap::size());
    CHECK(all_models.size() > 1000);
    CHECK(all_maps.size() > 10);

    size_t named_maps = 0;
    for (uint32_t m : all_maps) {
        bool named = false;
        for (uint32_t f : get_by_file_id(dat, m))
            for (const castlemist::cmap::ContentRef& r : castlemist::cmap::users_of(f)) named |= r.type == 45;
        named_maps += named;
    }
    std::printf("  maps a Map object lists: %zu of %zu\n", named_maps, all_maps.size());

    std::map<std::string, int> tiers_before, tiers_after;
    int sampled = 0, with_shares = 0, with_maps = 0, changed = 0, related = 0, past_window = 0, map_checked = 0;
    for (size_t i = 0; i < all_models.size(); i += 97) {
        const uint32_t b = all_models[i];
        ++sampled;
        const castlemist::db::ModelClues mc = list_clues(b);
        CHECK(mc.answer == castlemist::db::ClueAnswer::Answered);
        const auto& shares = mc.shares;
        const auto& maps = mc.maps;
        const size_t total = mc.map_total;
        with_shares += !shares.empty();
        with_maps += total != 0;
        for (const auto& s : shares) {
            CHECK(s.models >= 2 && s.models <= kSiblingN);
            // Under the cutoff every other user is listed: exactly models - 1 of them.
            CHECK_EQ(s.others.size() + 1, size_t{s.models});
            CHECK(std::is_sorted(s.others.begin(), s.others.end()));
            CHECK(s.texture_base_id != 0);
            for (uint32_t o : s.others) {
                CHECK(o != b);
                CHECK_EQ(castlemist::db::lookup(o).container, std::string("MODL"));
            }
            // Try the list's window first. When the other model has 32 higher-ranked textures,
            // the underlying relation must still hold with the builder's full bound.
            if (related < 200 && !s.others.empty()) {
                ++related;
                const uint32_t o = s.others.front();
                castlemist::db::ModelClues back = list_clues(o);
                CHECK(back.answer == castlemist::db::ClueAnswer::Answered);
                auto is_texture = [&](const auto& t) { return t.texture_base_id == s.texture_base_id; };
                auto t = std::find_if(back.shares.begin(), back.shares.end(), is_texture);
                if (t == back.shares.end()) {
                    ++past_window;
                    back = list_clues(o, castlemist::db::kMaxClueTextures);
                    CHECK(back.answer == castlemist::db::ClueAnswer::Answered);
                    t = std::find_if(back.shares.begin(), back.shares.end(), is_texture);
                }
                if (t == back.shares.end())
                    castlemist::test::fail(__FILE__, __LINE__, "model " + std::to_string(o) +
                                              " did not share texture entry " + std::to_string(s.texture_base_id));
                CHECK_EQ(t->models, s.models);
                CHECK(std::binary_search(t->others.begin(), t->others.end(), b));
            }
        }
        CHECK(total >= maps.size());
        for (const auto& m : maps) {
            CHECK(m.placements >= 1);
            CHECK_EQ(castlemist::db::lookup(m.map_base_id).container, std::string("mapc"));
        }
        // And a map's count is what the reader finds in the map's own bytes for the
        // model's fileIds.
        if (!maps.empty() && map_checked < 20) {
            const auto& m = maps.front();
            std::vector<uint8_t> mb;
            std::vector<std::pair<uint32_t, uint32_t>> placed;
            if (ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[m.map_base_id - 1], mb,
                                         ex::index_clue_limits()) == ex::GuessRead::Ok &&
                ex::read_map_models(mb, *tpl, placed, ex::index_clue_limits()) == ex::GuessRead::Ok) {
                ++map_checked;
                const std::vector<uint32_t> fids = get_by_file_id(dat, b);
                uint64_t n = 0;
                for (const auto& [f, k] : placed)
                    if (std::find(fids.begin(), fids.end(), f) != fids.end()) n += k;
                CHECK_EQ(n, uint64_t{m.placements});
            }
        }
        // The same answer twice.
        const castlemist::db::ModelClues again = list_clues(b);
        CHECK(again.shares.size() == shares.size() && again.maps.size() == maps.size() && again.map_total == total);
        // The guess the list would show, with stand-in names.
        std::vector<uint8_t> bytes;
        ex::NameClues c;
        ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[b - 1], bytes);
        if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, c);
        const ex::NameGuess before = r == ex::GuessRead::Ok ? ex::guess_model_name(c) : ex::NameGuess{};
        const ex::NameGuess after = ex::guess_with_index_clues(before, sibling_candidates(dat, shares),
                                                               map_inputs(dat, maps), static_cast<uint32_t>(total),
                                                               mc.map_total_capped);
        ++tiers_before[source_name(before.source)];
        ++tiers_after[source_name(after.source)];
        changed += after.text != before.text;
        CHECK(valid_tier(after));
        CHECK(!leaks_generic_token(after.text));
        if (!before.empty()) CHECK(!after.empty());  // the clues never take a guess away
        if (before.source == ex::GuessSource::ArtistLabel)
            CHECK(after.source == ex::GuessSource::ArtistLabel || after.source == ex::GuessSource::LabelAndSibling);
    }
    std::printf("  sample: %d models (every 97th); %d share a rare texture (N=%u), %d are placed in a map; %d guesses "
                "change; %d shares checked both ways (%d past the texture window), %d map "
                "counts against the map's bytes\n",
                sampled, with_shares, kSiblingN, with_maps, changed, related, past_window, map_checked);
    for (const char* t : {"sibling", "label+sib", "label", "map", "shape", "none"})
        std::printf("    %-9s before %5d  after %5d\n", t, tiers_before[t], tiers_after[t]);
    // Review R25 L3: a stamped index must actually carry clues for this archive.
    CHECK(with_shares > 0);
    CHECK(with_maps > 0);
    CHECK(related > 0);
    // Allow archive drift, but catch a return to the fileId window (11 of 200).
    CHECK(past_window <= 5);
    CHECK(map_checked > 0);
    CHECK(tiers_after["sibling"] + tiers_after["label+sib"] > 0);
    CHECK(tiers_after["map"] > 0);
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

// Both models use 83706, which the second model lists as the highest of its 33
// texture fileIds. A fileId-ordered window made this clue one-way.
CM_TEST(index_clues_dat, rare_texture_past_the_old_window_links_both_ways) {
    Gw2Dat& dat = shared_dat();
    if (!open_clue_index(dat)) SKIP_NO_DATA("GW2_TEST_INDEX_DB has no clue tables (built before them: rebuild it)");
    const uint32_t a = FIXTURE_ROW(dat, 85718u, "MODL") + 1;
    const uint32_t b = FIXTURE_ROW(dat, 83708u, "MODL") + 1;
    for (const auto& [model, other] : {std::pair{a, b}, std::pair{b, a}}) {
        const auto clues = list_clues(model);
        CHECK(clues.answer == castlemist::db::ClueAnswer::Answered);
        const auto share = std::find_if(clues.shares.begin(), clues.shares.end(), [](const auto& s) {
            return s.texture_file_id == 83706u;
        });
        if (share == clues.shares.end())
            castlemist::test::fail(__FILE__, __LINE__, "model " + std::to_string(model) + " did not list texture 83706");
        CHECK(std::binary_search(share->others.begin(), share->others.end(), other));
    }
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

// GW2_CLUE_ANALYSIS=1: the sibling tier over every model, for both candidate rules
// (review R25 M3). A model some skin or mount skin already names is "named": its
// sibling guess (from the other models only) is right when it names one of its own
// objects -- a held-out check that needs no API names. Models no object names are what
// the tier is for: how many it reaches. Both are split by whether the model has an
// artist label (with one, AnyRare puts a sibling beside it; without one, kSiblingRule
// decides). GW2_CLUE_SAMPLE_OUT=<path> also writes the changed guesses of a spread of
// models (stand-in names; the report fills in API names).
CM_TEST(index_clues_dat, sibling_tier_analysis) {
    const char* on = std::getenv("GW2_CLUE_ANALYSIS");
    if (!on || std::strcmp(on, "1") != 0) SKIP_OPT_IN("set GW2_CLUE_ANALYSIS=1 to run");
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    if (!open_clue_index(dat)) SKIP_NO_DATA("GW2_TEST_INDEX_DB has no clue tables (built before them: rebuild it)");
    ensure_content_map(dat);
    const std::vector<uint32_t> all_models = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    // GW2_CLUE_ANALYSIS_STRIDE=<k> looks at every k-th model only.
    size_t stride = 1;
    if (const char* e = std::getenv("GW2_CLUE_ANALYSIS_STRIDE"); e && std::strtoul(e, nullptr, 10) > 0)
        stride = std::strtoul(e, nullptr, 10);
    const ex::SiblingRule rules[2] = {ex::SiblingRule::AnyRare, ex::SiblingRule::Strict};
    struct Row {
        int named = 0, named_hit = 0, named_right = 0, unnamed = 0, unnamed_hit = 0;
    };
    Row rows[2][2] = {};  // [rule][has label]
    std::map<uint32_t, int> own_kinds;
    std::map<std::string, int> shown;  // the tier the list shows, with kSiblingRule
    std::FILE* out = nullptr;
    if (const char* p = std::getenv("GW2_CLUE_SAMPLE_OUT"); p && *p) out = std::fopen(p, "wb");
    int written = 0;
    const auto t0 = Clock::now();
    size_t looked = 0;
    for (size_t i = 0; i < all_models.size(); i += stride) {
        ++looked;
        const uint32_t b = all_models[i];
        const auto own = appearance_objects(dat, b);
        for (const auto& [t, id] : own) ++own_kinds[t];
        const castlemist::db::ModelClues mc = list_clues(b);
        const std::vector<ex::GuessSibling> cands = sibling_candidates(dat, mc.shares);
        // The file's own guess, for every model: the label split needs it for the
        // coverage too, not only where a sibling is found.
        const bool sample = out && looked % 53 == 0 && written < 400;
        ex::NameGuess before;
        {
            std::vector<uint8_t> bytes;
            ex::NameClues c;
            ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[b - 1], bytes);
            if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, c);
            if (r == ex::GuessRead::Ok) before = ex::guess_model_name(c);
        }
        const int labelled = before.source == ex::GuessSource::ArtistLabel ? 1 : 0;
        for (int k = 0; k < 2; ++k) {
            const ex::GuessSibling* best = ex::best_sibling(cands, rules[k]);
            Row& r = rows[k][labelled];
            if (!own.empty()) {
                ++r.named;
                if (best) {
                    ++r.named_hit;
                    for (const auto& [t, id] : own) r.named_right += best->name == object_label(t, id);
                }
            } else {
                ++r.unnamed;
                r.unnamed_hit += best != nullptr;
            }
        }
        const ex::NameGuess after =
            ex::guess_with_index_clues(before, cands, map_inputs(dat, mc.maps), static_cast<uint32_t>(mc.map_total),
                                       mc.map_total_capped);
        ++shown[source_name(after.source)];
        if (sample && after.text != before.text) {
            std::string own_s;
            for (const auto& [t, id] : own) own_s += (own_s.empty() ? "" : ";") + object_label(t, id);
            std::fprintf(out, "%u\t%u\t%s\t%s\t%s\t%s\t%s\t%s\n", b, min_file_id(dat, b), source_name(before.source),
                         before.text.c_str(), source_name(after.source), after.text.c_str(), after.reason.c_str(),
                         own_s.c_str());
            ++written;
        }
    }
    if (out) std::fclose(out);
    std::printf("\n  %zu of %zu models in %.0f s; N = %u; objects naming them, by kind:", looked, all_models.size(),
                ms_since(t0) / 1000.0, kSiblingN);
    for (const auto& [t, n] : own_kinds) std::printf(" %s %d", object_label(t, 0).c_str(), n);
    std::printf("\n  %-8s %-9s %-34s %-26s\n", "rule", "label", "named: guessed / right", "unnamed: guessed");
    for (int k = 0; k < 2; ++k) {
        Row all;
        for (int l = 0; l < 3; ++l) {
            const Row& r = l < 2 ? rows[k][l] : all;
            if (l < 2) {
                all.named += r.named;
                all.named_hit += r.named_hit;
                all.named_right += r.named_right;
                all.unnamed += r.unnamed;
                all.unnamed_hit += r.unnamed_hit;
            }
            std::printf("  %-8s %-9s %6d / %-6d of %-7d %5.1f%%   %6d of %-7d %5.1f%%   precision %5.1f%%\n",
                        k == 0 ? "any-rare" : "strict", l == 0 ? "without" : l == 1 ? "with" : "all", r.named_hit,
                        r.named_right, r.named, 100.0 * r.named_hit / std::max(1, r.named), r.unnamed_hit, r.unnamed,
                        100.0 * r.unnamed_hit / std::max(1, r.unnamed),
                        100.0 * r.named_right / std::max(1, r.named_hit));
        }
    }
    std::printf("  shown (rule %s):", ex::kSiblingRule == ex::SiblingRule::Strict ? "strict" : "any-rare");
    for (const auto& [t, n] : shown) std::printf(" %s %d", t.c_str(), n);
    std::printf("\n");
    if (out) std::printf("  %d changed guesses written\n", written);
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

// ---- token64 mesh names decoded whole (GV3 item 3)

namespace {

// detokenizeName64's result from labelName64's: up to the first space, without the suffix
// (test_native_token64.cpp pins that this holds for every token).
std::string cut_form(const std::string& label) {
    std::string s = label.substr(0, label.find(' '));
    while (!s.empty() && s.back() >= '0' && s.back() <= '9') s.pop_back();
    return s;
}

// Whether every word of `shorter` (any letter case) is a word of `longer`: the guess from the
// whole mesh names keeps the guess from the cut-off ones, or names more of the same thing.
bool words_kept(const std::string& shorter, const std::string& longer) {
    auto words = [](const std::string& t) {
        std::set<std::string> w;
        std::string cur;
        for (char c : t + " ") {
            if (c == ' ') {
                if (!cur.empty()) w.insert(cur);
                cur.clear();
            } else {
                cur += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
        }
        return w;
    };
    const std::set<std::string> a = words(shorter), b = words(longer);
    return std::includes(b.begin(), b.end(), a.begin(), a.end());
}

} // namespace

// The mesh name census examples, found again in their models: the
// extractor keeps the cut-off meshName and the whole meshLabel, and the guess reader reads
// the whole name. The census read every permutation; the extractor reads permutation zero,
// and every example is in it.
CM_TEST(name_guess_dat, census_mesh_names_decode_whole) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const struct {
        uint32_t file_id;
        uint64_t token;
        const char* cut;
        const char* whole;
    } examples[] = {
        {14182, 0x0905032148E0C840ull, "", " brandedchar"},  {14224, 0x02B8000658F85DECull, "lowpoly", "lowpoly   ne"},
        {14434, 0x09567963E0044CADull, "mesh", "mesh polysur"}, {15985, 0x0300AC498015502Bull, "katja", "katja file f"},
        {16056, 0x001589302459BD83ull, "closer", "closer file"}, {22821, 0x080000C91E205023ull, "cat", "cat body   p"},
        {44165, 0x1011854A26001D32ull, "rig", "rig  shield01"}, {44420, 0x03B92793CC044CADull, "mesh", "mesh forging"},
        {49727, 0x044CAD00008A14B4ull, "teeth", "teeth   mesh"}, {56463, 0x0049EF2008C2A513ull, "shield", "shield door"},
        {104635, 0x0002490A01248500ull, "", " hair hair"},     {1725318, 0x100008995A092428ull, "hair", "hair mesh01"},
    };
    std::printf("\n  %-8s %-16s %-10s %-16s %s\n", "fileId", "token", "meshName", "meshLabel", "mesh_label");
    for (const auto& e : examples) {
        CHECK_EQ(castlemist::model::labelName64(e.token), std::string(e.whole));
        CHECK_EQ(castlemist::model::detokenizeName64(e.token), std::string(e.cut));
        const uint32_t row = FIXTURE_ROW(dat, e.file_id, "MODL");
        std::vector<uint8_t> bytes;
        CHECK(ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes) == ex::GuessRead::Ok);
        const castlemist::model::Model m = castlemist::model::Extractor(bytes, *tpl).extract();
        int found = 0;
        for (const castlemist::model::Mesh& mesh : m.meshes)
            if (mesh.meshLabel == e.whole) {
                ++found;
                CHECK_EQ(mesh.meshName, std::string(e.cut));
            }
        ex::NameClues clues;
        CHECK(ex::read_guess_clues(bytes, *tpl, clues) == ex::GuessRead::Ok);
        const bool read = std::find(clues.mesh_names.begin(), clues.mesh_names.end(), e.whole) != clues.mesh_names.end();
        std::printf("  %-8u %016llX %-10s %-16s '%s'  (%d of %zu meshes)\n", e.file_id,
                    static_cast<unsigned long long>(e.token), ("'" + std::string(e.cut) + "'").c_str(),
                    ("'" + std::string(e.whole) + "'").c_str(), ex::mesh_label(e.whole).c_str(), found, m.meshes.size());
        CHECK(found > 0);
        CHECK(read);
    }
}

// The census's texture token examples, found in their models' materials: labelName64 names
// them whole, and detokenizeName64 still gives the role the texture lookups compare.
CM_TEST(name_guess_dat, census_texture_tokens_keep_their_role) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    const struct {
        uint32_t file_id;
        uint64_t token;
        const char* role;
        const char* whole;
    } examples[] = {
        {13377, 0x000305A01816C9EEull, "normal", "normal tex"},     {13377, 0x0060B40167531924ull, "diffuse", "diffuse tex"},
        {14163, 0x000000C16805CC2Dull, "mask", "mask tex"},         {14163, 0x0060B400A55A48B0ull, "perturb", "perturb tex"},
        {16096, 0x0000182D018011EDull, "mod", "mod x tex"},         {18032, 0x0000182D00C08CA4ull, "decal", "decal tex"},
        {515752, 0x000305A01890D0A4ull, "detail", "detail tex"},    {1601542, 0x02D0100B5816C9EEull, "normalmap", "normalmap te"},
        {2313840, 0x005025401816C9EEull, "normal", "normal heat"},  {2503034, 0x0041810167531924ull, "diffuse", "diffuse alp"},
    };
    for (const auto& e : examples) {
        const uint32_t row = FIXTURE_ROW(dat, e.file_id, "MODL");
        std::vector<uint8_t> bytes;
        CHECK(ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes) == ex::GuessRead::Ok);
        const castlemist::model::Model m = castlemist::model::Extractor(bytes, *tpl).extract();
        int found = 0;
        for (const castlemist::model::Material& mat : m.materials)
            for (const castlemist::model::MatTexture& t : mat.textures) found += t.token == e.token;
        std::printf("  %-8u %016llX role '%s', label '%s': %d slots\n", e.file_id, static_cast<unsigned long long>(e.token),
                    castlemist::model::detokenizeName64(e.token).c_str(), castlemist::model::labelName64(e.token).c_str(),
                    found);
        CHECK(found > 0);
        CHECK_EQ(castlemist::model::detokenizeName64(e.token), std::string(e.role));
        CHECK_EQ(castlemist::model::labelName64(e.token), std::string(e.whole));
    }
}

// The roles the viewer's material path gives those tokens (review R47 L5): the texture slots
// (model_preview.cpp: extraTextures), the game shader's samplers and the shader recipe
// (game_shader.cpp) all take the cut-off role, "mask" and "diffuse", never "mask tex" --
// a switch of any of them to labelName64 would lose the role matches GV2 measured.
CM_TEST(name_guess_dat, loaded_materials_keep_the_cut_off_role) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    ModelLoadOptions opts;
    opts.wantGame = true;
    opts.decodeTextures = false;
    const struct {
        uint32_t file_id;
        const char* extra_role;    // a layer role the slots must list ("" = none required)
        const char* sampler_role;  // a role the game samplers and the recipe must list
    } models[] = {{13377, "", "diffuse"}, {14163, "mask", "mask"}};
    for (const auto& e : models) {
        const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, e.file_id, opts);
        CHECK(m != nullptr);
        if (!m) continue;
        std::set<std::string> extra, sampler, recipe;
        for (const ModelMaterialCPU& mat : m->materials) {
            for (const auto& t : mat.extraTextures) extra.insert(t.role);
            if (mat.recipe)
                for (const auto& r : mat.recipe->samplers) recipe.insert(r.role);
        }
        for (const GameMaterial& g : m->gameMaterials)
            for (const GameSamplerCPU& smp : g.samplers) sampler.insert(smp.role);
        auto list = [](const std::set<std::string>& roles) {
            std::string out;
            for (const std::string& r : roles) out += " '" + r + "'";
            return out;
        };
        std::printf("\n  %u: slots%s\n    samplers%s\n    recipe%s\n", e.file_id, list(extra).c_str(),
                    list(sampler).c_str(), list(recipe).c_str());
        for (const auto* roles : {&extra, &sampler, &recipe})
            for (const std::string& r : *roles) CHECK(r.find(' ') == std::string::npos);
        if (*e.extra_role) CHECK(extra.count(e.extra_role) == 1);
        CHECK(sampler.count(e.sampler_role) == 1);
        CHECK(recipe.count(e.sampler_role) == 1);
    }
}

// The models where splitting the whole names into words used to hand the guess to another
// label (review R47 M1, M3): 3720497 ("bike  sets m" beside "bike"; "actionpoint" won),
// 44165 ("rig  shield01" beside "Rig" materials; "Charr Skin Gray" won), 56463 ("shield
// door" beside "shield"; "Shield" won) and 3695759 ("new pandafur", dropped whole). What
// must hold whatever the art says: the guess from the file's whole names keeps every word
// of the guess from its cut-off names, the same rules on both.
CM_TEST(name_guess_dat, whole_names_keep_the_cut_off_guess) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    std::printf("\n");
    for (const uint32_t file_id : {3720497u, 44165u, 56463u, 3695759u, 1451562u, 2080186u, 25370u}) {
        const uint32_t row = FIXTURE_ROW(dat, file_id, "MODL");
        std::vector<uint8_t> bytes;
        CHECK(ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[row], bytes) == ex::GuessRead::Ok);
        ex::NameClues whole;
        CHECK(ex::read_guess_clues(bytes, *tpl, whole) == ex::GuessRead::Ok);
        ex::NameClues cut = whole;
        for (std::string& n : cut.mesh_names) n = cut_form(n);
        const ex::NameGuess gc = ex::guess_model_name(cut), gw = ex::guess_model_name(whole);
        std::printf("  %-8u cut-off names '%s' -> whole names '%s' (%s)\n", file_id, gc.text.c_str(), gw.text.c_str(),
                    gw.reason.c_str());
        CHECK(gc.source == ex::GuessSource::ArtistLabel);
        CHECK(gw.source == ex::GuessSource::ArtistLabel);
        CHECK(words_kept(gc.text, gw.text));
    }
}

// A loaded model (the viewer's path) carries both names, and the glTF node name stays the
// cut-off one: fileId 44165's "rig  shield01" mesh exports as "rig_<i>".
CM_TEST(name_guess_dat, loaded_model_shows_the_label_and_exports_the_cut_off_name) {
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    ModelLoadOptions opts;
    opts.wantGame = false;
    opts.decodeTextures = false;
    const std::shared_ptr<ModelPreview> m = load_model_by_fileid(dat, 44165, opts);
    CHECK(m != nullptr);
    if (!m) return;
    int found = 0;
    for (size_t i = 0; i < m->meshes.size(); ++i) {
        const ModelMeshCPU& mesh = m->meshes[i];
        if (mesh.meshLabel != "rig  shield01") continue;
        ++found;
        CHECK_EQ(mesh.meshName, std::string("rig"));
        CHECK_EQ(shown_mesh_name(mesh), std::string("rig  shield01"));
        CHECK_EQ(castlemist::exportgltf::mesh_node_name(*m, i, "44165"), "rig_" + std::to_string(i));
    }
    std::printf("\n  44165: %d of %zu meshes are 'rig  shield01'\n", found, m->meshes.size());
    CHECK(found > 0);
}

// What decoding mesh names whole changes, over every model of the index
// (GW2_LABEL64_ANALYSIS=1; GW2_LABEL64_STRIDE=<k> looks at every k-th model only).
// Both sides run this build's rules: per mesh, mesh_label() of the cut-off name
// (detokenizeName64's) against that of the whole one; per model, the guess from the file's
// own clues (labels and shape; no siblings or maps) from each. So the numbers are the
// effect of the decoder substitution with the rules held fixed, not this build against an
// earlier one (review R47 M2): a rule that changed for a name the cut-off decode gives as
// well shows on neither side. The rules' single-word path is the one they had before the
// split, so since the R47 fixes the two differ only on input the decoder never produced (a
// digit suffix); a comparison against the earlier build's name_guess.cpp itself is a
// scratch-build job (the R47 fix report). The guess changes are counted three ways: the
// text, the source (label, shape, ...), and the changes whose new text drops a word of the
// old one (words_kept). Prints the counts and 10 examples of each, spread over the archive;
// GW2_LABEL64_OUT=<path> also writes every changed mesh label as TSV.
CM_TEST(index_clues_dat, label64_change_count) {
    const char* on = std::getenv("GW2_LABEL64_ANALYSIS");
    if (!on || std::strcmp(on, "1") != 0) SKIP_OPT_IN("set GW2_LABEL64_ANALYSIS=1 to run");
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    open_clue_index(dat);  // only the model list is needed, not the clue tables
    const std::vector<uint32_t> all_models = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    size_t stride = 1;
    if (const char* e = std::getenv("GW2_LABEL64_STRIDE"); e && std::strtoul(e, nullptr, 10) > 0)
        stride = std::strtoul(e, nullptr, 10);
    std::FILE* out = nullptr;
    if (const char* p = std::getenv("GW2_LABEL64_OUT"); p && *p) out = std::fopen(p, "wb");
    if (out) std::fprintf(out, "baseId\tfileId\tmesh\tlabelName64\tdetokenizeName64\tmesh_label before\tmesh_label after\n");
    struct MeshChange {
        uint32_t base;
        size_t mesh;
        std::string whole, before, after;
    };
    struct GuessChange {
        uint32_t base;
        std::string before, after;
    };
    std::vector<MeshChange> mesh_changes;
    std::vector<GuessChange> guess_changes;
    std::map<std::string, size_t> new_words;  // words a changed label gained
    size_t looked = 0, read_ok = 0, meshes = 0, named = 0, decoded_differs = 0, label_changed = 0, gained = 0, lost = 0,
           reworded = 0, guess_changed = 0, guess_label_before = 0, guess_label_after = 0, source_changed = 0,
           words_dropped = 0;
    const auto t0 = Clock::now();
    for (size_t i = 0; i < all_models.size(); i += stride) {
        ++looked;
        const uint32_t b = all_models[i];
        if (b == 0 || b > dat.mft_data_list.size()) continue;
        std::vector<uint8_t> bytes;
        ex::NameClues after;
        ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[b - 1], bytes);
        if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, after);
        if (r != ex::GuessRead::Ok) continue;
        ++read_ok;
        ex::NameClues before = after;
        for (size_t k = 0; k < after.mesh_names.size(); ++k) {
            const std::string& whole = after.mesh_names[k];
            before.mesh_names[k] = cut_form(whole);
            ++meshes;
            named += !whole.empty();
            decoded_differs += whole != before.mesh_names[k];
            const std::string lb = ex::mesh_label(before.mesh_names[k]), la = ex::mesh_label(whole);
            if (lb == la) continue;
            ++label_changed;
            gained += lb.empty();
            lost += la.empty();
            reworded += !lb.empty() && !la.empty();
            mesh_changes.push_back({b, k, whole, lb, la});
            for (size_t at = 0; at < la.size();) {
                size_t end = la.find(' ', at);
                if (end == std::string::npos) end = la.size();
                const std::string w = la.substr(at, end - at);
                if ((" " + lb + " ").find(" " + w + " ") == std::string::npos) ++new_words[w];
                at = end + 1;
            }
            if (out)
                std::fprintf(out, "%u\t%u\t%zu\t'%s'\t'%s'\t%s\t%s\n", b, min_file_id(dat, b), k, whole.c_str(),
                             before.mesh_names[k].c_str(), lb.c_str(), la.c_str());
        }
        const ex::NameGuess gb = ex::guess_model_name(before), ga = ex::guess_model_name(after);
        guess_label_before += gb.source == ex::GuessSource::ArtistLabel;
        guess_label_after += ga.source == ex::GuessSource::ArtistLabel;
        source_changed += gb.source != ga.source;
        if (gb.text != ga.text) {
            ++guess_changed;
            words_dropped += !words_kept(gb.text, ga.text);
            guess_changes.push_back({b, gb.text, ga.text});
        }
    }
    if (out) std::fclose(out);
    std::printf("\n  %zu of %zu models in %.0f s; %zu read; %zu meshes, %zu named\n", looked, all_models.size(),
                ms_since(t0) / 1000.0, read_ok, meshes, named);
    std::printf("  whole name differs from the cut-off one: %zu meshes\n", decoded_differs);
    std::printf("  mesh_label changes: %zu meshes (gained %zu, lost %zu, reworded %zu)\n", label_changed, gained, lost,
                reworded);
    std::printf("  file-only guess changes: %zu of %zu models (a label guess: %zu before, %zu after)\n", guess_changed,
                read_ok, guess_label_before, guess_label_after);
    std::printf("  of which the source changed: %zu; the new text drops a word of the old: %zu\n", source_changed,
                words_dropped);
    std::vector<std::pair<size_t, std::string>> top;
    for (const auto& [w, n] : new_words) top.push_back({n, w});
    std::sort(top.rbegin(), top.rend());
    std::printf("  words the changed labels gained, most frequent:");
    for (size_t k = 0; k < 25 && k < top.size(); ++k) std::printf(" %s %zu", top[k].second.c_str(), top[k].first);
    std::printf("\n");
    std::printf("  10 mesh label changes:\n    %-8s %-8s %-4s %-16s %-14s %s\n", "baseId", "fileId", "mesh", "whole",
                "before", "after");
    for (size_t k = 0; k < 10 && k < mesh_changes.size(); ++k) {
        const MeshChange& c = mesh_changes[k * mesh_changes.size() / 10];
        std::printf("    %-8u %-8u %-4zu %-16s %-14s %s\n", c.base, min_file_id(dat, c.base), c.mesh,
                    ("'" + c.whole + "'").c_str(), ("'" + c.before + "'").c_str(), ("'" + c.after + "'").c_str());
    }
    std::printf("  10 guess changes:\n");
    for (size_t k = 0; k < 10 && k < guess_changes.size(); ++k) {
        const GuessChange& c = guess_changes[k * guess_changes.size() / 10];
        std::printf("    %-8u %-8u '%s' -> '%s'\n", c.base, min_file_id(dat, c.base), c.before.c_str(), c.after.c_str());
    }
    // The same rules run on both sides, so a label changes only where the decode does (true
    // by construction; it says nothing of a rule change, which the scratch comparison counts).
    CHECK(label_changed <= decoded_differs);
    castlemist::db::bind_archive("");
    castlemist::db::close();
}

// The weapon trait over every model of the archive (GW2_WEAPON_ANALYSIS=1; the
// figures in docs/research/gw2-armor-skins-and-dyes.md): how many models get each
// trait and how the file's own guess shows it (as the shape text, beside a label, or
// in a label that already names it), and against the collision manifest's asset
// paths, which trait each weapon kind gets ("Item/.../Greatsword/..."; the folder
// names the kind). Manifest models with a skeleton of their own are also read with
// the extractor, to count the skeletons whose holster points hold back a trait their
// stow points would give. Back items are listed by bone count, the large skeletons
// one by one from the largest, to see that no creature or body gets the trait.
// A diagnostic: it prints and asserts only that models were read. "In a label that
// names it" counts a guess whose reason names the trait and whose text does not end
// with it; weapon_traits checks the visible text (review W1 L4).
CM_TEST(index_clues_dat, weapon_trait_analysis) {
    const char* on = std::getenv("GW2_WEAPON_ANALYSIS");
    if (!on || std::strcmp(on, "1") != 0) SKIP_OPT_IN("set GW2_WEAPON_ANALYSIS=1 to measure the weapon trait");
    Gw2Dat& dat = shared_dat();
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::shared_ptr<const nlohmann::json> tpl = castlemist::tpl::get();
    if (!open_clue_index(dat)) SKIP_NO_DATA("GW2_TEST_INDEX_DB has no clue tables (built before them: rebuild it)");
    std::map<uint32_t, std::string> paths;
    castlemist::db::load_model_asset_paths([&](uint32_t b, const char* p) { paths.emplace(b, p); });
    // The weapon kind a manifest path names: the last folder that is one, for "Item" paths.
    auto kind_of = [](const std::string& p) -> std::string {
        const char sep = char(92);  // the manifest's path separator
        std::vector<std::string> dirs;
        for (size_t a = 0, e; (e = p.find(sep, a)) != std::string::npos; a = e + 1) dirs.push_back(p.substr(a, e - a));
        if (dirs.empty() || dirs[0] != "Item") return dirs.empty() ? "(none)" : "other: " + dirs[0];
        static const char* kinds[] = {"Axe", "Dagger", "Mace", "Pistol", "Scepter", "Sword", "Focus", "Shield",
                                      "Torch", "Warhorn", "Greatsword", "Hammer", "Longbow", "Shortbow", "Bow",
                                      "Rifle", "Staff", "Spear", "Speargun", "Harpoon", "Trident", "Back"};
        for (auto it = dirs.rbegin(); it != dirs.rend(); ++it)
            for (const char* k : kinds)
                if (*it == k) return k;
        if (std::find(dirs.begin(), dirs.end(), "Bundle") != dirs.end()) return "item: bundle";
        return "item: other";
    };
    const std::vector<uint32_t> models = castlemist::db::query_base_ids("", "MODL", 0, false, false, 1000000);
    std::map<std::string, int> traits, as_shape, beside, named, statuses;
    std::map<std::string, int> back_bones;  // back items by bone count
    std::vector<std::pair<uint32_t, std::string>> back_large;  // back items with 20 or more bones
    std::map<std::string, std::map<std::string, int>> by_kind;
    int own_skeleton = 0, held_back = 0, manifest_read = 0;
    const auto t0 = Clock::now();
    for (uint32_t b : models) {
        if (b == 0 || b > dat.mft_data_list.size()) continue;
        std::vector<uint8_t> bytes;
        ex::GuessRead r = ex::read_entry_for_guess(dat.file_info.file_path, dat.mft_data_list[b - 1], bytes);
        ex::NameClues c;
        if (r == ex::GuessRead::Ok) r = ex::read_guess_clues(bytes, *tpl, c);
        ++statuses[ex::guess_read_name(r)];
        if (r != ex::GuessRead::Ok) continue;
        if (c.shape.inline_bones) ++own_skeleton;
        ++traits[c.shape.weapon_trait.empty() ? "(none)" : c.shape.weapon_trait];
        // How the file's own guess shows it (the index's siblings and maps, not read
        // here, can outrank a shape guess; the trait then stands beside them).
        const auto p = paths.find(b);
        if (!c.shape.weapon_trait.empty()) {
            const ex::NameGuess g = ex::guess_model_name(c);
            if (g.source == ex::GuessSource::Shape && g.text == c.shape.weapon_trait) ++as_shape[c.shape.weapon_trait];
            else if (g.trait_in_text) ++beside[c.shape.weapon_trait];
            else if (g.trait_in_reason) ++named[c.shape.weapon_trait];
            if (c.shape.weapon_trait == "back item") {
                const uint32_t n = c.shape.inline_bones;
                ++back_bones[n == 1 ? "1" : n < 5 ? "2-4" : n < 20 ? "5-19" : n < 100 ? "20-99" : "100+"];
                if (n >= 20)
                    back_large.emplace_back(n, std::to_string(b) + " (" + std::to_string(n) + " bones) '" + g.text +
                                                   "' " + (p == paths.end() ? std::string() : p->second));
            }
        }
        if (p == paths.end()) continue;
        ++by_kind[kind_of(p->second)][c.shape.weapon_trait.empty() ? "-" : c.shape.weapon_trait];
        if (!c.shape.inline_bones || !c.shape.weapon_trait.empty()) continue;
        ++manifest_read;
        const castlemist::model::Model x = castlemist::model::Extractor(bytes, *tpl).extract();
        std::vector<std::string> names;
        bool holster = false;
        for (const castlemist::model::Bone& bone : x.skeleton.bones) {
            std::string l = bone.name;
            for (char& ch : l) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (l.find("holster") != std::string::npos) holster = true;
            else names.push_back(bone.name);
        }
        if (holster && !ex::weapon_trait_from_points(names).empty()) {
            ++held_back;
            std::printf("  held back by holster points: baseId %u %s -> '%s'\n", b, p->second.c_str(),
                        ex::weapon_trait_from_points(names).c_str());
        }
    }
    std::printf("\n  %zu MODL entries in %.0f s; reads:", models.size(), ms_since(t0) / 1000.0);
    for (const auto& [k, n] : statuses) std::printf(" %s %d,", k.c_str(), n);
    std::printf("\n  %d read models have a skeleton of their own; weapon traits:\n", own_skeleton);
    int shown_before = 0, shown_after = 0, with_trait = 0;
    for (const auto& [k, n] : traits) {
        std::printf("    %7d %s", n, k.c_str());
        if (k != "(none)") {
            std::printf(" (the guess without index clues shows it: as the shape %d, beside a label %d, "
                        "in a label that names it %d)",
                        as_shape[k], beside[k], named[k]);
            with_trait += n;
            shown_before += as_shape[k];
            shown_after += as_shape[k] + beside[k] + named[k];
        }
        std::printf("\n");
    }
    std::printf("  %d models with a trait; the guess shows it for %d as the shape text, for %d in all\n", with_trait,
                shown_before, shown_after);
    std::printf("  back items by bone count:");
    for (const auto& [k, n] : back_bones) std::printf(" %s: %d,", k.c_str(), n);
    std::printf("\n");
    // Largest first (then by baseId), so the 40 shown always hold the maximum.
    std::sort(back_large.begin(), back_large.end(),
              [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
    size_t over_340 = 0;
    for (const auto& e : back_large) over_340 += e.first > 340;
    std::printf("  %zu back items with 20 or more bones, %zu with more than 340; the largest: %s\n", back_large.size(),
                over_340, back_large.empty() ? "-" : back_large.front().second.c_str());
    for (size_t i = 0; i < back_large.size() && i < 40; ++i)
        std::printf("    back item with a large skeleton: baseId %s\n", back_large[i].second.c_str());
    if (back_large.size() > 40) std::printf("    ... and %zu more\n", back_large.size() - 40);
    std::printf("  by the collision manifest's weapon kind (%zu paths):\n", paths.size());
    for (const auto& [k, row] : by_kind) {
        std::printf("    %-16s", k.c_str());
        for (const auto& [t, n] : row) std::printf("  %s %d", t.c_str(), n);
        std::printf("\n");
    }
    std::printf("  %d manifest models with a skeleton and no trait re-read; %d held back by holster points\n",
                manifest_read, held_back);
    CHECK(statuses["ok"] > 0);
    castlemist::db::bind_archive("");
    castlemist::db::close();
}
