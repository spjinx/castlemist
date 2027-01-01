/// @file
/// @brief The bounded MODL reader behind name guesses (name_guess.h, review R23 H1),
///        data-free: synthetic packfiles (name_guess_fixture.h) read from buffers
///        whose end touches a no-access page, so any read past the data faults.

#include "test_framework.h"

#include "name_guess_fixture.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/extract/model_materials.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <set>
#include <span>
#include <string>
#include <vector>

#define CHECK_MSG(expr, msg) \
    do { \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace ex = castlemist::extract;
using castlemist::test_guess::GuardedBytes;
using castlemist::test_guess::MeshSpec;
using castlemist::test_guess::mini_template;
using castlemist::test_guess::ModelSpec;
using castlemist::test_guess::ModlBuilder;

namespace {

ex::GuessRead read(const std::vector<uint8_t>& bytes, ex::NameClues& c, const ex::GuessReadLimits& lim = {}) {
    GuardedBytes g(bytes);
    return ex::read_guess_clues(std::span<const uint8_t>(g.data(), g.size()), mini_template(), c, lim);
}

ex::GuessRead rig(const std::vector<uint8_t>& bytes, std::string& trait, const ex::GuessReadLimits& lim = {}) {
    GuardedBytes g(bytes);
    return ex::read_guess_rig_trait(std::span<const uint8_t>(g.data(), g.size()), mini_template(), trait, lim);
}

MeshSpec mesh(const char* name, const char* material, float lo, float hi, uint32_t verts = 3) {
    MeshSpec m;
    m.mesh_name = name;
    m.material_name = material;
    m.vertex_count = verts;
    for (int k = 0; k < 3; ++k) {
        m.min[k] = lo;
        m.max[k] = hi;
    }
    return m;
}

ModelSpec tombstone() {
    ModelSpec m;
    m.meshes = {mesh("tombstone", "SandstoneTex", -10, 10), mesh("lod", "", 0, 60)};
    m.skel = true;
    m.bones = {"bone:Root", "bone:Base", "bone:Top"};
    return m;
}

} // namespace

CM_TEST(name_guess_reader, reads_names_bounds_and_bone_count) {
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(tombstone()), c) == ex::GuessRead::Ok);
    CHECK(c.mesh_names == std::vector<std::string>({"tombstone", "lod"}));
    CHECK(c.material_names == std::vector<std::string>({"SandstoneTex", ""}));
    CHECK(c.shape.known);
    CHECK_EQ(c.shape.meshes, uint32_t(2));
    CHECK_EQ(c.shape.inline_bones, uint32_t(3));
    CHECK_EQ(c.shape.external_rig, uint32_t(0));
    CHECK_NEAR(c.shape.size[0], 70.0f, 1e-4);  // -10 .. 60
    CHECK_EQ(ex::guess_model_name(c).text, std::string("tombstone"));
}

CM_TEST(name_guess_reader, meshes_without_vertices_add_no_bounds_and_null_geometry_is_skipped) {
    ModelSpec m;
    m.meshes = {mesh("crate", "", 0, 5), mesh("ghost", "", -1000, 1000, 0), mesh("gone", "", -5000, 5000)};
    m.meshes[2].null_geometry = true;  // the extractor drops such a mesh
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(m), c) == ex::GuessRead::Ok);
    CHECK(c.mesh_names == std::vector<std::string>({"crate", "ghost"}));
    CHECK_NEAR(c.shape.size[0], 5.0f, 1e-4);
}

// The reader decodes a mesh name whole (labelName64), not cut at its first 0 group:
// fileId 44165's "rig  shield01" and 14182's " brandedchar" (GV2 census), which the
// extractor's meshName keeps as "rig" and "".
CM_TEST(name_guess_reader, mesh_names_are_read_whole) {
    ModelSpec m;
    m.meshes = {mesh("", "", 0, 5), mesh("", "", 0, 5)};
    m.meshes[0].mesh_token = 0x1011854A26001D32ull;
    m.meshes[1].mesh_token = 0x0905032148E0C840ull;
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(m), c) == ex::GuessRead::Ok);
    CHECK(c.mesh_names == std::vector<std::string>({"rig  shield01", " brandedchar"}));
    CHECK_EQ(ex::guess_model_name(c).text, std::string("rig shield"));
}

CM_TEST(name_guess_reader, external_rig_and_its_trait) {
    ModelSpec piece;
    piece.meshes = {mesh("polysurface", "AmatShader1", 0, 30)};
    piece.skel = true;
    piece.external_rig = 15212;
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(piece), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.external_rig, uint32_t(15212));
    CHECK_EQ(c.shape.inline_bones, uint32_t(0));
    CHECK_EQ(ex::guess_model_name(c).text, std::string("worn piece"));

    ModelSpec r;
    r.meshes = {mesh("body", "", 0, 1)};
    r.skel = true;
    r.bones = {"bone:Pelvis", "bone:Breasts"};
    std::string trait;
    CHECK(rig(ModlBuilder::build(r), trait) == ex::GuessRead::Ok);
    CHECK_EQ(trait, std::string("female body"));
    r.bones = {"bone:Pelvis", "bone:Beard01"};
    CHECK(rig(ModlBuilder::build(r), trait) == ex::GuessRead::Ok);
    CHECK_EQ(trait, std::string("male body"));
    r.bones = {"Tail01", "Tail02"};
    CHECK(rig(ModlBuilder::build(r), trait) == ex::GuessRead::Ok);
    CHECK_EQ(trait, std::string("tail"));
}

// The model's own attach points: the weapon trait, and the shape guess it gives.
CM_TEST(name_guess_reader, own_attach_points_give_the_weapon_trait) {
    ModelSpec w;
    w.meshes = {mesh("polysurface", "AmatShader1", -4, 40)};
    w.skel = true;
    w.bones = {"actionpoint:FXTip", "actionpoint:RGripHand", "actionpoint:RStowBack"};
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(3));
    CHECK_EQ(c.shape.weapon_trait, std::string("two-handed weapon"));
    const ex::NameGuess g = ex::guess_model_name(c);
    CHECK(g.source == ex::GuessSource::Shape);
    CHECK_EQ(g.text, std::string("two-handed weapon"));

    w.bones = {"actionpoint:CStowBack", "actionpoint:ShieldGrip"};
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string("shield"));
    // A body's skeleton, and one without attach points: none.
    w.bones = {"bone:Pelvis", "actionpoint:RHolsterBack", "actionpoint:LHolsterHip"};
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string());
    CHECK(read(ModlBuilder::build(tombstone()), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string());
    // A worn piece: its skeleton is its rig's, and nothing of its own is read.
    w.bones.clear();
    w.external_rig = 15212;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string());
    // A bone count past the data: no skeleton, so no trait.
    w = ModelSpec{};
    w.meshes = {mesh("polysurface", "", 0, 1)};
    w.skel = true;
    w.bones = {"actionpoint:RStowHip"};
    w.declared_bones = 4000;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(0));
    CHECK_EQ(c.shape.weapon_trait, std::string());
}

// A trait comes from the whole list of names only (review W1 M2): bones past the cap
// or a last name cut off by the end of the data could hold the Holster point that
// vetoes it. The count and the other clues stay as before.
CM_TEST(name_guess_reader, a_partly_read_skeleton_gives_no_weapon_trait) {
    ModelSpec w;
    w.meshes = {mesh("polysurface", "", 0, 1)};
    w.skel = true;
    w.bones = {"actionpoint:RStowHip", "actionpoint:CHolsterBack"};
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(2));
    CHECK_EQ(c.shape.weapon_trait, std::string());  // the control: the holster vetoes it
    // The cap stops before the veto: the stow point alone must not give the trait.
    ex::GuessReadLimits one;
    one.max_bones = 1;
    CHECK(read(ModlBuilder::build(w), c, one) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(1));
    CHECK_EQ(c.shape.weapon_trait, std::string());
    // At the default cap: the veto in slot 4,097.
    w.bones.assign(4096, "bone:Chain");
    w.bones[0] = "actionpoint:RStowHip";
    w.bones.push_back("actionpoint:CHolsterBack");
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(4096));
    CHECK_EQ(c.shape.weapon_trait, std::string());
    // A count far past the 4,096 slots the data holds, as the extractor reads it.
    w.bones.pop_back();
    w.declared_bones = 4000000000u;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(4096));
    CHECK_EQ(c.shape.weapon_trait, std::string());
    // The same 4,096 names with their own count: complete, so the trait.
    w.declared_bones = 0;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string("one-handed weapon"));

    // The last name runs into the end of the data without its NUL: no trait. The
    // control, the same name terminated where it lies, gives one.
    w = ModelSpec{};
    w.meshes = {mesh("polysurface", "", 0, 1)};
    w.skel = true;
    w.bones = {"bone:Root", "actionpoint:RStowHip"};
    w.last_bone_at_end = true;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(2));
    CHECK(c.mesh_names == std::vector<std::string>({"polysurface"}));
    CHECK_EQ(c.shape.weapon_trait, std::string());
    w.bones.back().push_back('\0');  // the same place, with its NUL as the last byte
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string("one-handed weapon"));
    // A name longer than 64 bytes is read whole up to its NUL, as the extractor reads
    // up to 256 bytes of it, and counts as read.
    w.bones = {"actionpoint:RStowHip", "bone:" + std::string(80, 'x')};
    w.last_bone_at_end = false;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.weapon_trait, std::string("one-handed weapon"));
}

// The weapon pass reads each name through its NUL, within the 256 bytes the extractor
// reads (gw2model.hpp readCStr), and gives no trait when it cannot see the whole name
// (review W1b M2 residual): a name the end of the data cuts off, at any length, or one
// with no NUL in 256 bytes. A complete name gives what the extractor's names give,
// past the 64 bytes the reader once stopped at.
CM_TEST(name_guess_reader, weapon_trait_reads_each_name_through_its_nul) {
    // The extractor's names -> the trait, on the same bytes.
    auto extractor_trait = [](const std::vector<uint8_t>& bytes) {
        const castlemist::model::Model m = castlemist::model::Extractor(bytes, mini_template()).extract();
        std::vector<std::string> names;
        for (const castlemist::model::Bone& b : m.skeleton.bones) names.push_back(b.name);
        return ex::weapon_trait_from_points(names);
    };
    ModelSpec w;
    w.meshes = {mesh("replace", "", 0, 1)};
    w.skel = true;
    for (const size_t n : {size_t(20), size_t(63), size_t(64), size_t(65), size_t(80), size_t(255), size_t(256),
                           size_t(300)}) {
        // Unterminated at the end of the data: never the trait, whatever the length.
        w.bones = {"actionpoint:RStowHip", std::string(n, 'x')};
        w.last_bone_at_end = true;
        ex::NameClues c;
        CHECK_MSG(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok, "eof n=" + std::to_string(n));
        CHECK_EQ(c.shape.inline_bones, uint32_t(2));
        CHECK(c.mesh_names == std::vector<std::string>({"replace"}));
        CHECK_MSG(c.shape.weapon_trait.empty(), "eof n=" + std::to_string(n) + " gave " + c.shape.weapon_trait);
        // The same name with its NUL as the last byte: complete below 256 bytes, and then
        // the extractor's trait. At 256 or more the NUL lies past what either reads.
        w.bones.back().push_back('\0');
        const std::vector<uint8_t> bytes = ModlBuilder::build(w);
        CHECK(read(bytes, c) == ex::GuessRead::Ok);
        CHECK_EQ(c.shape.inline_bones, uint32_t(2));
        if (n < 256) {
            CHECK_MSG(c.shape.weapon_trait == "one-handed weapon", "nul n=" + std::to_string(n));
            CHECK_EQ(c.shape.weapon_trait, extractor_trait(bytes));
        } else {
            CHECK_MSG(c.shape.weapon_trait.empty(), "nul n=" + std::to_string(n) + " gave " + c.shape.weapon_trait);
        }
    }
    // A holster point past byte 64 behind a long numeric prefix, which the matcher
    // accepts ("actionpoint1:" on one retail greatsword): it still vetoes the trait, as
    // the extractor's names do, terminated or not, at the end of the data or not.
    for (const size_t digits : {size_t(44), size_t(45), size_t(52), size_t(200)}) {
        for (const bool at_end : {false, true}) {
            for (const bool nul : {false, true}) {
                w.bones = {"actionpoint:RStowHip", "actionpoint" + std::string(digits, '1') + ":CHolsterBack"};
                if (nul) w.bones.back().push_back('\0');
                w.last_bone_at_end = at_end;
                const std::vector<uint8_t> bytes = ModlBuilder::build(w);
                ex::NameClues c;
                const std::string what = "digits=" + std::to_string(digits) + " end=" + std::to_string(at_end) +
                                         " nul=" + std::to_string(nul);
                CHECK_MSG(read(bytes, c) == ex::GuessRead::Ok, what);
                CHECK_EQ(c.shape.inline_bones, uint32_t(2));
                CHECK(c.mesh_names == std::vector<std::string>({"replace"}));
                CHECK_MSG(c.shape.weapon_trait.empty(), what + " gave " + c.shape.weapon_trait);
                if (!at_end || nul) CHECK_EQ(extractor_trait(bytes), std::string());
            }
        }
    }
    // A name with no NUL in 256 bytes while the data goes on: the extractor keeps its
    // first 256 bytes and cannot tell; the reader declines the trait and keeps the rest.
    w.bones = {"actionpoint:RStowHip", "actionpoint" + std::string(250, '1') + ":CHolsterBack"};
    w.last_bone_at_end = false;
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(2));
    CHECK(c.mesh_names == std::vector<std::string>({"replace"}));
    CHECK_EQ(c.shape.weapon_trait, std::string());
    // A name of exactly 255 bytes and its NUL, then more bones: complete.
    w.bones = {"actionpoint:RStowHip", "bone:" + std::string(250, 'x'), "bone:Root"};
    CHECK(read(ModlBuilder::build(w), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(3));
    CHECK_EQ(c.shape.weapon_trait, std::string("one-handed weapon"));
}

// Reading the names never changes what the read without them gave: at every work
// budget the status and the bone count are those of a read that stops at the
// count, and a budget that runs out among the names only loses the trait.
CM_TEST(name_guess_reader, attach_point_names_never_change_the_other_clues) {
    ModelSpec w;
    w.meshes = {mesh("dagger", "", 0, 20)};
    w.skel = true;
    for (int i = 0; i < 40; ++i) w.bones.push_back("bone:Chain" + std::to_string(i));
    w.bones.push_back("actionpoint:LStowHip");
    const std::vector<uint8_t> bytes = ModlBuilder::build(w);
    ex::NameClues full;
    CHECK(read(bytes, full) == ex::GuessRead::Ok);
    CHECK_EQ(full.shape.weapon_trait, std::string("one-handed weapon"));
    bool lost_only_the_trait = false;
    uint64_t first_ok = 0;
    for (uint64_t work = 1; work < 2000; ++work) {
        ex::GuessReadLimits lim;
        lim.max_work = work;
        ex::NameClues c;
        const ex::GuessRead r = read(bytes, c, lim);
        CHECK(r == ex::GuessRead::Ok || r == ex::GuessRead::OverBudget);
        if (r != ex::GuessRead::Ok) {
            CHECK(first_ok == 0);  // once a budget suffices, every larger one does
            continue;
        }
        if (!first_ok) first_ok = work;
        CHECK(c.mesh_names == full.mesh_names);
        CHECK_EQ(c.shape.inline_bones, full.shape.inline_bones);
        if (c.shape.weapon_trait.empty()) lost_only_the_trait = true;
        else CHECK_EQ(c.shape.weapon_trait, full.shape.weapon_trait);
    }
    CHECK(first_ok > 0);
    CHECK(lost_only_the_trait);  // the 41 names cost more than the count: some budgets fall between
}

// Review R23 M5: every mesh keeps its own material label, whatever slot it uses.
CM_TEST(name_guess_reader, shared_and_absent_material_slots_keep_per_mesh_labels) {
    ModelSpec m;
    m.meshes = {mesh("polysurface", "AmatShader1", 0, 10), mesh("polysurface", "KiteCityBoat_02:Plank", 0, 10),
                mesh("polysurface", "BalloonCrate", 0, 10)};
    m.meshes[0].material_index = 0;
    m.meshes[1].material_index = 0;   // shares slot 0 with the generic first label
    m.meshes[2].material_index = 99;  // a slot the model has no material for
    ex::NameClues c;
    CHECK(read(ModlBuilder::build(m), c) == ex::GuessRead::Ok);
    CHECK(c.material_names ==
          std::vector<std::string>({"AmatShader1", "KiteCityBoat_02:Plank", "BalloonCrate"}));
    const ex::NameGuess g = ex::guess_model_name(c);
    CHECK_EQ(g.text, std::string("Kite City Boat"));
    CHECK(g.reason.find("Balloon Crate") != std::string::npos);
}

CM_TEST(name_guess_reader, not_a_model_and_no_meshes) {
    ex::NameClues c;
    std::vector<uint8_t> b = ModlBuilder::build(tombstone());
    b[8] = 'A';  // "AODL"
    CHECK(read(b, c) == ex::GuessRead::NotModel);
    CHECK(read({}, c) == ex::GuessRead::NotModel);
    CHECK(read({'P', 'F'}, c) == ex::GuessRead::NotModel);
    ModelSpec empty;
    CHECK(read(ModlBuilder::build(empty), c) == ex::GuessRead::NoMeshes);
    CHECK(c.mesh_names.empty());
}

// Every prefix of a valid file: never a read past the data (the guard page would
// fault), and a cut anywhere before the end of the GEOM chunk is never read as a
// model. A cut after it still reads (the skeleton is optional), with every mesh.
CM_TEST(name_guess_reader, truncated_streams_are_rejected) {
    const std::vector<uint8_t> full = ModlBuilder::build(tombstone());
    size_t geom_end = 0;
    for (size_t i = 0; i + 4 <= full.size(); ++i)
        if (std::memcmp(&full[i], "SKEL", 4) == 0) geom_end = i;
    CHECK(geom_end > 0);
    ex::NameClues c;
    CHECK(read(full, c) == ex::GuessRead::Ok);
    for (size_t n = 0; n < full.size(); ++n) {
        const std::vector<uint8_t> cut(full.begin(), full.begin() + static_cast<long>(n));
        const ex::GuessRead r = read(cut, c);
        if (n < geom_end) CHECK(r != ex::GuessRead::Ok);
        if (r == ex::GuessRead::Ok) CHECK_EQ(c.mesh_names.size(), size_t(2));
        std::string t;
        (void)rig(cut, t);
    }
}

CM_TEST(name_guess_reader, spans_past_the_end_are_rejected) {
    ex::NameClues c;
    // A mesh count whose pointer array would run past the data.
    ModelSpec m = tombstone();
    m.declared_meshes = 1000;
    CHECK(read(ModlBuilder::build(m), c) == ex::GuessRead::Malformed);
    // A count over the cap is refused before anything is walked.
    m.declared_meshes = 5000;
    CHECK(read(ModlBuilder::build(m), c) == ex::GuessRead::OverBudget);
    // A bone count past the data: no skeleton for the guess, and no rig trait.
    m = tombstone();
    m.declared_bones = 4000;
    CHECK(read(ModlBuilder::build(m), c) == ex::GuessRead::Ok);
    CHECK_EQ(c.shape.inline_bones, uint32_t(0));
    std::string trait;
    CHECK(rig(ModlBuilder::build(m), trait) == ex::GuessRead::Malformed);
    // A chunk size past the data.
    std::vector<uint8_t> b = ModlBuilder::build(tombstone());
    b[12 + 4] = 0xFF;
    b[12 + 5] = 0xFF;
    CHECK(read(b, c) == ex::GuessRead::Malformed);
    // A header size past the data.
    b = ModlBuilder::build(tombstone());
    b[6] = 0xFF;
    b[7] = 0x7F;
    CHECK(read(b, c) == ex::GuessRead::Malformed);
}

CM_TEST(name_guess_reader, pointers_outside_the_data_are_never_followed) {
    const std::vector<uint8_t> good = ModlBuilder::build(tombstone());
    ModlBuilder w;
    w.b = good;
    // The GEOM root's mesh array pointer: aim it past the end, then before the start.
    const size_t geom_root = 12 + 20 + 16;  // header, the 20-byte MODL chunk, GEOM's chunk header
    w.put64(geom_root + 4, 0x7FFFFFFFFFFFFFF0ull);
    ex::NameClues c;
    CHECK(read(w.b, c) == ex::GuessRead::Malformed);
    w.put64(geom_root + 4, static_cast<uint64_t>(-static_cast<int64_t>(geom_root + 64)));
    CHECK(read(w.b, c) == ex::GuessRead::Malformed);
    w.put64(geom_root + 4, 0x8000000000000000ull);  // INT64_MIN
    CHECK(read(w.b, c) == ex::GuessRead::Malformed);
    // Every 8-byte window rewritten to a far pointer, one at a time: no fault.
    for (size_t at = 12; at + 8 <= good.size(); at += 4) {
        w.b = good;
        w.put64(at, 0x00000000FFFFFF00ull);
        (void)read(w.b, c);
        std::string t;
        (void)rig(w.b, t);
    }
}

CM_TEST(name_guess_reader, work_budget_and_chunk_cap) {
    ModelSpec m;
    for (int i = 0; i < 50; ++i) m.meshes.push_back(mesh("crate", "Wood", 0, 1));
    ex::NameClues c;
    ex::GuessReadLimits lim;
    CHECK(read(ModlBuilder::build(m), c, lim) == ex::GuessRead::Ok);
    lim.max_work = 100;
    CHECK(read(ModlBuilder::build(m), c, lim) == ex::GuessRead::OverBudget);
    lim = {};
    lim.max_meshes = 10;
    CHECK(read(ModlBuilder::build(m), c, lim) == ex::GuessRead::OverBudget);
    lim = {};
    lim.max_chunks = 1;
    CHECK(read(ModlBuilder::build(m), c, lim) == ex::GuessRead::OverBudget);
}

CM_TEST(name_guess_reader, template_without_the_types_is_unsupported_or_empty) {
    const nlohmann::json no_types = nlohmann::json::parse(R"({"chunks": {}})");
    const std::vector<uint8_t> b = ModlBuilder::build(tombstone());
    ex::NameClues c;
    CHECK(ex::read_guess_clues(b, no_types, c) == ex::GuessRead::Unsupported);
    nlohmann::json other = mini_template();
    other["chunks"]["GEOM"]["1"] = "Missing";
    CHECK(ex::read_guess_clues(b, other, c) == ex::GuessRead::NoMeshes);
    // A template that nests a struct in itself stops instead of recursing.
    nlohmann::json loop = mini_template();
    loop["types"]["TMesh"]["fields"][0] = {{"name", "self"}, {"kind", "struct"}, {"type", "TMesh"}};
    CHECK(ex::read_guess_clues(b, loop, c) == ex::GuessRead::Unsupported);
}

// ---- the size caps hold before anything is allocated

CM_TEST(name_guess_reader, declared_sizes_over_the_caps_are_refused) {
    ex::GuessReadLimits lim;
    lim.max_raw_bytes = 64;
    lim.max_decompressed_bytes = 1024;
    std::vector<uint8_t> out;
    // Stored size over the raw cap.
    CHECK(ex::decompress_for_guess(std::vector<uint8_t>(65, 0), true, out, lim) == ex::GuessRead::TooLarge);
    // Uncompressed entry over the decompressed cap.
    lim.max_raw_bytes = 4096;
    CHECK(ex::decompress_for_guess(std::vector<uint8_t>(1025, 0), false, out, lim) == ex::GuessRead::TooLarge);
    CHECK(ex::decompress_for_guess(std::vector<uint8_t>(1024, 7), false, out, lim) == ex::GuessRead::Ok);
    CHECK_EQ(out.size(), size_t(1024));
    // A compressed stream whose header declares 4 GB - 1: refused, nothing reserved.
    std::vector<uint8_t> hdr = {0, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK(ex::decompress_for_guess(hdr, true, out, lim) == ex::GuessRead::TooLarge);
    CHECK(out.empty());
    hdr[4] = 0x01; hdr[5] = 0x04; hdr[6] = 0; hdr[7] = 0;  // 1025
    CHECK(ex::decompress_for_guess(hdr, true, out, lim) == ex::GuessRead::TooLarge);
    // Too short for the header.
    CHECK(ex::decompress_for_guess(std::vector<uint8_t>(5, 0), true, out, lim) == ex::GuessRead::Malformed);
    // A garbage stream under the caps: no crash, a failure or bounded output.
    hdr[4] = 0x00; hdr[5] = 0x02;  // 512
    const ex::GuessRead r = ex::decompress_for_guess(hdr, true, out, lim);
    CHECK(r == ex::GuessRead::ReadFailed || (r == ex::GuessRead::Ok && out.size() <= 512));
}

CM_TEST(name_guess_reader, entry_over_the_raw_cap_is_refused_before_reading) {
    MftData e;
    e.size = 0xFFFFFFFFu;
    e.compression_flag = 8;
    std::vector<uint8_t> out;
    // The path does not exist: a read attempt would be ReadFailed, the cap answers first.
    CHECK(ex::read_entry_for_guess("Z:\\no\\such\\Gw2.dat", e, out) == ex::GuessRead::TooLarge);
    e.size = 100;
    CHECK(ex::read_entry_for_guess("Z:\\no\\such\\Gw2.dat", e, out) == ex::GuessRead::ReadFailed);
    std::atomic<bool> cancel{true};
    CHECK(ex::read_entry_for_guess("Z:\\no\\such\\Gw2.dat", e, out, {}, &cancel) == ex::GuessRead::Cancelled);
    e.size = 0;
    CHECK(ex::read_entry_for_guess("Z:\\no\\such\\Gw2.dat", e, out) == ex::GuessRead::NotModel);
}

// ---- the index's clue reader: MODL textures and mapc props

namespace {

/// The fields read_model_textures and read_map_models use, in the retail layout's
/// shape (MODL permutations[] inline -> materials pointer array -> textures[] inline
/// with a filename; prp2 prop arrays of structs with a filename, propInstanceArray with
/// extra transforms), plus fields they must step over.
const nlohmann::json& clue_template() {
    static const nlohmann::json t = nlohmann::json::parse(R"({
      "format": "test", "pointerSize": 64,
      "fileTypes": {"MODL": {"MODL": {"1": "TClueModel"}}, "mapc": {"prp2": {"1": "TProps"}}},
      "types": {
        "TClueModel": {"fields": [
          {"name": "flags", "kind": "dword"},
          {"name": "permutations", "kind": "array_ptr", "element": {"struct": "TPerm"}}]},
        "TPerm": {"fields": [
          {"name": "token", "kind": "qword"},
          {"name": "materials", "kind": "ptr_array_ptr", "element": {"struct": "TMat"}}]},
        "TMat": {"fields": [
          {"name": "x", "kind": "dword"},
          {"name": "textures", "kind": "array_ptr", "element": {"struct": "TTex"}},
          {"name": "filename", "kind": "filename"}]},
        "TTex": {"fields": [{"name": "filename", "kind": "filename"}, {"name": "flags", "kind": "dword"}]},
        "TProps": {"fields": [
          {"name": "propArray", "kind": "array_ptr", "element": {"struct": "TProp"}},
          {"name": "propAnimArray", "kind": "array_ptr", "element": {"struct": "TProp"}},
          {"name": "propInstanceArray", "kind": "array_ptr", "element": {"struct": "TInst"}},
          {"name": "propMetaArray", "kind": "array_ptr", "element": {"struct": "TProp"}},
          {"name": "propToolArray", "kind": "array_ptr", "element": {"struct": "TProp"}}]},
        "TProp": {"fields": [{"name": "filename", "kind": "filename"}, {"name": "id", "kind": "qword"}]},
        "TInst": {"fields": [
          {"name": "filename", "kind": "filename"},
          {"name": "transforms", "kind": "array_ptr", "element": {"struct": "TXf"}}]},
        "TXf": {"fields": [{"name": "pos", "kind": "float3"}]}
      }})");
    return t;
}

/// A GW2 filename record for @p id at a new spot; returns where.
size_t filename(ModlBuilder& w, uint32_t id) {
    const uint16_t hi = static_cast<uint16_t>(0x100 + (id - 1) / 0xFF00);
    const uint16_t lo = static_cast<uint16_t>(id + 0xFF00FF - 0xFF00u * hi);
    const size_t at = w.zeros(8);
    w.b[at] = lo & 0xFF; w.b[at + 1] = lo >> 8; w.b[at + 2] = hi & 0xFF; w.b[at + 3] = hi >> 8;
    return at;
}

void pf_header(ModlBuilder& w, const char* container) {
    w.u8('P'); w.u8('F'); w.u16(4); w.u16(0); w.u16(12);
    for (int i = 0; i < 4; ++i) w.u8(static_cast<uint8_t>(container[i]));
}

/// A MODL whose permutations each list materials, each listing texture fileIds (0 = a
/// null filename); a material given as {UINT32_MAX} is a null material pointer.
std::vector<uint8_t> textured_model(const std::vector<std::vector<std::vector<uint32_t>>>& perms,
                                    uint32_t declared_materials = 0) {
    ModlBuilder w;
    pf_header(w, "MODL");
    const size_t c = w.begin_chunk("MODL", 1);
    const size_t root = w.zeros(16);  // flags, permutations {count, ptr}
    w.put32(root + 4, static_cast<uint32_t>(perms.size()));
    const size_t parr = w.zeros(20 * std::max<size_t>(perms.size(), 1));
    if (!perms.empty()) w.ptr(root + 8, parr);
    for (size_t p = 0; p < perms.size(); ++p) {
        const size_t perm = parr + 20 * p;  // token 8, materials {count, ptr}
        const auto& mats = perms[p];
        w.put32(perm + 8, declared_materials && p == 0 ? declared_materials : static_cast<uint32_t>(mats.size()));
        if (mats.empty()) continue;
        const size_t marr = w.zeros(8 * mats.size());
        w.ptr(perm + 12, marr);
        for (size_t m = 0; m < mats.size(); ++m) {
            if (mats[m].size() == 1 && mats[m][0] == UINT32_MAX) continue;  // null material
            const size_t mat = w.zeros(24);  // x, textures {count, ptr}, material filename
            w.ptr(mat + 16, filename(w, static_cast<uint32_t>(1000 + m)));
            w.ptr(marr + 8 * m, mat);
            w.put32(mat + 4, static_cast<uint32_t>(mats[m].size()));
            if (mats[m].empty()) continue;
            const size_t tarr = w.zeros(12 * mats[m].size());
            w.ptr(mat + 8, tarr);
            for (size_t t = 0; t < mats[m].size(); ++t)
                if (mats[m][t]) w.ptr(tarr + 12 * t, filename(w, mats[m][t]));
        }
    }
    w.end_chunk(c);
    return w.b;
}

struct InstSpec {
    uint32_t model = 0;
    uint32_t transforms = 0;
};

/// A mapc with a prp2 chunk: each prop array as model fileIds; propInstanceArray as
/// models with extra transforms.
std::vector<uint8_t> prop_map(const std::vector<uint32_t>& props, const std::vector<uint32_t>& anim,
                              const std::vector<InstSpec>& inst, const std::vector<uint32_t>& meta,
                              const std::vector<uint32_t>& tool, uint32_t declared_props = 0) {
    ModlBuilder w;
    pf_header(w, "mapc");
    size_t c = w.begin_chunk("havk", 1);  // a chunk the reader skips
    w.u32(1);
    w.end_chunk(c);
    c = w.begin_chunk("prp2", 1);
    const size_t root = w.zeros(60);  // five {count, ptr}
    auto plain = [&](size_t field, const std::vector<uint32_t>& ids, uint32_t declared) {
        w.put32(root + field, declared ? declared : static_cast<uint32_t>(ids.size()));
        if (ids.empty()) return;
        const size_t arr = w.zeros(16 * ids.size());
        w.ptr(root + field + 4, arr);
        for (size_t i = 0; i < ids.size(); ++i)
            if (ids[i]) w.ptr(arr + 16 * i, filename(w, ids[i]));
    };
    plain(0, props, declared_props);
    plain(12, anim, 0);
    plain(36, meta, 0);
    plain(48, tool, 0);
    w.put32(root + 24, static_cast<uint32_t>(inst.size()));
    if (!inst.empty()) {
        const size_t arr = w.zeros(20 * inst.size());
        w.ptr(root + 28, arr);
        for (size_t i = 0; i < inst.size(); ++i) {
            w.ptr(arr + 20 * i, filename(w, inst[i].model));
            w.put32(arr + 20 * i + 8, inst[i].transforms);
            if (inst[i].transforms) w.ptr(arr + 20 * i + 12, w.zeros(12 * inst[i].transforms));
        }
    }
    w.end_chunk(c);
    return w.b;
}

ex::GuessRead textures(const std::vector<uint8_t>& b, std::vector<uint32_t>& out, const ex::GuessReadLimits& l = {},
                       const nlohmann::json& tpl = clue_template()) {
    GuardedBytes g(b);
    return ex::read_model_textures(std::span<const uint8_t>(g.data(), g.size()), tpl, out, l);
}

ex::GuessRead placements(const std::vector<uint8_t>& b, std::vector<std::pair<uint32_t, uint32_t>>& out,
                         const ex::GuessReadLimits& l = {}, const nlohmann::json& tpl = clue_template()) {
    GuardedBytes g(b);
    return ex::read_map_models(std::span<const uint8_t>(g.data(), g.size()), tpl, out, l);
}

} // namespace

CM_TEST(name_guess_reader, textures_of_permutation_zero_distinct_and_sorted) {
    std::vector<uint32_t> t;
    // Two materials sharing 200, a null material, a null filename; permutation 1 is not read.
    const auto b = textured_model({{{300, 200}, {UINT32_MAX}, {200, 0, 100000}}, {{999}}});
    CHECK(textures(b, t) == ex::GuessRead::Ok);
    CHECK(t == (std::vector<uint32_t>{200, 300, 100000}));
    // No permutations, no materials, no textures: Ok with none.
    for (const auto& empty : {textured_model({}), textured_model({{}}), textured_model({{{}}})}) {
        t = {1};
        CHECK(textures(empty, t) == ex::GuessRead::Ok);
        CHECK(t.empty());
    }
}

CM_TEST(name_guess_reader, textures_refuse_what_is_not_a_described_model) {
    std::vector<uint32_t> t = {1};
    const auto b = textured_model({{{100}}});
    // A map is not a model.
    CHECK(textures(prop_map({5}, {}, {}, {}, {}), t) == ex::GuessRead::NotModel);
    CHECK(t.empty());
    // A template that cannot name the MODL chunk: Unsupported. Without types at all too.
    nlohmann::json other = clue_template();
    other["fileTypes"]["MODL"]["MODL"].erase("1");
    CHECK(textures(b, t, {}, other) == ex::GuessRead::Unsupported);
    CHECK(textures(b, t, {}, nlohmann::json::object()) == ex::GuessRead::Unsupported);
    // The guess template has no permutations field: Ok with none, nothing guessed at.
    CHECK(textures(b, t, {}, mini_template()) == ex::GuessRead::Ok);
    CHECK(t.empty());
}

CM_TEST(name_guess_reader, textures_counts_past_the_data_or_the_caps_are_refused) {
    std::vector<uint32_t> t = {1};
    // 3000 materials declared, one present: the pointer array runs past the data.
    CHECK(textures(textured_model({{{100}}}, 3000), t) != ex::GuessRead::Ok);
    CHECK(t.empty());
    // Over the mesh cap: refused before reading.
    ex::GuessReadLimits l;
    l.max_meshes = 2;
    CHECK(textures(textured_model({{{1}, {2}, {3}}}), t, l) == ex::GuessRead::OverBudget);
    CHECK(textures(textured_model({{{1, 2, 3}}}), t, l) == ex::GuessRead::OverBudget);
    l = {};
    l.max_work = 3;
    CHECK(textures(textured_model({{{1, 2, 3}, {4, 5, 6}}}), t, l) == ex::GuessRead::OverBudget);
}

CM_TEST(name_guess_reader, map_props_are_counted_per_model) {
    std::vector<std::pair<uint32_t, uint32_t>> m;
    // propArray A B A, anim C, meta A, instances B (+3) and E (+0), tool D (not drawn).
    const auto b = prop_map({10, 20, 10, 0}, {30}, {{20, 3}, {50, 0}}, {10}, {40});
    CHECK(placements(b, m) == ex::GuessRead::Ok);
    CHECK(m == (std::vector<std::pair<uint32_t, uint32_t>>{{10, 3}, {20, 5}, {30, 1}, {50, 1}}));
    // No props: Ok with none. A model: NotModel.
    CHECK(placements(prop_map({}, {}, {}, {}, {}), m) == ex::GuessRead::Ok);
    CHECK(m.empty());
    CHECK(placements(textured_model({{{1}}}), m) == ex::GuessRead::NotModel);
}

CM_TEST(name_guess_reader, map_counts_past_the_data_or_the_caps_are_refused) {
    std::vector<std::pair<uint32_t, uint32_t>> m = {{1, 1}};
    CHECK(placements(prop_map({10}, {}, {}, {}, {}, /*declared_props=*/50000), m) != ex::GuessRead::Ok);
    CHECK(m.empty());
    ex::GuessReadLimits l;
    l.max_placements = 2;
    CHECK(placements(prop_map({1, 2, 3}, {}, {}, {}, {}), m, l) == ex::GuessRead::OverBudget);
    CHECK(placements(prop_map({}, {}, {{7, 3}}, {}, {}), m, l) == ex::GuessRead::OverBudget);  // its transforms
    nlohmann::json other = clue_template();
    other["fileTypes"].erase("mapc");
    CHECK(placements(prop_map({1}, {}, {}, {}, {}), m, {}, other) == ex::GuessRead::Unsupported);
}

// Every prefix of a valid file, read from a buffer whose end faults: never a read past
// the end, never a result from a cut stream.
CM_TEST(name_guess_reader, truncated_clue_streams_never_read_past_the_end) {
    const auto model = textured_model({{{300, 200}, {UINT32_MAX}, {200, 0, 100000}}});
    const auto map = prop_map({10, 20}, {30}, {{20, 3}}, {10}, {40});
    for (size_t n = 0; n < model.size(); ++n) {
        std::vector<uint32_t> t;
        const ex::GuessRead r = textures(std::vector<uint8_t>(model.begin(), model.begin() + n), t);
        CHECK_MSG(r != ex::GuessRead::Ok || t.empty(), "model prefix " + std::to_string(n));
    }
    for (size_t n = 0; n < map.size(); ++n) {
        std::vector<std::pair<uint32_t, uint32_t>> m;
        const ex::GuessRead r = placements(std::vector<uint8_t>(map.begin(), map.begin() + n), m);
        CHECK_MSG(r != ex::GuessRead::Ok || m.empty(), "map prefix " + std::to_string(n));
    }
}

CM_TEST(name_guess_reader, material_slots_keep_null_gaps_and_textureless_references) {
    castlemist::db::EntryClues e;
    const auto b = textured_model({{{7, 7}, {UINT32_MAX}, {}}, {{8}}});
    ex::read_index_clues("packfile", "MODL", b, clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Ok);
    CHECK(e.textures == std::vector<uint32_t>{7});
    CHECK_EQ(e.materials.size(), size_t{2});
    if (e.materials.size() != 2) return;
    CHECK_EQ(e.materials[0].material_file_id, 1000u);
    CHECK_EQ(e.materials[0].texture_count, 2u);
    CHECK_EQ(e.materials[1].slot, 2u);
    CHECK_EQ(e.materials[1].material_file_id, 1002u);
    CHECK_EQ(e.materials[1].texture_count, 0u);
}

/// clue_template() with what tells two materials apart: slot tokens and settings.
const nlohmann::json& material_template() {
    static const nlohmann::json t = [] {
        nlohmann::json j = clue_template();
        auto& types = j["types"];
        types["TMat"]["fields"].push_back(
            {{"name", "constants"}, {"kind", "array_ptr"}, {"element", {{"struct", "TConst"}}}});
        types["TTex"]["fields"].push_back({{"name", "token"}, {"kind", "qword"}});
        types["TConst"] = nlohmann::json::parse(
            R"({"fields": [{"name": "name", "kind": "dword"}, {"name": "value", "kind": "float4"}]})");
        return j;
    }();
    return t;
}

struct MaterialSpec {
    uint32_t shader = 0;
    std::vector<ex::ModelMaterialTexture> textures;
    std::vector<ex::ModelMaterialSetting> settings;
    uint32_t declared_settings = 0;   ///< more than there are
};

std::vector<uint8_t> dressed_model(const std::vector<MaterialSpec>& mats) {
    ModlBuilder w;
    pf_header(w, "MODL");
    const size_t c = w.begin_chunk("MODL", 1);
    const size_t root = w.zeros(16);
    w.put32(root + 4, 1);
    const size_t perm = w.zeros(20);
    w.ptr(root + 8, perm);
    w.put32(perm + 8, static_cast<uint32_t>(mats.size()));
    const size_t list = w.zeros(8 * mats.size());
    w.ptr(perm + 12, list);
    for (size_t m = 0; m < mats.size(); ++m) {
        const MaterialSpec& s = mats[m];
        const size_t mat = w.zeros(36);  // x, textures {count, ptr}, shader, settings {count, ptr}
        w.ptr(list + 8 * m, mat);
        if (s.shader) w.ptr(mat + 16, filename(w, s.shader));
        w.put32(mat + 4, static_cast<uint32_t>(s.textures.size()));
        if (!s.textures.empty()) {
            const size_t at = w.zeros(20 * s.textures.size());  // filename, flags, token
            w.ptr(mat + 8, at);
            for (size_t i = 0; i < s.textures.size(); ++i) {
                if (s.textures[i].file_id) w.ptr(at + 20 * i, filename(w, s.textures[i].file_id));
                w.put32(at + 20 * i + 12, static_cast<uint32_t>(s.textures[i].token));
                w.put32(at + 20 * i + 16, static_cast<uint32_t>(s.textures[i].token >> 32));
            }
        }
        w.put32(mat + 24, s.declared_settings ? s.declared_settings : static_cast<uint32_t>(s.settings.size()));
        if (!s.settings.empty()) {
            const size_t at = w.zeros(20 * s.settings.size());
            w.ptr(mat + 28, at);
            for (size_t i = 0; i < s.settings.size(); ++i) {
                w.put32(at + 20 * i, s.settings[i].token);
                for (size_t k = 0; k < 4; ++k) {
                    uint32_t bits = 0;
                    std::memcpy(&bits, &s.settings[i].value[k], 4);
                    w.put32(at + 20 * i + 4 + 4 * k, bits);
                }
            }
        }
    }
    w.end_chunk(c);
    return w.b;
}

// One row per different material: what is the same material, and what is not.
CM_TEST(name_guess_reader, a_material_is_its_shader_textures_and_settings_in_any_order) {
    const MaterialSpec base{500, {{11, 9001}, {12, 9002}}, {{21, {1, 0, 0, 0}}, {22, {2, 3, 4, 5}}}};
    MaterialSpec turned = base, other_shader = base, other_texture = base, other_value = base, swapped = base,
                 no_settings = base, broken = base, no_shader = base;
    std::reverse(turned.textures.begin(), turned.textures.end());
    std::reverse(turned.settings.begin(), turned.settings.end());
    turned.settings[1].value[1] = -0.0f;
    other_shader.shader = 501;
    other_texture.textures[1].file_id = 9003;
    other_value.settings[0].value[3] = 0.5f;
    std::swap(swapped.textures[0].file_id, swapped.textures[1].file_id);
    no_settings.settings.clear();
    broken.declared_settings = 100000;   // runs past the file
    no_shader.shader = 0;
    const auto bytes = dressed_model({base, turned, other_shader, other_texture, other_value, swapped, no_settings,
                                      broken, no_shader});
    GuardedBytes g(bytes);
    std::vector<ex::ModelMaterial> m;
    CHECK(ex::read_model_materials({g.data(), g.size()}, material_template(), m) == ex::GuessRead::Ok);
    CHECK_EQ(m.size(), size_t{8});   // the one without a shader is no material
    if (m.size() != 8) return;
    CHECK_EQ(m[0].shader_file_id, 500u);
    CHECK_EQ(m[0].textures.size(), size_t{2});
    CHECK_EQ(m[0].settings.size(), size_t{2});
    CHECK_EQ(m[0].settings[1].value[3], 5.0f);
    CHECK_EQ(m[0].main_texture(), 9001u);
    CHECK_EQ(m[0].look(), m[1].look());
    std::set<uint64_t> looks;
    for (size_t i = 1; i < m.size(); ++i) looks.insert(m[i].look());
    CHECK_EQ(looks.size(), size_t{7});
    CHECK_FALSE(looks.contains(0));
    CHECK(m[6].settings_read && m[6].settings.empty());
    CHECK(!m[7].settings_read && m[7].settings.empty() && m[7].textures.size() == 2);

    // What the index keeps is the whole material.
    for (const ex::ModelMaterial& x : m) {
        ex::ModelMaterial back;
        back.shader_file_id = x.shader_file_id;
        const std::vector<uint8_t> packed = ex::pack_material(x);
        CHECK(ex::unpack_material(packed, back));
        CHECK_EQ(back.look(), x.look());
        CHECK(back.settings_read == x.settings_read);
        for (size_t n = 0; n < packed.size(); ++n) CHECK_FALSE(ex::unpack_material({packed.data(), n}, back));
        CHECK(back.textures.empty() && back.settings.empty());
    }
    castlemist::db::EntryClues e;
    ex::read_index_clues("packfile", "MODL", bytes, material_template(), e);
    CHECK_EQ(e.materials.size(), size_t{8});
    if (e.materials.size() != 8) return;
    CHECK_EQ(e.materials[0].look, m[0].look());
    CHECK_EQ(e.materials[0].file_count, 2u);
    CHECK_EQ(e.materials[0].setting_count, 2);
    CHECK_EQ(e.materials[0].main_texture, 9001u);
    CHECK_EQ(e.materials[7].setting_count, -1);
}

// The builder's entry point: statuses as ClueRead, garbage as Failed, never a throw.
// An index update keeps the rows of the kinds index_clue_kinds() lists. With a new
// kIndexClueRevision, look at that list: a kind whose clues are read differently now goes, or
// gets the new number as its `since`. Then set kClueKindsSeen. Until then updates are slow.
CM_TEST(name_guess_reader, the_kinds_an_update_keeps_were_looked_at_for_this_revision) {
    CHECK(ex::kClueKindsSeen == ex::kIndexClueRevision);
    for (const castlemist::db::ClueKind& k : ex::index_clue_kinds()) {
        CHECK(k.container.empty() != k.type.empty());
        CHECK(k.container.empty() || castlemist::db::is_clue_container(k.container));
        CHECK(k.since > 0 && k.since <= std::stoi(ex::kIndexClueRevision));
    }
}

// Only the bytes and the template decide what a kept kind answers, and the ones said to need no
// template do not look at it.
CM_TEST(name_guess_reader, the_kept_kinds_that_need_no_template_answer_the_same_without_it) {
    const auto bytes = textured_model({{{5}}});   // any bytes will do
    for (const castlemist::db::ClueKind& k : ex::index_clue_kinds()) {
        if (k.uses_template) continue;
        castlemist::db::EntryClues with, without;
        const std::string type = k.type.empty() ? "packfile" : k.type;
        ex::read_index_clues(type, k.container, bytes, clue_template(), with);
        ex::read_index_clues(type, k.container, bytes, nlohmann::json::object(), without);
        CHECK(with.status == without.status);
        CHECK_EQ(with.width, without.width);
    }
}

CM_TEST(name_guess_reader, index_clue_reader_maps_statuses) {
    castlemist::db::EntryClues e;
    ex::read_index_clues("packfile", "MODL", textured_model({{{5, 4}}}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Ok);
    CHECK(e.textures == (std::vector<uint32_t>{4, 5}));
    ex::read_index_clues("packfile", "mapc", prop_map({9, 9}, {}, {}, {}, {}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Ok);
    CHECK(e.placements == (std::vector<std::pair<uint32_t, uint32_t>>{{9, 2}}));
    CHECK(e.textures.empty());
    ex::read_index_clues("packfile", "MODL", textured_model({{{5}}}), nlohmann::json::object(), e);
    CHECK(e.status == castlemist::db::ClueRead::Unsupported);
    for (const std::vector<uint8_t>& junk : {std::vector<uint8_t>{}, std::vector<uint8_t>(3, 0xFF),
                                             std::vector<uint8_t>(4096, 0xAB)}) {
        ex::read_index_clues("packfile", "MODL", junk, clue_template(), e);
        CHECK(e.status == castlemist::db::ClueRead::Failed);
        CHECK(e.textures.empty());
    }
    // A MODL's bytes are no ASND, and a type with no clues is not read at all.
    ex::read_index_clues("packfile", "ASND", textured_model({{{5}}}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Failed);
    ex::read_index_clues("packfile", "CINP", textured_model({{{5}}}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Failed);
    ex::read_index_clues("binary", "", textured_model({{{5}}}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Failed);
}

// Review R25 M2: the high word of a filename record (0x100..0xFFFF) times 0xFF00 does
// not fit an int; the decoder works in uint32_t. The last high word decodes exactly.
CM_TEST(name_guess_reader, filenames_of_the_last_high_word_decode_exactly) {
    std::vector<uint32_t> t;
    // hi 0xFFFF with lo 0x0100 and 0xFF00; and the first high word for contrast.
    const auto b = textured_model({{{0xFE000101u, 0xFE00FF01u, 1u, 0xFF00u}}});
    CHECK(textures(b, t) == ex::GuessRead::Ok);
    CHECK(t == (std::vector<uint32_t>{1u, 0xFF00u, 0xFE000101u, 0xFE00FF01u}));
}

// Review R25 L2: what the template cannot describe is Unsupported (read again when it
// changes), never Ok with no rows; a declared count with a null pointer is Malformed,
// unlike an empty array; a root field is read only inside its chunk.
CM_TEST(name_guess_reader, clue_layouts_the_template_lacks_are_unsupported) {
    std::vector<uint32_t> t = {1};
    const auto b = textured_model({{{100}}});
    for (const char* missing : {"TPerm", "TMat", "TTex", "TClueModel"}) {
        nlohmann::json tpl = clue_template();
        tpl["types"].erase(missing);
        CHECK_MSG(textures(b, t, {}, tpl) == ex::GuessRead::Unsupported, std::string("without ") + missing);
        CHECK(t.empty());
    }
    // ... but an empty array never needs its element's layout.
    nlohmann::json no_tex = clue_template();
    no_tex["types"].erase("TTex");
    CHECK(textures(textured_model({{{}}}), t, {}, no_tex) == ex::GuessRead::Ok);
    // A struct of size 0 cannot be stepped through either.
    nlohmann::json empty_tex = clue_template();
    empty_tex["types"]["TTex"]["fields"] = nlohmann::json::array();
    CHECK(textures(b, t, {}, empty_tex) == ex::GuessRead::Unsupported);

    std::vector<std::pair<uint32_t, uint32_t>> m = {{1, 1}};
    const auto map = prop_map({10}, {}, {{20, 2}}, {}, {});
    for (const char* missing : {"TProp", "TInst", "TXf", "TProps"}) {
        nlohmann::json tpl = clue_template();
        tpl["types"].erase(missing);
        CHECK_MSG(placements(map, m, {}, tpl) == ex::GuessRead::Unsupported, std::string("without ") + missing);
        CHECK(m.empty());
    }
    nlohmann::json no_xf = clue_template();
    no_xf["types"].erase("TXf");
    CHECK(placements(prop_map({10}, {}, {{20, 0}}, {}, {}), m, {}, no_xf) == ex::GuessRead::Ok);  // no transforms
    CHECK(m == (std::vector<std::pair<uint32_t, uint32_t>>{{10, 1}, {20, 1}}));
}

CM_TEST(name_guess_reader, a_count_without_its_array_is_malformed) {
    std::vector<uint32_t> t = {1};
    // One material declared, no pointer to the array.
    CHECK(textures(textured_model({{}}, /*declared_materials=*/1), t) == ex::GuessRead::Malformed);
    CHECK(t.empty());
    std::vector<std::pair<uint32_t, uint32_t>> m = {{1, 1}};
    CHECK(placements(prop_map({}, {}, {}, {}, {}, /*declared_props=*/3), m) == ex::GuessRead::Malformed);
    CHECK(m.empty());
}

CM_TEST(name_guess_reader, a_root_field_past_its_chunk_is_malformed) {
    // The MODL chunk holds only the flags; the permutations field would be read from the
    // chunk after it.
    ModlBuilder w;
    pf_header(w, "MODL");
    size_t c = w.begin_chunk("MODL", 1);
    w.u32(0);
    w.end_chunk(c);
    c = w.begin_chunk("havk", 1);
    for (int i = 0; i < 8; ++i) w.u32(1);  // a count of 1 where permutations would be
    w.end_chunk(c);
    std::vector<uint32_t> t = {1};
    CHECK(textures(w.b, t) == ex::GuessRead::Malformed);
    CHECK(t.empty());
}

// Review R25 M4: the distinct-row caps stop a read as it goes, before it gathers more.
CM_TEST(name_guess_reader, distinct_clue_rows_are_capped_while_reading) {
    ex::GuessReadLimits l;
    l.max_clue_textures = 2;
    std::vector<uint32_t> t;
    CHECK(textures(textured_model({{{5, 6, 5}, {6, 5}}}), t, l) == ex::GuessRead::Ok);  // two distinct
    CHECK(t == (std::vector<uint32_t>{5, 6}));
    CHECK(textures(textured_model({{{5, 6}, {7}}}), t, l) == ex::GuessRead::OverBudget);
    CHECK(t.empty());
    l = {};
    l.max_clue_models = 2;
    std::vector<std::pair<uint32_t, uint32_t>> m;
    CHECK(placements(prop_map({1, 2, 1}, {2}, {}, {}, {}), m, l) == ex::GuessRead::Ok);
    CHECK(placements(prop_map({1, 2}, {}, {{3, 0}}, {}, {}), m, l) == ex::GuessRead::OverBudget);
    CHECK(m.empty());
}

// ---- the catalogue's facts (read_index_clues beyond the name-guess clues)

namespace {

/// A text-pack manifest (txtm, 8-byte pointers): stringsPerFile, then languages {count,
/// ptr} of TextPackLanguage { filenames {count, ptr} }, a filename being a pointer to its
/// reference; 0 is a null filename.
std::vector<uint8_t> text_manifest(const std::vector<std::vector<uint32_t>>& languages) {
    ModlBuilder w;
    pf_header(w, "txtm");
    const size_t c = w.begin_chunk("txtm", 0);
    const size_t root = w.zeros(16);  // stringsPerFile, languages {count, ptr}
    w.put32(root, 1024);
    w.put32(root + 4, static_cast<uint32_t>(languages.size()));
    const size_t larr = w.zeros(12 * std::max<size_t>(languages.size(), 1));
    if (!languages.empty()) w.ptr(root + 8, larr);
    for (size_t l = 0; l < languages.size(); ++l) {
        const auto& files = languages[l];
        w.put32(larr + 12 * l, static_cast<uint32_t>(files.size()));
        if (files.empty()) continue;
        const size_t farr = w.zeros(8 * files.size());
        w.ptr(larr + 12 * l + 4, farr);
        for (size_t j = 0; j < files.size(); ++j)
            if (files[j]) w.ptr(farr + 8 * j, filename(w, files[j]));
    }
    w.end_chunk(c);
    return w.b;
}

} // namespace

CM_TEST(name_guess_reader, a_text_manifest_lists_its_string_tables_by_language) {
    using Files = std::vector<std::pair<uint32_t, uint32_t>>;
    const std::vector<uint8_t> txtm = text_manifest({{7001, 7002}, {}, {7101, 0, 7102}});
    bool failed = true;
    CHECK(ex::read_text_manifest_files(txtm, 100, &failed) == (Files{{7001, 0}, {7002, 0}, {7101, 2}, {7102, 2}}));
    CHECK_FALSE(failed);
    // The slot-keeping form: a null filename leaves a zero, so later blocks keep their place.
    ex::TextManifest slots;
    ex::read_text_manifest_files(txtm, 100, &failed, &slots);
    CHECK_EQ(slots.per_file, uint32_t{1024});
    CHECK_EQ(slots.files.size(), size_t{3});
    if (slots.files.size() == 3) CHECK(slots.files[2] == (std::vector<uint32_t>{7101, 0, 7102}));
    CHECK_EQ(slots.file(0, 1023), uint32_t{7001});
    CHECK_EQ(slots.file(0, 1024), uint32_t{7002});
    CHECK_EQ(slots.file(2, 1024), uint32_t{0});      // the null filename
    CHECK_EQ(slots.file(2, 2048), uint32_t{7102});
    CHECK_EQ(slots.file(2, 3072), uint32_t{0});      // past the list
    CHECK_EQ(slots.file(9, 0), uint32_t{0});         // no such language
    CHECK_EQ(ex::TextManifest{}.file(0, 0), uint32_t{0});   // nothing read: no division by zero
    ex::read_text_manifest_files(txtm, 4, &failed, &slots);  // a failed read leaves it empty
    CHECK(slots.files.empty());
    // Five filename slots (the null one counts): a budget of five reads them, four fails.
    CHECK_EQ(ex::read_text_manifest_files(txtm, 5).size(), size_t{4});
    CHECK(ex::read_text_manifest_files(txtm, 4, &failed).empty());
    CHECK(failed);
    // Not a manifest, or cut short: nothing, or only what is whole.
    CHECK(ex::read_text_manifest_files(textured_model({{{7001}}}), 100).empty());
    CHECK(ex::read_text_manifest_files({}, 100).empty());
    std::vector<uint8_t> cut = txtm;
    cut.resize(cut.size() / 2);
    CHECK(ex::read_text_manifest_files(cut, 100).size() < 4);

    // The index stores them as links tagged 1 + language; an empty manifest fails.
    castlemist::db::EntryClues c;
    ex::read_index_clues("packfile", "txtm", txtm, nlohmann::json::object(), c);
    CHECK(c.status == castlemist::db::ClueRead::Ok);
    CHECK_EQ(c.links.size(), size_t{4});
    CHECK(c.links[2].file_id == 7101 && c.links[2].tag == 3);
    ex::read_index_clues("packfile", "txtm", text_manifest({{}, {}}), nlohmann::json::object(), c);
    CHECK(c.status == castlemist::db::ClueRead::Failed);
    CHECK(c.links.empty());
}

namespace {

/// Offsets in text_manifest()'s layout (12-byte packfile header, 16-byte chunk header):
/// the root, the languages array (12 bytes a language), and language @p l's array_ptr.
constexpr size_t kTxtmRoot = 12 + 16;
constexpr size_t kTxtmLanguages = kTxtmRoot + 16;
constexpr size_t txtm_language(size_t l) { return kTxtmLanguages + 12 * l; }

void put_ptr(std::vector<uint8_t>& b, size_t at, int64_t rel) {
    for (int i = 0; i < 8; ++i) b[at + i] = static_cast<uint8_t>(static_cast<uint64_t>(rel) >> (8 * i));
}
int64_t get_ptr(const std::vector<uint8_t>& b, size_t at) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v |= static_cast<uint64_t>(b[at + i]) << (8 * i);
    return static_cast<int64_t>(v);
}
void put_u32(std::vector<uint8_t>& b, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
}

} // namespace

// Every array a manifest names lies inside its chunk, and the slots walked share one
// budget: languages that point at one array cannot multiply the work.
CM_TEST(name_guess_reader, a_text_manifest_is_read_inside_its_chunk_and_budget) {
    using Files = std::vector<std::pair<uint32_t, uint32_t>>;
    bool failed = false;
    // Six languages sharing language 0's array of 3 slots: 18 slots walked.
    std::vector<uint8_t> shared = text_manifest({{7001, 0, 7002}, {}, {}, {}, {}, {}});
    const int64_t first = static_cast<int64_t>(txtm_language(0) + 4) + get_ptr(shared, txtm_language(0) + 4);
    for (size_t l = 1; l < 6; ++l) {
        put_u32(shared, txtm_language(l), 3);
        put_ptr(shared, txtm_language(l) + 4, first - static_cast<int64_t>(txtm_language(l) + 4));
    }
    CHECK_EQ(ex::read_text_manifest_files(shared, 18, &failed).size(), size_t{12});
    CHECK_FALSE(failed);
    CHECK(ex::read_text_manifest_files(shared, 17, &failed).empty());
    CHECK(failed);

    const std::vector<uint8_t> good = text_manifest({{7001, 7002}, {7101}});
    CHECK(ex::read_text_manifest_files(good, 100) == (Files{{7001, 0}, {7002, 0}, {7101, 1}}));
    // A count with a null pointer.
    std::vector<uint8_t> b = good;
    put_ptr(b, txtm_language(1) + 4, 0);
    CHECK(ex::read_text_manifest_files(b, 100, &failed).empty());
    CHECK(failed);
    // A count the chunk cannot hold, though the payload goes on past the chunk.
    b = good;
    put_u32(b, txtm_language(0), 64);
    b.resize(b.size() + 64 * 8 + 64, 0);
    CHECK(ex::read_text_manifest_files(b, 100, &failed).empty());
    CHECK(failed);
    // An array that starts outside the chunk: before it, or in bytes after its end.
    b = good;
    put_ptr(b, txtm_language(0) + 4, -static_cast<int64_t>(txtm_language(0)));
    CHECK(ex::read_text_manifest_files(b, 100, &failed).empty());
    b = good;
    b.resize(b.size() + 32, 0);
    put_ptr(b, txtm_language(0) + 4, static_cast<int64_t>(good.size() + 8) - static_cast<int64_t>(txtm_language(0) + 4));
    CHECK(ex::read_text_manifest_files(b, 100, &failed).empty());
    CHECK(failed);
    // A filename pointing outside the chunk is skipped, the rest still read.
    b = good;
    const size_t slot0 = static_cast<size_t>(static_cast<int64_t>(txtm_language(0) + 4) + get_ptr(b, txtm_language(0) + 4));
    put_ptr(b, slot0, 1 << 20);
    CHECK(ex::read_text_manifest_files(b, 100, &failed) == (Files{{7002, 0}, {7101, 1}}));
    CHECK_FALSE(failed);
    // Pointers whose delta would overflow the address arithmetic: refused, in the
    // languages array, a filename array and a filename.
    for (int64_t wild : {INT64_MAX, INT64_MIN, INT64_MAX - 3, INT64_MIN + 1}) {
        b = good;
        put_ptr(b, kTxtmRoot + 8, wild);
        CHECK(ex::read_text_manifest_files(b, 100, &failed).empty());
        CHECK(failed);
        b = good;
        put_ptr(b, txtm_language(1) + 4, wild);
        CHECK(ex::read_text_manifest_files(b, 100, &failed).empty());
        CHECK(failed);
        b = good;
        put_ptr(b, slot0, wild);
        CHECK(ex::read_text_manifest_files(b, 100, &failed) == (Files{{7002, 0}, {7101, 1}}));
        CHECK_FALSE(failed);
    }
    // More languages than GameLanguage could ever have.
    std::vector<std::vector<uint32_t>> many(ex::kMaxTextPackLanguages + 1);
    many[0] = {7001};
    CHECK(ex::read_text_manifest_files(text_manifest(many), 100, &failed).empty());
    CHECK(failed);
    // The clue reader reports each failure as Failed, with no links.
    castlemist::db::EntryClues c;
    ex::read_index_clues("packfile", "txtm", shared, nlohmann::json::object(), c);
    CHECK(c.status == castlemist::db::ClueRead::Ok);
    ex::read_index_clues("packfile", "txtm", text_manifest(many), nlohmann::json::object(), c);
    CHECK(c.status == castlemist::db::ClueRead::Failed);
    CHECK(c.links.empty());
}

namespace {

/// An AFNT packfile: one chunk of @p words 16-bit words (the reference scan's input),
/// then @p after more words past the chunk's declared end.
std::vector<uint8_t> font_table(const std::vector<uint16_t>& words, const std::vector<uint16_t>& after = {}) {
    std::vector<uint8_t> b = {'P', 'F', 4, 0, 0, 0, 12, 0, 'A', 'F', 'N', 'T'};
    const uint32_t size = static_cast<uint32_t>(8 + 2 * words.size());
    for (uint8_t x : {'F', 'O', 'N', 'T'}) b.push_back(x);
    for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(size >> (8 * i)));
    b.resize(b.size() + 8, 0);  // version, header size, descriptor offset
    for (const auto* list : {&words, &after})
        for (uint16_t w : *list) {
            b.push_back(static_cast<uint8_t>(w));
            b.push_back(static_cast<uint8_t>(w >> 8));
        }
    return b;
}

/// The words of the reference to @p file_id (GuessReader::filename_at()'s inverse).
std::vector<uint16_t> font_ref(uint32_t file_id) {
    const uint32_t v = file_id + 0xFF00FFu;
    return {static_cast<uint16_t>(v % 0xFF00u), static_cast<uint16_t>(v / 0xFF00u), 0};
}

} // namespace

CM_TEST(name_guess_reader, font_links_of_a_real_table_are_its_slots_only) {
    // A table in the AFNT layout: 2 fonts of 68 bytes, each with a style key whose
    // bytes read as a file reference (as twelve fonts of the real table do) and one
    // or two slots that name a file.
    std::vector<uint8_t> b = {'P', 'F', 1, 0, 0, 0, 12, 0, 'A', 'F', 'N', 'T', 'A', 'F', 'N', 'T'};
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) b.push_back(static_cast<uint8_t>(v >> (8 * i)));
    };
    auto set32 = [&](size_t at, uint32_t v) {
        for (int i = 0; i < 4; ++i) b[at + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    const size_t size_at = b.size();
    put32(0);
    b.insert(b.end(), {0, 0, 16, 0});  // version 0, header size 16
    put32(0);
    put32(2);  // fonts
    put32(4);  // the array follows this field
    const size_t fonts = b.size();
    b.resize(fonts + 2 * 68, 0);
    for (size_t f = 0; f < 2; ++f) {
        const std::vector<uint16_t> key = font_ref(7777);  // looks like a reference, is not a slot
        for (size_t k = 0; k < 3; ++k) {
            b[fonts + f * 68 + 4 + k * 2] = static_cast<uint8_t>(key[k]);
            b[fonts + f * 68 + 5 + k * 2] = static_cast<uint8_t>(key[k] >> 8);
        }
    }
    auto name = [&](size_t font, size_t slot, uint32_t file_id) {
        const size_t field = fonts + font * 68 + 16 + slot * 4;
        set32(field, static_cast<uint32_t>(b.size() - field));
        for (uint16_t w : font_ref(file_id)) {
            b.push_back(static_cast<uint8_t>(w));
            b.push_back(static_cast<uint8_t>(w >> 8));
        }
    };
    name(0, 0, 9002);
    name(0, 10, 9001);
    name(1, 0, 9002);
    set32(size_at, static_cast<uint32_t>(b.size() - size_at - 4));
    bool failed = true;
    CHECK(ex::read_font_links(b, 100, &failed) == (std::vector<uint32_t>{9001, 9002}));
    CHECK_FALSE(failed);
    // More files than a clue holds: Failed, as the scan.
    CHECK(ex::read_font_links(b, 1, &failed).empty());
    CHECK(failed);
}

CM_TEST(name_guess_reader, font_links_are_scanned_in_chunks_with_a_bounded_set) {
    std::vector<uint16_t> words;
    for (uint32_t f : {9002u, 9001u, 9002u, 9003u, 9001u}) {
        const auto r = font_ref(f);
        words.insert(words.end(), r.begin(), r.end());
        words.push_back(7);
    }
    bool failed = true;
    CHECK(ex::read_font_links(font_table(words), 100, &failed) == (std::vector<uint32_t>{9001, 9002, 9003}));
    CHECK_FALSE(failed);
    // A reference after the chunk's declared end is not the table's.
    CHECK(ex::read_font_links(font_table(words, font_ref(9500)), 100) == (std::vector<uint32_t>{9001, 9002, 9003}));
    // One reference repeated a hundred thousand times is one link.
    std::vector<uint16_t> repeated;
    for (int i = 0; i < 100000; ++i) {
        const auto r = font_ref(9001);
        repeated.insert(repeated.end(), r.begin(), r.end());
    }
    CHECK(ex::read_font_links(font_table(repeated), 100, &failed) == (std::vector<uint32_t>{9001}));
    CHECK_FALSE(failed);
    // More distinct ones than a clue holds: Failed, and nothing kept.
    CHECK(ex::read_font_links(font_table(words), 2, &failed).empty());
    CHECK(failed);
    // More words than any font table: Failed before the scan ends.
    CHECK(ex::read_font_links(font_table(std::vector<uint16_t>(ex::kMaxFontScanWords + 8, 1)), 100, &failed).empty());
    CHECK(failed);
    // A reference counts its three words: one repeated past a third of the cap fails.
    std::vector<uint16_t> refs;
    refs.reserve(ex::kMaxFontScanWords + 3);
    while (refs.size() <= ex::kMaxFontScanWords) {
        const auto r = font_ref(9001);
        refs.insert(refs.end(), r.begin(), r.end());
    }
    CHECK(ex::read_font_links(font_table(refs), 100, &failed).empty());
    CHECK(failed);
    refs.resize(ex::kMaxFontScanWords - ex::kMaxFontScanWords % 3);
    CHECK(ex::read_font_links(font_table(refs), 100, &failed) == (std::vector<uint32_t>{9001}));
    CHECK_FALSE(failed);
    // The budget is whole words of chunk data, lookahead included: exactly the cap
    // passes (a reference in its last three words found), one word more fails, also
    // when the words past the cap only look like the start of a reference.
    std::vector<uint16_t> exact(ex::kMaxFontScanWords, 1);
    const auto last = font_ref(9002);
    std::copy(last.begin(), last.end(), exact.end() - 3);
    CHECK(ex::read_font_links(font_table(exact), 100, &failed) == (std::vector<uint32_t>{9002}));
    CHECK_FALSE(failed);
    exact.insert(exact.begin(), 1);
    CHECK(ex::read_font_links(font_table(exact), 100, &failed).empty());
    CHECK(failed);
    std::vector<uint16_t> looks(ex::kMaxFontScanWords - 1, 1);
    for (uint16_t w : {uint16_t(0x200), uint16_t(0x200)}) looks.push_back(w);  // cap + 1, third word missing
    CHECK(ex::read_font_links(font_table(looks), 100, &failed).empty());
    CHECK(failed);
    looks.pop_back();
    CHECK(ex::read_font_links(font_table(looks), 100, &failed).empty());
    CHECK_FALSE(failed);
    // The cap is over all chunks together: split in two, the same holds.
    auto two_chunks = [](size_t first, size_t second) {
        std::vector<uint8_t> t = font_table(std::vector<uint16_t>(first, 1));
        const std::vector<uint8_t> more = font_table(std::vector<uint16_t>(second, 1));
        t.insert(t.end(), more.begin() + 12, more.end());
        return t;
    };
    const size_t half = ex::kMaxFontScanWords / 2;
    CHECK(ex::read_font_links(two_chunks(half, ex::kMaxFontScanWords - half), 100, &failed).empty());
    CHECK_FALSE(failed);
    CHECK(ex::read_font_links(two_chunks(half, ex::kMaxFontScanWords - half + 1), 100, &failed).empty());
    CHECK(failed);
    // More chunks than the walk takes: Failed, not the links of the first ones.
    std::vector<uint8_t> chunky = {'P', 'F', 4, 0, 0, 0, 12, 0, 'A', 'F', 'N', 'T'};
    for (size_t c = 0; c <= ex::kMaxFontChunks; ++c) {
        std::vector<uint16_t> one = font_ref(9001);
        one.push_back(7);
        const std::vector<uint8_t> t = font_table(one);
        chunky.insert(chunky.end(), t.begin() + 12, t.end());
    }
    CHECK(ex::read_font_links(chunky, 100, &failed).empty());
    CHECK(failed);
    chunky.resize(12 + (chunky.size() - 12) / (ex::kMaxFontChunks + 1) * ex::kMaxFontChunks);
    CHECK(ex::read_font_links(chunky, 100, &failed) == (std::vector<uint32_t>{9001}));
    CHECK_FALSE(failed);
    // Not an AFNT, or no chunk at all.
    CHECK(ex::read_font_links(text_manifest({{7001}}), 100, &failed).empty());
    CHECK(failed);
    const std::vector<uint8_t> bare = {'P', 'F', 4, 0, 0, 0, 12, 0, 'A', 'F', 'N', 'T'};
    CHECK(ex::read_font_links(bare, 100, &failed).empty());
    CHECK_FALSE(failed);  // a table without chunks references nothing
    // The clue reader passes the failure on.
    castlemist::db::EntryClues c;
    ex::read_index_clues("packfile", "AFNT", font_table(words), nlohmann::json::object(), c);
    CHECK(c.status == castlemist::db::ClueRead::Ok);
    CHECK_EQ(c.links.size(), size_t{3});
    std::vector<uint16_t> many;
    for (uint32_t f = 0; f < castlemist::db::kMaxClueLinks + 1000; ++f) {  // some encode no reference
        const auto r = font_ref(10000 + f);
        many.insert(many.end(), r.begin(), r.end());
    }
    ex::read_index_clues("packfile", "AFNT", font_table(many), nlohmann::json::object(), c);
    CHECK(c.status == castlemist::db::ClueRead::Failed);
    CHECK(c.links.empty());
}

// A mesh count is not a mesh: a GEOM whose mesh array is null or cut has no meshes.
CM_TEST(name_guess_reader, model_parts_need_a_readable_mesh) {
    ex::ModelParts p;
    const std::vector<uint8_t> good = ModlBuilder::build(tombstone());
    CHECK(ex::read_model_parts(good, mini_template(), p) == ex::GuessRead::Ok);
    CHECK(p.meshes);
    // The mesh array pointer nulled, the count left at two.
    ModlBuilder w;
    w.b = good;
    const size_t geom_root = 12 + 20 + 16;  // header, the 20-byte MODL chunk, GEOM's chunk header
    w.put64(geom_root + 4, 0);
    CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
    CHECK_FALSE(p.meshes);
    CHECK_EQ(p.kind().find('g'), std::string::npos);
    // A count whose pointer array would run past the data.
    ModelSpec m = tombstone();
    m.declared_meshes = 1000;
    CHECK(ex::read_model_parts(ModlBuilder::build(m), mini_template(), p) == ex::GuessRead::Ok);
    CHECK_FALSE(p.meshes);
    // Each mesh pointer aimed at the last 4 bytes: set, inside the data, but no record.
    w.b = good;
    const size_t meshes = static_cast<size_t>(static_cast<int64_t>(geom_root + 4) + get_ptr(good, geom_root + 4));
    for (size_t i = 0; i < 2; ++i) w.ptr(meshes + 8 * i, good.size() - 4);
    CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
    CHECK_FALSE(p.meshes);
    // A null slot contributes nothing; the other mesh still counts.
    w.b = good;
    w.put64(meshes, 0);
    CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
    CHECK(p.meshes);
    w.put64(meshes + 8, 0);
    CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
    CHECK_FALSE(p.meshes);
}

// Each mesh record is read on its own, as the preview extractor skips a bad mesh and
// keeps going: a bad record first, between or last leaves the whole ones counted, and
// the bound one is found past a bad one.
CM_TEST(name_guess_reader, model_parts_skip_a_bad_mesh_record) {
    ModelSpec m;
    m.meshes = {mesh("one", "", 0, 1), mesh("two", "", 0, 1), mesh("three", "", 0, 1)};
    const std::vector<uint8_t> good = ModlBuilder::build(m);
    const size_t geom_root = 12 + 20 + 16;  // header, the 20-byte MODL chunk, GEOM's chunk header
    const size_t slots = static_cast<size_t>(static_cast<int64_t>(geom_root + 4) + get_ptr(good, geom_root + 4));
    auto record = [&](size_t i) {
        return static_cast<size_t>(static_cast<int64_t>(slots + 8 * i) + get_ptr(good, slots + 8 * i));
    };
    const size_t kBindings = 68;  // TMesh.boneBindings' count (name_guess_fixture.h)
    ex::ModelParts p;
    CHECK(ex::read_model_parts(good, mini_template(), p) == ex::GuessRead::Ok);
    CHECK(p.meshes);
    CHECK_FALSE(p.bound);
    for (size_t bad = 0; bad < 3; ++bad) {
        // A record cut by the payload's end, and a pointer past it: skipped, either way.
        for (size_t target : {good.size() - 4, good.size() + 64}) {
            ModlBuilder w;
            w.b = good;
            w.ptr(slots + 8 * bad, target);
            CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
            CHECK_MSG(p.meshes, "bad record " + std::to_string(bad));
            CHECK_FALSE(p.bound);
            // The last whole record bound: found past the bad one.
            const size_t bound = bad == 2 ? 1 : 2;
            w.put32(record(bound) + kBindings, 2);
            CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
            CHECK_MSG(p.meshes && p.bound, "bound after bad record " + std::to_string(bad));
        }
    }
    // Every record bad: no meshes.
    ModlBuilder w;
    w.b = good;
    for (size_t i = 0; i < 3; ++i) w.ptr(slots + 8 * i, good.size() - 4);
    CHECK(ex::read_model_parts(w.b, mini_template(), p) == ex::GuessRead::Ok);
    CHECK_FALSE(p.meshes);
    CHECK_FALSE(p.bound);
}

CM_TEST(name_guess_reader, model_parts_spell_their_kind) {
    ex::ModelParts p;
    CHECK_EQ(p.kind(), std::string("-"));
    p.meshes = p.animations = p.materials = true;
    CHECK_EQ(p.kind(), std::string("gam"));
    p.bound = p.own_clip = p.fallbacks = p.granny = true;
    p.rig_file_id = 123;
    CHECK_EQ(p.kind(), std::string("gbacfrxm"));
    p.skeleton = true;
    CHECK_EQ(p.kind(), std::string("gbacfrsm"));  // the order db::EntryClues::kind documents
}

CM_TEST(name_guess_reader, the_index_keeps_the_artists_words_and_no_other_guess) {
    castlemist::db::EntryClues e;
    ex::read_index_clues("packfile", "MODL", ModlBuilder::build(tombstone()), mini_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Ok);
    CHECK_EQ(e.kind.substr(0, e.kind.find(' ')), std::string("gs"));
    CHECK_EQ(e.kind.substr(e.kind.find(' ') + 1), std::string("tombstone"));
    // No label: the shape would be a guess, but it is not a word to search for.
    ModelSpec m = tombstone();
    m.meshes = {mesh("polysurface", "", 0, 60)};
    ex::read_index_clues("packfile", "MODL", ModlBuilder::build(m), mini_template(), e);
    CHECK_EQ(e.kind, std::string("gs"));
    // The parts stay, and the words go, when they do not fit.
    m.meshes = {mesh("a_shield_door_with_teeth_whiskers_and_a_very_long_lantern_on_a_barrel_of_sandstone_bricks_brokentree", "", 0, 60)};
    ex::read_index_clues("packfile", "MODL", ModlBuilder::build(m), mini_template(), e);
    CHECK(e.kind.size() <= castlemist::db::kMaxClueKindBytes);
    CHECK_EQ(e.kind.substr(0, 2), std::string("gs"));
}

CM_TEST(name_guess_reader, model_parts_distinguish_zeropose_from_own_clips_and_index_the_rig) {
    namespace db = castlemist::db;
    const auto anim = nlohmann::json::parse(R"({
      "TRoot": {"fields": [
        {"name": "bank", "kind": "ptr", "target": {"struct": "TBank"}},
        {"name": "anim", "kind": "struct", "type": "TGranny"}]},
      "TBank": {"fields": [
        {"name": "animations", "kind": "ptr_array_ptr", "element": {"struct": "TClip"}},
        {"name": "fallbacks", "kind": "array_ptr", "element": "token64"},
        {"name": "imports", "kind": "array_ptr", "element": "dword"}]},
      "TClip": {"fields": [{"name": "token", "kind": "token64"}]},
      "TGranny": {"fields": [{"name": "animation", "kind": "array_ptr", "element": "byte"}]}
    })");
    auto tpl = mini_template();
    tpl["chunks"]["ANIM"]["25"] = "TRoot";
    tpl["types"].update(anim);

    ModelSpec m;
    m.meshes = {mesh("body", "", 0, 1)};
    m.skel = true;
    m.external_rig = 48971;
    ModlBuilder w;
    w.b = ModlBuilder::build(m);
    const size_t chunk = w.begin_chunk("ANIM", 25);
    const size_t root = w.zeros(20);
    const size_t bank = w.zeros(36);
    w.ptr(root, bank);
    const size_t clips = w.zeros(16);
    w.put32(bank, 1);
    w.ptr(bank + 4, clips);
    const size_t rest = w.zeros(8);
    w.put64(rest, 0x2cdf07c8baULL);
    w.ptr(clips, rest);
    const size_t walk = w.zeros(8);
    w.put64(walk, 0x80000029dd5604f7ULL);
    w.ptr(clips + 8, walk);
    w.end_chunk(chunk);

    db::EntryClues clues;
    ex::read_index_clues("packfile", "MODL", w.b, tpl, clues);
    CHECK(clues.status == db::ClueRead::Ok);
    CHECK_EQ(clues.kind, std::string("gax"));
    const std::vector<db::ClueLink> links{{m.external_rig, db::kModelRigLinkTag}};
    CHECK(clues.links == links);

    w.put32(bank, 2);
    ex::read_index_clues("packfile", "MODL", w.b, tpl, clues);
    CHECK_EQ(clues.kind, std::string("gacx"));

    // Fallback and imported tokens alone do not count as own clips.
    w.put32(bank, 0);
    w.put32(bank + 12, 1);
    w.ptr(bank + 16, rest);
    w.put32(bank + 24, 1);
    w.ptr(bank + 28, walk);
    ex::read_index_clues("packfile", "MODL", w.b, tpl, clues);
    CHECK_EQ(clues.kind, std::string("gaifx"));

    w.put64(root, 0);
    w.put32(root + 8, 8);
    w.ptr(root + 12, walk);
    ex::read_index_clues("packfile", "MODL", w.b, tpl, clues);
    CHECK_EQ(clues.kind, std::string("grx"));
}
