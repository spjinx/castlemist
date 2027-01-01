/// @file
/// @brief What a model is, in numbers (name_guess.h read_model_facts()): counts and sizes of
///        what the model view draws, clips, effects and glow, on small made-up files.

#include "name_guess_fixture.h"
#include "test_framework.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <random>

#define CHECK_MSG(expr, msg) \
    do { \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, std::string(msg)); \
    } while (0)

namespace {

namespace ex = castlemist::extract;
using castlemist::db::ModelFactsClue;
using castlemist::test_guess::GuardedBytes;
using castlemist::test_guess::ModlBuilder;
constexpr int64_t kUnread = ModelFactsClue::kUnread;

/// The mini template with what the facts need: the vertex buffer, materials, effects and clips.
const nlohmann::json& fact_template() {
    static const nlohmann::json t = [] {
        nlohmann::json j = castlemist::test_guess::mini_template();
        j["chunks"]["ANIM"] = {{"1", "TAnim"}};
        const nlohmann::json more = nlohmann::json::parse(R"({
            "TModelData": {"fields": [
                {"name": "permutations", "kind": "array_ptr", "element": {"struct": "TPerm"}},
                {"name": "cloudData", "kind": "ptr", "target": {"struct": "TClouds"}},
                {"name": "streakData", "kind": "ptr", "target": {"struct": "TStreaks"}},
                {"name": "lightData", "kind": "ptr", "target": {"struct": "TLights"}},
                {"name": "lightningData", "kind": "ptr", "target": {"struct": "TLightning"}}]},
            "TPerm": {"fields": [{"name": "materials", "kind": "ptr_array_ptr", "element": {"struct": "TMat"}}]},
            "TMat": {"fields": [
                {"name": "filename", "kind": "filename"},
                {"name": "textures", "kind": "array_ptr", "element": {"struct": "TTex"}}]},
            "TTex": {"fields": [{"name": "filename", "kind": "filename"}, {"name": "token", "kind": "token64"}]},
            "TClouds": {"fields": [{"name": "clouds", "kind": "array_ptr", "element": {"struct": "TOne"}}]},
            "TStreaks": {"fields": [{"name": "streaks", "kind": "array_ptr", "element": {"struct": "TOne"}}]},
            "TLights": {"fields": [{"name": "effectLights", "kind": "array_ptr", "element": {"struct": "TOne"}}]},
            "TLightning": {"fields": [{"name": "systems", "kind": "array_ptr", "element": {"struct": "TOne"}}]},
            "TOne": {"fields": [{"name": "x", "kind": "dword"}]},
            "TAnim": {"fields": [{"name": "bank", "kind": "ptr", "target": {"struct": "TBank"}}]},
            "TBank": {"fields": [
                {"name": "animations", "kind": "ptr_array_ptr", "element": {"struct": "TClip"}},
                {"name": "imports", "kind": "array_ptr", "element": {"struct": "TOne"}}]},
            "TClip": {"fields": [{"name": "token", "kind": "token64"}]},
            "TGeo": {"fields": [
                {"name": "verts", "kind": "struct", "type": "TVerts"},
                {"name": "indices", "kind": "struct", "type": "TInds"}]},
            "TInds": {"fields": [{"name": "indices", "kind": "array_ptr", "element": "word"}]},
            "TVerts": {"fields": [{"name": "vertexCount", "kind": "dword"}, {"name": "mesh", "kind": "struct", "type": "TBuffer"}]},
            "TBuffer": {"fields": [{"name": "fvf", "kind": "dword"}, {"name": "vertices", "kind": "array_ptr", "element": "byte"}]}})");
        for (const auto& [name, type] : more.items()) j["types"][name] = type;
        return j;
    }();
    return t;
}

struct Part {
    std::vector<std::array<float, 3>> points;
    std::vector<uint16_t> indices;
    uint32_t material = 0, flags = 0, shapes = 0;
    std::string name = {};
    uint32_t fvf = 1;
};
struct Slot {
    uint32_t shader = 0;
    std::vector<std::pair<std::string, uint32_t>> pictures = {};
};
struct File {
    std::vector<Part> parts;
    std::vector<Slot> slots;
    uint32_t clouds = 0, streaks = 0, lights = 0, lightning = 0;
    std::vector<std::string> clips;
    uint32_t imports = 0;
    bool geometry = true;
};

const Part kSquare{{{0, 0, 0}, {10, 0, 0}, {10, 20, 0}, {0, 20, 0}}, {0, 1, 2, 0, 2, 3}};

void file_name(ModlBuilder& w, size_t at, uint32_t id) {
    if (!id) return;
    const uint16_t hi = static_cast<uint16_t>(0x100 + (id - 1) / 0xFF00), lo = static_cast<uint16_t>(id + 0xFF00FF - 0xFF00u * hi);
    const size_t fn = w.zeros(8);
    w.put32(fn, lo | (uint32_t(hi) << 16));
    w.ptr(at, fn);
}

std::vector<uint8_t> build(const File& f) {
    ModlBuilder w;
    w.u8('P'); w.u8('F'); w.u16(4); w.u16(0); w.u16(12);
    for (char c : {'M', 'O', 'D', 'L'}) w.u8(static_cast<uint8_t>(c));
    size_t c = w.begin_chunk("MODL", 1);
    const size_t root = w.zeros(44);
    const size_t perm = w.zeros(12);
    w.put32(root, 1);
    w.ptr(root + 4, perm);
    if (!f.slots.empty()) {
        const size_t arr = w.zeros(8 * f.slots.size());
        w.put32(perm, static_cast<uint32_t>(f.slots.size()));
        w.ptr(perm + 4, arr);
        for (size_t i = 0; i < f.slots.size(); ++i) {
            const Slot& s = f.slots[i];
            const size_t mat = w.zeros(20);
            w.ptr(arr + 8 * i, mat);
            file_name(w, mat, s.shader);
            if (s.pictures.empty()) continue;
            const size_t tex = w.zeros(16 * s.pictures.size());
            w.put32(mat + 8, static_cast<uint32_t>(s.pictures.size()));
            w.ptr(mat + 12, tex);
            for (size_t t = 0; t < s.pictures.size(); ++t) {
                file_name(w, tex + 16 * t, s.pictures[t].second);
                w.put64(tex + 16 * t + 8, castlemist::model::tokenizeBoneName(s.pictures[t].first));
            }
        }
    }
    size_t at = root + 12;
    for (uint32_t n : {f.clouds, f.streaks, f.lights, f.lightning}) {
        if (n) {
            const size_t data = w.zeros(12);
            w.ptr(at, data);
            w.put32(data, n);
            w.ptr(data + 4, w.zeros(4 * n));
        }
        at += 8;
    }
    w.end_chunk(c);
    if (f.geometry) {
        c = w.begin_chunk("GEOM", 1);
        const size_t g = w.zeros(12), arr = w.zeros(8 * std::max<size_t>(1, f.parts.size()));
        w.put32(g, static_cast<uint32_t>(f.parts.size()));
        w.ptr(g + 4, arr);
        for (size_t i = 0; i < f.parts.size(); ++i) {
            const Part& p = f.parts[i];
            const size_t mesh = w.zeros(88), geo = w.zeros(32);
            w.ptr(arr + 8 * i, mesh);
            w.put32(mesh + 8, p.shapes);
            w.put32(mesh + 20, p.flags);
            w.put64(mesh + 24, castlemist::model::tokenizeBoneName(p.name));
            w.put32(mesh + 56, p.material);
            w.ptr(mesh + 80, geo);
            w.put32(geo, static_cast<uint32_t>(p.points.size()));
            w.put32(geo + 4, p.fvf);
            w.put32(geo + 8, static_cast<uint32_t>(p.points.size() * 12));
            w.ptr(geo + 12, w.b.size());
            for (const auto& v : p.points)
                for (float x : v) w.f32(x);
            w.put32(geo + 20, static_cast<uint32_t>(p.indices.size()));
            w.ptr(geo + 24, w.b.size());
            for (uint16_t x : p.indices) w.u16(x);
        }
        w.end_chunk(c);
    }
    if (!f.clips.empty() || f.imports) {
        c = w.begin_chunk("ANIM", 1);
        const size_t r = w.zeros(8), bank = w.zeros(24);
        w.ptr(r, bank);
        if (!f.clips.empty()) {
            const size_t arr = w.zeros(8 * f.clips.size());
            w.put32(bank, static_cast<uint32_t>(f.clips.size()));
            w.ptr(bank + 4, arr);
            for (size_t i = 0; i < f.clips.size(); ++i) {
                const size_t clip = w.zeros(8);
                w.ptr(arr + 8 * i, clip);
                w.put64(clip, castlemist::model::tokenizeBoneName(f.clips[i]));
            }
        }
        if (f.imports) {
            w.put32(bank + 12, f.imports);
            w.ptr(bank + 16, w.zeros(4 * f.imports));
        }
        w.end_chunk(c);
    }
    return w.b;
}

ModelFactsClue facts(const std::vector<uint8_t>& bytes) {
    GuardedBytes g(bytes);
    ModelFactsClue out;
    ex::read_model_facts({g.data(), g.size()}, fact_template(), out);
    return out;
}

} // namespace

CM_TEST(model_facts, what_the_model_view_draws_is_counted) {
    File f;
    Part distant = kSquare, extra = kSquare;
    distant.flags = 4;
    distant.points[0] = {-500, 0, 0};
    extra.points.push_back({900, 900, 900});   // no triangle uses it
    extra.material = 1;
    extra.shapes = 2;
    f.parts = {kSquare, distant, extra};
    f.slots = {{100, {{"diffuse", 5}}}, {101, {{"diffuse", 5}, {"glow", 6}}}};
    const ModelFactsClue m = facts(build(f));
    CHECK_EQ(m.meshes, 2);
    CHECK_EQ(m.triangles, 4);
    CHECK_EQ(m.vertices, 8);
    CHECK(m.size[0] == 10 && m.size[1] == 20 && m.size[2] == 0);
    CHECK_EQ(m.glow, 1);
    CHECK_EQ(m.shapes, 2);
    CHECK_EQ(m.materials, 2);
    CHECK_EQ(m.clips, 0);
    CHECK_EQ(m.imports, 0);
    CHECK(m.particles == 0 && m.lights == 0 && m.streaks == 0 && m.lightning == 0);
    CHECK_EQ(m.bones, 0);
}

CM_TEST(model_facts, a_model_of_far_copies_alone_shows_them) {
    File f;
    Part a = kSquare, b = kSquare;
    a.flags = 4;
    b.flags = 1;
    f.parts = {a, b};
    CHECK_EQ(facts(build(f)).triangles, 2);
    // A copy that only its name gives away.
    Part lod = kSquare;
    lod.name = "lod";
    f.parts = {kSquare, lod};
    f.slots = {{27352, {}}};
    f.parts[0].material = 1;
    f.slots.push_back({100, {}});
    CHECK_EQ(facts(build(f)).meshes, 1);
}

CM_TEST(model_facts, clips_without_the_rest_pose_and_effects) {
    File f;
    f.geometry = false;
    f.clips = {"zeropose", "run", "walk"};
    f.imports = 2;
    f.clouds = 3;
    f.streaks = 4;
    f.lights = 5;
    f.lightning = 6;
    const ModelFactsClue m = facts(build(f));
    CHECK_EQ(m.meshes, 0);
    CHECK_EQ(m.triangles, kUnread);   // nothing to count: the filter leaves it out (fact_filter.h)
    CHECK_EQ(m.clips, 2);
    CHECK_EQ(m.imports, 2);
    CHECK(m.particles == 3 && m.streaks == 4 && m.lights == 5 && m.lightning == 6);
}

CM_TEST(model_facts, what_does_not_read_whole_is_unread_and_the_rest_stays) {
    File f;
    f.parts = {kSquare, kSquare};
    f.clips = {"run"};
    std::vector<uint8_t> bytes = build(f);
    // The second mesh's vertices run past the file.
    size_t geom = 0;
    for (size_t i = 0; i + 4 < bytes.size() && !geom; ++i)
        if (std::equal(bytes.begin() + static_cast<std::ptrdiff_t>(i), bytes.begin() + static_cast<std::ptrdiff_t>(i) + 4, "GEOM")) geom = i;
    const size_t second = geom + 16 + 12 + 16 + 88 + 32 + 48 + 12;   // header, root, slots, the first mesh with its bytes
    bytes[second + 88 + 8 + 3] = 0x40;
    const ModelFactsClue m = facts(bytes);
    CHECK_EQ(m.meshes, kUnread);
    CHECK_EQ(m.triangles, kUnread);
    CHECK(m.size[0] < 0);
    CHECK_EQ(m.clips, 1);
    // Positions in a form no reader knows: the counts stay, the size does not.
    f.parts[0].fvf = 0x10000001;
    const ModelFactsClue half = facts(build(f));
    CHECK_EQ(half.triangles, 4);
    CHECK(half.size[0] < 0);
    // A template that lacks the material type.
    nlohmann::json t = fact_template();
    t["types"].erase("TMat");
    f.slots = {{100, {}}};
    ModelFactsClue out;
    CHECK(ex::read_model_facts(build(f), t, out) == ex::GuessRead::Ok);
    CHECK_EQ(out.materials, kUnread);
    CHECK_EQ(out.glow, kUnread);
    CHECK_EQ(out.triangles, 4);
}

CM_TEST(model_facts, a_glow_picture_is_one_that_glows) {
    const auto glows = [](const char* name, uint32_t file = 7) {
        return ex::is_glow_picture(castlemist::model::tokenizeBoneName(name), file);
    };
    for (const char* yes : {"glow", "glow_tex", "glowb_tex", "windowglow", "decalglow_te", "rgbglow_tex", "glowramp_tex", "glowfringe_t",
                            "emissive_tex"})
        CHECK_MSG(glows(yes), yes);
    for (const char* no : {"glowmask_tex", "glowperturb", "glownoise_te", "glowflow_tex", "glowmaskb_te", "diffuse_tex", "mask", ""})
        CHECK_MSG(!glows(no), no);
    CHECK_FALSE(glows("glow", 0));
    CHECK_FALSE(glows("glow", 27338));   // the shared black picture
}

CM_TEST(model_facts, cut_and_bent_files_never_read_past_their_end) {
    File f;
    f.parts = {kSquare, kSquare};
    f.slots = {{100, {{"glow", 6}}}};
    f.clips = {"run"};
    f.clouds = f.lights = 1;
    const std::vector<uint8_t> file = build(f);
    for (size_t n = 0; n < file.size(); n += 3) facts({file.begin(), file.begin() + static_cast<std::ptrdiff_t>(n)});
    std::mt19937 rng(5);
    for (int i = 0; i < 4000; ++i) {
        std::vector<uint8_t> bent = file;
        for (int k = 0; k < 3; ++k) bent[rng() % bent.size()] = static_cast<uint8_t>(rng());
        facts(bent);
    }
}

CM_TEST(model_facts, the_index_reader_keeps_them) {
    File f;
    f.parts = {kSquare};
    castlemist::db::EntryClues c;
    ex::read_index_clues("packfile", "MODL", build(f), fact_template(), c);
    CHECK(c.model && c.model->triangles == 2);
}
