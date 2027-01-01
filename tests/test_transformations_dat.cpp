/// @file
/// @brief Real-data checks for the transformations (castlemist/format/transformations.h): how many
///        have a creature, skills and a cause, and some that everybody knows.
///
/// Needs Gw2.dat (GW2_TEST_DAT) only. The counts are of the archive of 2026-12-29; an update adds
/// more, so they are lower bounds.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/transformations.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace castlemist;
using namespace castlemist::transform;

namespace {

struct Loaded {
    Transformations got;
    Names names;
};

const Loaded& loaded() {
    static const Loaded all = [] {
        const char* path = std::getenv("GW2_TEST_DAT");
        Loaded l;
        if (test::gate_data_free() || !path || !std::filesystem::exists(path)) return l;
        Gw2Dat dat;
        load_dat_file(dat, path);
        const auto start = std::chrono::steady_clock::now();
        const auto ms = [&] {
            return static_cast<long long>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        };
        l.got = load_transformations([&](uint32_t file) -> std::vector<uint8_t> {
            const uint32_t base = get_by_base_id(dat, file);
            if (!base || base > dat.mft_data_list.size()) return {};
            const MftData& e = dat.mft_data_list[base - 1];
            return cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, e), e.compression_flag != 0);
        });
        const long long read = ms();
        l.names = read_names(l.got.list, cmap::text_source_of(dat));
        std::printf("  read in %lld ms, %zu names in %lld ms\n", read, l.names.size(), ms() - read);
        return l;
    }();
    if (all.got.list.empty() && all.got.error.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return all;
}

/// The transformations that this skill starts.
std::vector<const Transformation*> by_skill(uint32_t skill) {
    std::vector<const Transformation*> out;
    for (const Transformation& t : loaded().got.list)
        if (std::ranges::any_of(t.causes, [&](const Cause& c) { return c.what.type == 64 && c.what.id == skill; })) out.push_back(&t);
    return out;
}

} // namespace

CM_TEST(transformations_dat, most_have_a_creature_and_skills) {
    size_t body = 0, look = 0, worn = 0, skills = 0, cause = 0, empty = 0, named = 0, hints = 0;
    std::array<size_t, kKinds> kinds{};
    for (const Transformation& t : loaded().got.list) {
        body += t.body != 0, look += !t.look.empty(), worn += !t.worn.empty();
        skills += std::ranges::any_of(t.skills, [](const BarSkill& s) { return s.key != 0; });
        cause += !t.causes.empty(), empty += t.empty(), hints += !t.hints.empty();
        named += !loaded().names.of(t).text.empty();
        for (size_t k = 0; k < kKinds; ++k) kinds[k] += t.has(static_cast<Kind>(k));
    }
    const size_t all = loaded().got.list.size();
    std::printf("  %zu: %zu with a body, %zu dressed, %zu in armor, %zu with skills on a key, %zu with a cause, %zu with hints, %zu empty, %zu named\n", all, body,
                look, worn, skills, cause, hints, empty, named);
    for (size_t k = 0; k < kKinds; ++k) std::printf("  %s: %zu\n", kind_name(static_cast<Kind>(k)), kinds[k]);
    CHECK(all >= 3524);
    CHECK(body + look >= 2127);
    CHECK(worn >= 150);
    CHECK(skills >= 1900);
    CHECK(cause >= 650);
    CHECK(empty < all / 4);
}

CM_TEST(transformations_dat, become_the_bear_and_the_lich) {
    for (const uint32_t skill : {12385u, 10550u, 5534u}) {   // Become the Bear, Lich Form, Tornado
        const auto of = by_skill(skill);
        CHECK(!of.empty());
        for (const Transformation* t : of) {
            CHECK(t->creature && t->has_model());
            CHECK(std::ranges::count_if(t->skills, [](const BarSkill& s) { return s.key >= 1 && s.key <= 5 && !s.other; }) >= 3);
        }
    }
}

CM_TEST(transformations_dat, novelties_name_theirs) {
    size_t novelties = 0;
    for (const Transformation& t : loaded().got.list)
        novelties += std::ranges::any_of(t.causes, [](const Cause& c) { return c.kind == Kind::Item && c.what.type == 410; });
    std::printf("  %zu are started by a novelty\n", novelties);
    CHECK(novelties >= 180);
}
