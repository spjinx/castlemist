/// @file
/// @brief Real-data checks for the material viewer's reading side
///        (castlemist/extract/material_view.h): the AMAT of the rustbrowser screenshot,
///        and a census of every indexed AMAT.
///
/// Skips without GW2_TEST_DAT and GW2_TEST_TEMPLATE; the census also needs
/// GW2_TEST_INDEX_DB. The fixture is a fileId, which survives patches; exact counts are
/// checked only against the archive revision they were measured on (2026-12-19), and
/// another archive prints its own.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/material_view.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;
using castlemist::model::AmatShaderStage;

namespace {

constexpr const char* kMeasuredRevision =
    "cmrev1:823655:1129291:a9b50cc672fff79d1c3cd4a0366736d2862865d161771e4a3bf01bb6c6e03868";

constexpr uint32_t kMaterial = 3816609;   // AMAT (its own baseId field says 13361): the material of phase4-shots 12 and 13

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

bool measured(Gw2Dat& dat) {
    const std::string revision = castlemist::db::archive_identity_of(dat).to_string();
    if (revision == kMeasuredRevision) return true;
    std::fprintf(stderr, "  (archive %s is not the measured one: the exact counts are not checked)\n", revision.c_str());
    return false;
}

struct TestIndex {
    explicit TestIndex(Gw2Dat& dat) {
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
        std::string err;
        const std::string s(idx);
        if (!db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        db::bind_archive(db::archive_identity_of(dat).to_string());
        std::string why;
        if (!db::usable_for_archive(&why)) {
            close();
            castlemist::test::fail(__FILE__, __LINE__, "GW2_TEST_INDEX_DB is not for this Gw2.dat: " + why);
        }
    }
    ~TestIndex() { close(); }
    static void close() {
        db::close();
        db::bind_archive("");
    }
};

} // namespace

// The material the rustbrowser screenshots show: BGFX v3, 4 techniques, 169 shaders,
// 8 sampler states, texture slots diffuse / normal / specular / backlight.
CM_TEST(material_view_dat, the_screenshot_material_reads_whole) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, kMaterial, "AMAT"));
    const ex::AmatView d = ex::read_material(bytes, *castlemist::tpl::get());
    CHECK(d.ok());
    if (!d.ok()) { std::fprintf(stderr, "  %s\n", d.error.c_str()); return; }
    CHECK_FALSE(d.shaders.empty());
    size_t proven = 0;
    for (const ex::AmatViewShader& s : d.shaders) proven += s.container_proven;
    CHECK_EQ(proven, d.shaders.size());
    // Every effect's shaders are in range.
    for (const ex::AmatViewTechnique& t : d.techniques)
        for (const ex::AmatViewPass& p : t.passes)
            for (const ex::AmatViewEffect& e : p.effects) {
                CHECK(e.pixel_shader < d.shaders.size());
                for (const auto& v : e.vertex_shaders) CHECK(v.shader < d.shaders.size());
            }
    // The first vertex shader lists whole, through d3dcompiler when the system has it.
    ex::ShaderListingStatus status = ex::ShaderListingStatus::Unreadable;
    std::string why;
    const std::string text = ex::shader_disassembly(d.shaders[0], &status, &why);
    CHECK_FALSE(text.empty());
    std::fprintf(stderr, "  shader 0: %s, %s, %d instructions, %zu uniforms, listing %zu bytes (%s)\n",
                 d.shaders[0].container.c_str(), d.shaders[0].profile.c_str(), d.shaders[0].instructions,
                 d.shaders[0].uniforms.size(), text.size(), ex::shader_listing_note(status));
    if (!measured(dat)) return;
    CHECK_EQ(d.bgfx_version, 3);
    CHECK_EQ(d.techniques.size(), size_t(4));
    CHECK_EQ(d.shaders.size(), size_t(169));
    CHECK_EQ(d.vertex_shaders, 117);
    CHECK_EQ(d.pixel_shaders, 52);
    CHECK_EQ(d.unknown_shaders, 0);
    CHECK_EQ(d.sampler_states.size(), size_t(8));
    CHECK_EQ(d.texture_slots.size(), size_t(4));
    if (d.texture_slots.size() == 4) {
        CHECK_EQ(d.texture_slots[0].name, std::string("diffuse"));
        CHECK_EQ(d.texture_slots[3].name, std::string("backlight"));
    }
    CHECK_EQ(d.sort_order, 1);
    CHECK_EQ(d.flags, 0x4Cu);
    CHECK_EQ(d.tex_array_range, 1);
    CHECK_EQ(d.shaders[0].instructions, 75);
}

// Every AMAT the index lists reads; the counts say what the archive holds.
CM_TEST(material_view_dat, every_material_reads) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    TestIndex index(dat);
    const auto t0 = std::chrono::steady_clock::now();
    const std::vector<uint32_t> bases = db::query_base_ids("", "AMAT", 0, false, false, 1 << 30);
    CHECK_FALSE(bases.empty());
    size_t read = 0, failed = 0, shaders = 0, vertex = 0, pixel = 0, unknown = 0, techniques = 0, effects = 0, unproven = 0;
    size_t no_dxbc = 0, incomplete = 0, no_stat = 0, with_grmt = 0, with_tool = 0, second = 0, listed = 0, listed_d3d = 0;
    std::map<std::string, size_t> errors, profiles, bgfx_versions, chunk_sets, pixel_fields;
    double slowest_ms = 0;
    uint32_t slowest = 0;
    for (size_t i = 0; i < bases.size(); ++i) {
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, bases[i], row)) { ++failed; ++errors["no row"]; continue; }
        const std::vector<uint8_t> bytes = gw2::row_bytes(dat, row);
        const auto a = std::chrono::steady_clock::now();
        const ex::AmatView d = ex::read_material(bytes, *castlemist::tpl::get());
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
        if (ms > slowest_ms) { slowest_ms = ms; slowest = bases[i]; }
        if (!d.ok()) { ++failed; ++errors[d.error]; continue; }
        ++read;
        with_grmt += d.has_grmt;
        with_tool += !d.tool_description.empty() || !d.tool_constants.empty();
        ++bgfx_versions["BGFX v" + std::to_string(d.bgfx_version)];
        std::string set;
        for (const auto& c : d.chunks) set += c.fourcc + " ";
        ++chunk_sets[set];
        techniques += d.techniques.size();
        effects += size_t(d.effects);
        vertex += d.vertex_shaders;
        pixel += d.pixel_shaders;
        unknown += d.unknown_shaders;
        for (const ex::AmatViewShader& s : d.shaders) {
            ++shaders;
            unproven += !s.container_proven;
            no_dxbc += s.profile.empty();
            incomplete += !s.profile.empty() && !s.decode_complete;
            no_stat += !s.profile.empty() && !s.instructions_from_stat;
            second += s.second_binary_size > 0;
            ++profiles[s.profile.empty() ? "(none)" : s.profile];
            char field[48];
            const char* stage = s.stage == AmatShaderStage::Pixel ? "FSH" :
                                s.stage == AmatShaderStage::Vertex ? "VSH" : "unknown";
            std::snprintf(field, sizeof field, "%s isPixelShader 0x%08X", stage, s.pixel_field);
            if (pixel_fields.size() < 12 || pixel_fields.count(field)) ++pixel_fields[field];
            else ++pixel_fields["(other values)"];
        }
        // A sample of listings: every 40th material's first shader.
        if (i % 40 == 0 && !d.shaders.empty()) {
            ex::ShaderListingStatus status = ex::ShaderListingStatus::Unreadable;
            if (!ex::shader_disassembly(d.shaders[0], &status).empty()) ++listed;
            listed_d3d += status == ex::ShaderListingStatus::D3D;
        }
    }
    const double total_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::fprintf(stderr, "  %zu AMATs: %zu read, %zu failed in %.1f s (slowest %u: %.0f ms)\n", bases.size(), read, failed,
                 total_s, slowest, slowest_ms);
    std::fprintf(stderr, "  shaders %zu (vertex %zu, pixel %zu, unknown %zu), techniques %zu, effects %zu\n",
                 shaders, vertex, pixel, unknown, techniques, effects);
    std::fprintf(stderr, "  container unproven %zu, no DXBC %zu, decode incomplete %zu, no STAT %zu, second binary %zu\n",
                 unproven, no_dxbc, incomplete, no_stat, second);
    std::fprintf(stderr, "  with GRMT %zu, with TOOL %zu, listings %zu of the sample (%zu by D3DDisassemble)\n", with_grmt,
                 with_tool, listed, listed_d3d);
    for (const auto& [k, n] : errors) std::fprintf(stderr, "  error %zu x %s\n", n, k.c_str());
    for (const auto& [k, n] : profiles) std::fprintf(stderr, "  profile %s: %zu\n", k.c_str(), n);
    for (const auto& [k, n] : bgfx_versions) std::fprintf(stderr, "  %s: %zu\n", k.c_str(), n);
    for (const auto& [k, n] : chunk_sets) std::fprintf(stderr, "  chunks %s: %zu\n", k.c_str(), n);
    for (const auto& [k, n] : pixel_fields) std::fprintf(stderr, "  %s: %zu\n", k.c_str(), n);
    CHECK_EQ(failed, size_t(0));
    CHECK_EQ(unproven, size_t(0));
    CHECK(listed > 0);
    // The stage code agrees with the bgfx magic throughout the archive.
    CHECK_EQ(unknown, size_t(0));
    CHECK_EQ(pixel_fields.size(), size_t(2));
    CHECK_EQ(pixel_fields["VSH isPixelShader 0x00000001"], vertex);
    CHECK_EQ(pixel_fields["FSH isPixelShader 0x00000010"], pixel);
    if (!measured(dat)) return;
    CHECK_EQ(bases.size(), size_t(2865));
    CHECK_EQ(shaders, size_t(173112));
    CHECK_EQ(vertex, size_t(106571));
    CHECK_EQ(pixel, size_t(66541));
    CHECK_EQ(techniques, size_t(6275));
    CHECK_EQ(effects, size_t(76216));
    CHECK_EQ(bgfx_versions["BGFX v1"], size_t(232));
    CHECK_EQ(bgfx_versions["BGFX v2"], size_t(1));
    CHECK_EQ(bgfx_versions["BGFX v3"], size_t(2632));
}

// The client takes the default effect whatever it samples, and blends by the state word the effect
// stores (docs/research/gw2-proofs-materials.md, "Materials without a pass").
CM_TEST(material_view_dat, a_material_without_a_texture_still_has_its_pass_and_its_blend) {
    Gw2Dat& dat = shared_dat();
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    const auto pick = [&](uint32_t file) {
        const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, file, "AMAT"));
        return castlemist::model::Extractor(bytes, *castlemist::tpl::get()).extractAmat();
    };
    // Light buffer x one colour, no texture: it was left without a pass.
    CHECK_EQ(pick(46230).psIndex, 28);
    // Particles without a texture in slot 0: one / inv-src-colour, and one / one reverse subtract.
    CHECK_EQ(pick(2343765).renderState, uint64_t(0x4242000));
    CHECK_EQ(pick(2502883).renderState, uint64_t(0x122222000));
    // It writes alpha 0 over one / inv-src-alpha: it only adds light. It was drawn solid.
    const auto adds = pick(2419094);
    CHECK(adds.hasTrans);
    CHECK_EQ(adds.transRenderState & 0x0ffff000u, uint64_t(0x6262000));
    // The alpha is the material's own `opacity`: it fades.
    CHECK(pick(2314865).hasTrans);
    // Every effect of 1465535 has the colour write off: an invisible hull.
    CHECK_EQ(pick(1465535).psIndex, -1);
}
