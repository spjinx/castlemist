/// @file
/// @brief Fingerprints of models and the search for similar ones (extract/model_similar.h)
///        on made-up meshes: data-free. The reader gets packfiles from buffers whose end
///        touches a no-access page, so any read past the data faults.

#include "test_framework.h"

#include "name_guess_fixture.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/extract/model_similar.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>

namespace ex = castlemist::extract;
using castlemist::test_guess::GuardedBytes;
using castlemist::test_guess::ModlBuilder;
using ex::ModelPrint;
using ex::ModelPrints;
using ex::SimilarKind;

namespace {

struct Mesh {
    std::vector<float> xyz;
    std::vector<uint16_t> idx;
    size_t vertices() const { return xyz.size() / 3; }
};

/// A round body of @p rings x @p sides quads whose radius goes up and down by @p seed.
Mesh body(int seed, int rings = 12, int sides = 16, float size = 10) {
    Mesh m;
    for (int r = 0; r <= rings; ++r)
        for (int s = 0; s < sides; ++s) {
            const float t = static_cast<float>(r) / static_cast<float>(rings);
            const float a = static_cast<float>(s) / static_cast<float>(sides) * 6.2831853f;
            const float w = size * (0.6f + 0.3f * std::sin(t * static_cast<float>(3 + seed) + static_cast<float>(seed)) +
                                    0.1f * std::cos(a * static_cast<float>(1 + seed % 3)));
            m.xyz.insert(m.xyz.end(), {w * std::cos(a), w * std::sin(a), size * 3 * t});
        }
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < sides; ++s) {
            const auto v = [&](int rr, int ss) { return static_cast<uint16_t>(rr * sides + ss % sides); };
            for (uint16_t i : {v(r, s), v(r, s + 1), v(r + 1, s), v(r + 1, s), v(r, s + 1), v(r + 1, s + 1)}) m.idx.push_back(i);
        }
    return m;
}

/// The eight corners and twelve faces of a box.
Mesh box(float x, float y, float z) {
    Mesh m;
    for (int i = 0; i < 8; ++i) m.xyz.insert(m.xyz.end(), {i & 1 ? x : 0, i & 2 ? y : 0, i & 4 ? z : 0});
    m.idx = {0, 1, 2, 1, 3, 2, 4, 6, 5, 5, 6, 7, 0, 4, 1, 1, 4, 5, 2, 3, 6, 3, 7, 6, 0, 2, 4, 2, 6, 4, 1, 5, 3, 3, 5, 7};
    return m;
}

Mesh moved(Mesh m, float x, float y, float z) {
    for (size_t i = 0; i < m.xyz.size(); i += 3) {
        m.xyz[i] += x;
        m.xyz[i + 1] += y;
        m.xyz[i + 2] += z;
    }
    return m;
}

ModelPrint print_of(const std::vector<Mesh>& meshes, const std::vector<std::string>& bones = {}) {
    std::vector<ex::MeshBytes> in;
    for (const Mesh& m : meshes)
        in.push_back({reinterpret_cast<const uint8_t*>(m.xyz.data()), 12, static_cast<uint32_t>(m.vertices()),
                      reinterpret_cast<const uint8_t*>(m.idx.data()), static_cast<uint32_t>(m.idx.size() / 3)});
    return ex::make_model_print(in, bones);
}

/// What model 2 is to model 1, or nothing.
std::optional<ex::SimilarModel> compare(const ModelPrint& a, const ModelPrint& b, uint32_t rig_a = 0, uint32_t rig_b = 0) {
    ModelPrints p;
    p.add(1, a, rig_a);
    p.add(2, b, rig_b);
    const auto v = p.find(1);
    if (v.empty()) return std::nullopt;
    return v.front();
}
bool is(const std::optional<ex::SimilarModel>& m, SimilarKind k) { return m && m->base_id == 2 && m->kind == k; }

} // namespace

CM_TEST(model_similar, the_order_of_vertices_and_triangles_does_not_matter) {
    const Mesh m = body(1);
    Mesh other;   // every triangle with vertices of its own, last one first
    for (size_t t = m.idx.size() / 3; t-- > 0;)
        for (size_t k : {1u, 2u, 0u}) {
            const size_t v = m.idx[t * 3 + k];
            other.idx.push_back(static_cast<uint16_t>(other.vertices()));
            other.xyz.insert(other.xyz.end(), {m.xyz[v * 3], m.xyz[v * 3 + 1], m.xyz[v * 3 + 2]});
        }
    const ModelPrint a = print_of({m}), b = print_of({other});
    CHECK_EQ(a.meshes.size(), size_t{1});
    CHECK_EQ(a.meshes[0].triangles, static_cast<uint32_t>(m.idx.size() / 3));
    CHECK(a.meshes == b.meshes);
    CHECK(a.points == b.points);
    CHECK(is(compare(a, b), SimilarKind::SameMesh));
    // Two meshes in the other order are the same model too.
    CHECK(is(compare(print_of({m, body(2)}), print_of({body(2), m})), SimilarKind::SameMesh));
}

CM_TEST(model_similar, float_noise_does_not_make_another_model) {
    const Mesh m = body(1);
    Mesh noisy = m;
    std::mt19937 rng(7);
    for (float& f : noisy.xyz) f += (static_cast<float>(rng() % 2001) - 1000.0f) * 1e-6f;
    CHECK(is(compare(print_of({m}), print_of({noisy})), SimilarKind::SameMesh));
}

CM_TEST(model_similar, a_small_change_is_nearly_the_same) {
    const Mesh m = body(1);
    Mesh dented = m;
    for (size_t i = 60; i < 75; ++i) dented.xyz[i] += 1.5f;   // five vertices
    const auto v = compare(print_of({m}), print_of({dented}));
    CHECK(is(v, SimilarKind::NearlySame));
    CHECK(v && v->points >= 0.6f && v->points < 1.0f);
    CHECK(v && v->shared_meshes == 0);
}

CM_TEST(model_similar, a_moved_model_is_still_found) {
    const auto v = compare(print_of({body(1)}), print_of({moved(body(1), 512.3f, -88.7f, 40.1f)}));
    CHECK(v && v->kind <= SimilarKind::NearlySame);
}

CM_TEST(model_similar, different_models_are_not_similar) {
    CHECK_FALSE(compare(print_of({body(1)}), print_of({body(4)})));
    CHECK_FALSE(compare(print_of({body(1)}), print_of({body(1, 12, 16, 30)})));   // three times as large
    CHECK(ModelPrints().find(1).empty());
}

CM_TEST(model_similar, shared_meshes_are_counted_and_small_boxes_are_not_enough) {
    const Mesh hilt = body(2, 8, 12);
    auto v = compare(print_of({hilt, body(1)}), print_of({hilt, body(4), body(5)}));
    CHECK(is(v, SimilarKind::SharesMeshes));
    CHECK(v && v->shared_meshes == 1 && v->meshes == 3);
    CHECK(v && ex::similar_text(*v) == "Shares 1 of 3 meshes");
    // A twelve-triangle box is in thousands of models.
    CHECK_FALSE(compare(print_of({box(1, 1, 1), body(1)}), print_of({box(1, 1, 1), body(4)})));
    // A mesh one model has twice and the other once is one mesh in common.
    v = compare(print_of({hilt, hilt}), print_of({hilt, body(4)}));
    CHECK(v && v->shared_meshes == 1);
}

CM_TEST(model_similar, the_same_skeleton_alone_is_the_last_kind) {
    const std::vector<std::string> bones = {"Root", "Spine", "Head", "Tail"};
    const std::vector<std::string> shuffled = {"tail", "root", "HEAD", "spine"};
    CHECK(is(compare(print_of({body(1)}, bones), print_of({body(4)}, shuffled)), SimilarKind::SameSkeleton));
    CHECK_FALSE(compare(print_of({body(1)}, bones), print_of({body(4)}, {"Root", "Spine", "Head", "Horn"})));
    CHECK_FALSE(compare(print_of({body(1)}, {"root"}), print_of({body(4)}, {"root"})));   // nearly every prop has that one
    // The skeleton in another file: both name it, or one is it.
    CHECK(is(compare(print_of({body(1)}), print_of({body(4)}), 77, 77), SimilarKind::SameSkeleton));
    CHECK(is(compare(print_of({body(1)}), print_of({body(4)}), 2, 0), SimilarKind::SameSkeleton));
    CHECK(is(compare(print_of({body(1)}), print_of({body(4)}), 0, 1), SimilarKind::SameSkeleton));
    CHECK_FALSE(compare(print_of({body(1)}), print_of({body(4)}), 77, 78));
}

CM_TEST(model_similar, the_closest_come_first_whatever_order_they_were_added_in) {
    Mesh dented = body(1);
    for (size_t i = 60; i < 75; ++i) dented.xyz[i] += 1.5f;
    ModelPrints p;
    p.add(40, print_of({body(1), body(6)}), 0);
    p.add(10, print_of({body(1)}), 0);
    p.add(30, print_of({dented}), 0);
    p.add(20, print_of({body(1)}), 0);
    p.add(50, print_of({body(4)}), 0);
    CHECK_EQ(p.size(), size_t{5});
    CHECK_EQ(p.meshes_of(40), 2u);
    CHECK_EQ(p.meshes_of(41), 0u);
    const auto v = p.find(10);
    CHECK_EQ(v.size(), size_t{3});
    if (v.size() == 3) {
        CHECK(v[0].base_id == 20 && v[0].kind == SimilarKind::SameMesh);
        CHECK(v[1].base_id == 40 && v[1].kind == SimilarKind::SharesMeshes);
        CHECK(v[2].base_id == 30 && v[2].kind == SimilarKind::NearlySame);
    }
}

CM_TEST(model_similar, degenerate_meshes_are_left_out) {
    Mesh bad = body(1);
    bad.idx = {0, 1, 60000};              // names a missing vertex
    CHECK(print_of({bad}).meshes.empty());
    Mesh flat = body(1);
    for (float& f : flat.xyz) f = 5;      // no size, no surface
    CHECK(print_of({flat}).meshes.empty());
    // Neither do a speck, or points that are no numbers: they are not all one shape.
    Mesh speck = body(1);
    for (float& f : speck.xyz) f = 7.0f + f * 1e-5f;
    Mesh none = body(4);
    for (size_t i = 0; i < none.xyz.size(); ++i) none.xyz[i] = i % 2 ? std::nanf("") : INFINITY;
    CHECK(print_of({speck}).meshes.empty());
    CHECK(print_of({none}).meshes.empty());
    CHECK(print_of({speck, body(1), none}) == print_of({body(1)}));
    Mesh nan = body(1);
    nan.xyz[4] = std::nanf("");
    nan.xyz[9] = 1e30f;
    CHECK(is(compare(print_of({nan}), print_of({nan})), SimilarKind::SameMesh));
    CHECK(print_of({}).meshes.empty());
}

CM_TEST(model_similar, the_packed_bytes_round_trip_and_damage_is_refused) {
    const ModelPrint a = print_of({body(1), box(1, 2, 3), body(5)}, {"Root", "Spine"});
    const std::vector<uint8_t> bytes = ex::pack_model_print(a);
    const auto back = ex::unpack_model_print(bytes);
    CHECK(back && *back == a);
    CHECK(bytes.size() < 120);
    for (size_t n = 0; n < bytes.size(); ++n) {
        GuardedBytes cut(std::vector<uint8_t>(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(n)));
        CHECK_FALSE(ex::unpack_model_print({cut.data(), cut.size()}));
    }
    std::vector<uint8_t> more = bytes;
    more.push_back(0);
    CHECK_FALSE(ex::unpack_model_print(more));
    more = bytes;
    more[0] = 9;   // another layout
    CHECK_FALSE(ex::unpack_model_print(more));
    // A mesh count far past the data asks for no memory.
    std::vector<uint8_t> huge(1 + 1 + 8 + 64, 0);
    huge[0] = 1;
    for (uint8_t b : {0xff, 0xff, 0xff, 0xff, 0x0f}) huge.push_back(b);
    CHECK_FALSE(ex::unpack_model_print(huge));
    ModelPrints p;
    CHECK_FALSE(p.add(1, more, 0));
    CHECK(p.add(1, bytes, 0));
}

CM_TEST(model_similar, unknown_textures_are_not_the_same_textures) {
    CHECK(ex::same_mesh_kind({5, 7}, {5, 7}) == SimilarKind::SameModel);
    CHECK(ex::same_mesh_kind({5, 7}, {5, 8}) == SimilarKind::Recolour);
    CHECK(ex::same_mesh_kind({}, {}) == SimilarKind::SameMesh);
    CHECK(ex::same_mesh_kind({5}, {}) == SimilarKind::SameMesh);
    CHECK(ex::same_mesh_kind({}, {5}) == SimilarKind::SameMesh);
    ex::SimilarModel m;
    m.kind = SimilarKind::SameMesh;
    CHECK(ex::similar_text(m) == "Same mesh");
}

CM_TEST(model_similar, the_texts_say_which_file_is_older) {
    ex::SimilarModel m;
    m.kind = SimilarKind::NearlySame;
    CHECK(ex::similar_text(m) == "Nearly the same shape");
    m.file_id = 5;
    CHECK(ex::similar_text(m) == "Nearly the same shape, newer file");
    m.older = true;
    CHECK(ex::similar_text(m) == "Nearly the same shape, older file");
    m.kind = SimilarKind::SharesMeshes;
    m.meshes = m.shared_meshes = 3;
    CHECK(ex::similar_text(m) == "Shares all its 3 meshes");
    m.meshes = m.shared_meshes = 1;
    CHECK(ex::similar_text(m) == "Shares its only mesh");
}

// ------------------------------------------------------------- the reader --

namespace {

/// The fields the reader uses of the retail template, vertex buffer included.
const nlohmann::json& print_template() {
    static const nlohmann::json t = [] {
        nlohmann::json j = castlemist::test_guess::mini_template();
        j["types"]["TGeo"] = nlohmann::json::parse(R"({"fields": [
            {"name": "verts", "kind": "struct", "type": "TVerts"},
            {"name": "indices", "kind": "struct", "type": "TInds"}]})");
        j["types"]["TInds"] = nlohmann::json::parse(R"({"fields": [
            {"name": "indices", "kind": "array_ptr", "element": "word"}]})");
        j["types"]["TVerts"] = nlohmann::json::parse(R"({"fields": [
            {"name": "vertexCount", "kind": "dword"}, {"name": "mesh", "kind": "struct", "type": "TBuffer"}]})");
        j["types"]["TBuffer"] = nlohmann::json::parse(R"({"fields": [
            {"name": "fvf", "kind": "dword"}, {"name": "vertices", "kind": "array_ptr", "element": "byte"}]})");
        return j;
    }();
    return t;
}

struct FileMesh {
    Mesh mesh;
    uint32_t flags = 0;
    uint32_t fvf = 1;
};

/// @p slots: how many mesh slots point at the first mesh; 0 = one each.
std::vector<uint8_t> model_file(const std::vector<FileMesh>& meshes, uint32_t vertices_said = 0, uint32_t slots = 0) {
    ModlBuilder w;
    w.u8('P'); w.u8('F'); w.u16(4);
    w.u16(0); w.u16(12);
    w.u8('M'); w.u8('O'); w.u8('D'); w.u8('L');
    const size_t c = w.begin_chunk("GEOM", 1);
    const size_t root = w.zeros(12);
    w.put32(root, slots ? slots : static_cast<uint32_t>(meshes.size()));
    const size_t arr = w.zeros(8 * std::max<size_t>(slots, meshes.size()));
    w.ptr(root + 4, arr);
    for (size_t i = 0; i < meshes.size(); ++i) {
        const Mesh& m = meshes[i].mesh;
        const size_t mesh = w.zeros(88);
        w.ptr(arr + 8 * i, mesh);
        for (uint32_t k = 1; k < slots; ++k) w.ptr(arr + 8 * k, mesh);
        w.put32(mesh + 20, meshes[i].flags);
        // vertexCount 4, fvf 4, vertices {count 4, ptr 8}, indices {count 4, ptr 8}
        const size_t geo = w.zeros(32);
        w.ptr(mesh + 80, geo);
        w.put32(geo, vertices_said ? vertices_said : static_cast<uint32_t>(m.vertices()));
        w.put32(geo + 4, meshes[i].fvf);
        w.put32(geo + 8, static_cast<uint32_t>(m.vertices() * 16));   // a normal's four bytes follow each position
        w.ptr(geo + 12, w.b.size());
        for (size_t v = 0; v < m.vertices(); ++v) {
            for (size_t k = 0; k < 3; ++k) w.f32(m.xyz[v * 3 + k]);
            w.u32(static_cast<uint32_t>(v));
        }
        w.put32(geo + 20, static_cast<uint32_t>(m.idx.size()));
        w.ptr(geo + 24, w.b.size());
        for (uint16_t x : m.idx) w.u16(x);
    }
    w.end_chunk(c);
    return w.b;
}

ex::GuessRead read(const std::vector<uint8_t>& bytes, ModelPrint& out) {
    GuardedBytes g(bytes);
    return ex::read_model_print({g.data(), g.size()}, print_template(), out);
}

} // namespace

CM_TEST(model_similar, a_model_file_gives_the_print_of_its_meshes) {
    ModelPrint p;
    // Far stand-ins and meshes without a plain position are left out.
    CHECK(read(model_file({{body(1)}, {body(2), 1}, {body(3), 4}, {body(5), 0, 0x10000001}, {box(1, 2, 3)}}), p) ==
          ex::GuessRead::Ok);
    CHECK(p == print_of({body(1), box(1, 2, 3)}));
    CHECK(read(model_file({{body(2), 1}}), p) == ex::GuessRead::NoMeshes);
    CHECK(p == ModelPrint{});
    CHECK(read(model_file({{body(1)}}, 1000), p) == ex::GuessRead::NoMeshes);   // too few bytes for its count
    CHECK(ex::read_model_print({}, print_template(), p) != ex::GuessRead::Ok);
    // The template of another build of the game, without the vertex buffer.
    const std::vector<uint8_t> file = model_file({{body(1)}});
    CHECK(ex::read_model_print(file, castlemist::test_guess::mini_template(), p) == ex::GuessRead::Unsupported);
}

CM_TEST(model_similar, meshes_that_share_a_buffer_are_bounded_by_the_file) {
    ModelPrint p;
    CHECK(read(model_file({{body(1)}}, 0, 3), p) == ex::GuessRead::Ok);   // a few are fine
    CHECK_EQ(p.meshes.size(), size_t{3});
    CHECK(read(model_file({{body(1, 60, 60)}}, 0, 40), p) == ex::GuessRead::OverBudget);
    CHECK(p == ModelPrint{});
    CHECK(read(model_file({{body(1, 200, 200)}}, 0, 4096), p) == ex::GuessRead::OverBudget);
}

CM_TEST(model_similar, cut_and_bent_files_never_read_past_their_end) {
    const std::vector<uint8_t> file = model_file({{body(1, 3, 5)}, {box(1, 2, 3)}});
    ModelPrint p;
    for (size_t n = 0; n < file.size(); n += 3) read({file.begin(), file.begin() + static_cast<std::ptrdiff_t>(n)}, p);
    std::mt19937 rng(3);
    for (int i = 0; i < 4000; ++i) {
        std::vector<uint8_t> bent = file;
        for (int k = 0; k < 3; ++k) bent[rng() % std::min<size_t>(bent.size(), 400)] = static_cast<uint8_t>(rng());
        read(bent, p);
    }
}

CM_TEST(model_similar, the_index_reader_keeps_the_print) {
    castlemist::db::EntryClues c;
    ex::read_index_clues("packfile", "MODL", model_file({{body(1)}}), print_template(), c);
    const auto p = ex::unpack_model_print(c.shape);
    CHECK(p && *p == print_of({body(1)}));
}
