/// @file
/// @brief The bounded MODL reader behind name guesses (name_guess.h, review R23 H1),
///        data-free: synthetic packfiles (name_guess_fixture.h) read from buffers
///        whose end touches a no-access page, so any read past the data faults.

#include "test_framework.h"

#include "name_guess_fixture.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/extract/name_guess.h"

#include <cstdint>
#include <cstring>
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
          {"name": "textures", "kind": "array_ptr", "element": {"struct": "TTex"}}]},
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
            const size_t mat = w.zeros(16);  // x, textures {count, ptr}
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

// The builder's entry point: statuses as ClueRead, garbage as Failed, never a throw.
CM_TEST(name_guess_reader, index_clue_reader_maps_statuses) {
    castlemist::db::EntryClues e;
    ex::read_index_clues("MODL", textured_model({{{5, 4}}}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Ok);
    CHECK(e.textures == (std::vector<uint32_t>{4, 5}));
    ex::read_index_clues("mapc", prop_map({9, 9}, {}, {}, {}, {}), clue_template(), e);
    CHECK(e.status == castlemist::db::ClueRead::Ok);
    CHECK(e.placements == (std::vector<std::pair<uint32_t, uint32_t>>{{9, 2}}));
    CHECK(e.textures.empty());
    ex::read_index_clues("MODL", textured_model({{{5}}}), nlohmann::json::object(), e);
    CHECK(e.status == castlemist::db::ClueRead::Unsupported);
    for (const std::vector<uint8_t>& junk : {std::vector<uint8_t>{}, std::vector<uint8_t>(3, 0xFF),
                                             std::vector<uint8_t>(4096, 0xAB)}) {
        ex::read_index_clues("MODL", junk, clue_template(), e);
        CHECK(e.status == castlemist::db::ClueRead::Failed);
        CHECK(e.textures.empty());
    }
    ex::read_index_clues("ASND", textured_model({{{5}}}), clue_template(), e);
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
