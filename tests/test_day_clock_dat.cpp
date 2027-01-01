/// @file
/// @brief The hours and the map list of castlemist/world/day_clock.h against the archive's own records.
///        In the world_dat program.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/day_clock.h"

#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace cw = castlemist::world;
namespace cntc = castlemist::cntc;

CM_TEST(world_dat, day_clock_is_the_archives) {
    const char* env = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !env || !*env) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    Gw2Dat dat;
    load_dat_file(dat, env);
    std::vector<cntc::Pack> packs;
    for (uint32_t i = 0;; ++i) {
        const uint32_t id = castlemist::cschema::CONTENT_ROOT_FILE_ID + i;
        const auto b = cw::read_file_bytes(dat, id);
        if (!b || b->size() < 12 || std::memcmp(b->data() + 8, "cntc", 4) != 0) break;
        auto p = cntc::parse_pack(*b, 0, id);
        packs.push_back(p ? std::move(*p) : cntc::Pack{});
    }
    size_t root = 0;
    while (root < packs.size() && packs[root].file_refs.empty()) ++root;
    CHECK(root < packs.size());

    constexpr uint32_t kCycle = 168, kMap = 45, kMapCycle = 0x220, kMapId = 40;
    std::map<std::pair<size_t, uint32_t>, cw::DayCycle> cycles;
    for (size_t i = 0; i < packs.size(); ++i)
        for (const auto& o : packs[i].objects)
            if (o.type == kCycle) {
                const auto hour = [&](uint32_t field) { return static_cast<int>(packs[i].u32(o, field)); };
                cycles[{i, o.begin}] = {hour(0x2c), hour(0x30), hour(0x40), hour(0x44)};
            }
    CHECK_EQ(cycles.size(), size_t{2});
    int maps = 0, own = 0;
    for (size_t i = 0; i < packs.size(); ++i)
        for (const auto& o : packs[i].objects) {
            if (o.type != kMap) continue;
            ++maps;
            cw::DayCycle is;   // without one of its own
            for (const auto& r : o.refs)
                if (r.field == kMapCycle) {
                    const auto c = cycles.find({r.external ? root + r.target_file_index : i, r.target_offset});
                    CHECK(c != cycles.end());
                    if (c != cycles.end()) is = c->second, ++own;
                }
            const cw::DayCycle& ours = cw::day_cycle(packs[i].u32(o, kMapId));
            CHECK(ours.dawn == is.dawn && ours.day == is.day && ours.dusk == is.dusk && ours.night == is.night);
        }
    CHECK(maps > 1000);
    CHECK(own > 20);
}
