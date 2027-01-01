/// @file
/// @brief The shaders of the real game program (castlemist/extract/exe_shaders.h), when
///        Gw2-64.exe is beside the test archive. It is only read. The archive's materials are
///        searched for the same shaders when there is an index as well.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/exe_shaders.h"
#include "castlemist/format/struct_template.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

namespace {
namespace db = castlemist::db;
namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

std::filesystem::path program() {
    const char* dat = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !dat || !*dat) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    const std::filesystem::path exe = ex::game_program_beside(dat);
    if (exe.empty()) SKIP_NO_DATA("no Gw2-64.exe beside GW2_TEST_DAT");
    return exe;
}

const ex::ExeShaders& shaders() {
    static const ex::ExeShaders all = ex::read_exe_shaders(program());
    return all;
}

double ms_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
}
} // namespace

CM_TEST(exe_shaders_dat, the_real_program_reads) {
    const auto t0 = std::chrono::steady_clock::now();
    const ex::ExeShaders& all = shaders();
    const double ms = ms_since(t0);
    CHECK(all.ok());
    std::array<size_t, 3> kinds{};
    std::map<std::string, size_t> uses;
    size_t unproven = 0, unread = 0, no_use = 0, no_text = 0, copies = 0;
    for (const ex::ExeShader& s : all.shaders) {
        ++kinds[static_cast<size_t>(s.kind)];
        copies += s.places.size();
        unproven += !s.view.container_proven;
        unread += !s.view.decode_complete;
        no_use += s.uses.empty();
        for (const ex::ShaderUse& u : s.uses) ++uses[u.label];
        ex::ShaderListingStatus status = ex::ShaderListingStatus::Unreadable;
        no_text += ex::shader_disassembly(s.view, &status).empty();
    }
    std::fprintf(stderr, "  %zu shaders, %zu different: %zu vertex, %zu pixel, %zu compute; %zu for other systems; %zu materials; %.0f ms\n",
                 all.found, all.shaders.size(), kinds[0], kinds[1], kinds[2], all.other, all.materials, ms);
    std::fprintf(stderr, "  %zu without a use, %zu not decoded whole\n", no_use, unread);
    for (const auto& [label, n] : uses) std::fprintf(stderr, "    %5zu  %s\n", n, label.c_str());
    for (const ex::ExePicture& p : all.pictures) std::fprintf(stderr, "  picture %u x %u, %zu bytes\n", p.width, p.height, p.png.size());
    CHECK_EQ(copies, all.found);
    CHECK_EQ(unproven, size_t(0));
    CHECK_EQ(no_text, size_t(0));
    CHECK(kinds[0] > 100 && kinds[1] > 100 && kinds[2] > 0);
    CHECK_FALSE(all.pictures.empty());
    std::set<std::string> ids;
    for (const ex::ExeShader& s : all.shaders) CHECK(ids.insert(s.id).second);
}

// The very same shader in the archive's materials, and the number the material viewer gives it.
CM_TEST(exe_shaders_dat, materials_with_the_same_shader_are_found) {
    const ex::ExeShaders& all = shaders();
    Gw2Dat dat;
    load_dat_file(dat, std::getenv("GW2_TEST_DAT"));
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    if (!gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    std::string err;
    if (!db::open(std::wstring(idx, idx + std::char_traits<char>::length(idx)), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    const std::vector<uint32_t> bases = db::query_base_ids("", "AMAT", 0, false, false, 1 << 30);
    db::close();

    const ex::ExeShaderMatcher matcher(all);
    std::set<uint32_t> matched;
    size_t files = 0, hits = 0, wrong_number = 0, checked = 0, twice = 0;
    const auto t0 = std::chrono::steady_clock::now();
    double check_ms = 0;
    for (const uint32_t base : bases) {
        uint32_t row = 0;
        if (!mft_row_of_base_id(dat, base, row)) continue;
        const std::vector<uint8_t> bytes = gw2::row_bytes(dat, row);
        const auto found = matcher.find(bytes);
        files += !found.empty();
        hits += found.size();
        std::set<uint32_t> here;
        for (const auto& h : found) {
            matched.insert(h.shader);
            twice += !here.insert(h.shader).second;
        }
        if (found.empty() || files % 20 != 1) continue;   // every 20th file against the viewer's own reading
        const auto t1 = std::chrono::steady_clock::now();
        const ex::AmatView doc = ex::read_material(bytes, *castlemist::tpl::get());
        for (const auto& h : found) {
            ++checked;
            wrong_number += static_cast<size_t>(h.number) >= doc.shaders.size() ||
                            !ex::same_shader(doc.shaders[static_cast<size_t>(h.number)].blob, all.shaders[h.shader].view.blob);
        }
        check_ms += ms_since(t1);
    }
    std::fprintf(stderr, "  %zu of %zu shaders are in %zu of %zu materials too (%zu places, %zu twice in one file), %.1f s; %zu numbers checked, %zu wrong\n",
                 matched.size(), all.shaders.size(), files, bases.size(), hits, twice, (ms_since(t0) - check_ms) / 1000, checked, wrong_number);
    CHECK_EQ(wrong_number, size_t(0));
}
