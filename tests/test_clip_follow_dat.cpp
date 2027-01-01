/// @file
/// @brief Real-data check of the effect models that play their owner's clip (castlemist/extract/clip_follow.h):
///        how many there are. Needs Gw2.dat (GW2_TEST_DAT).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/clip_follow.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_schema.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <vector>

namespace cs = castlemist::cschema;
namespace ex = castlemist::extract;

CM_TEST(clip_follow_dat, forty_eight_effects) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    std::vector<uint32_t> files;
    std::map<uint32_t, size_t> kinds;   // of the effects with the flag
    std::set<uint32_t> models;
    size_t effects = 0;
    for (uint32_t n = 0; n < 64; ++n) {
        const uint32_t base = get_by_base_id(dat, cs::CONTENT_ROOT_FILE_ID + n);
        if (!base || base > dat.mft_data_list.size()) break;
        const auto& row = dat.mft_data_list[base - 1];
        const std::vector<uint8_t> pack =
            castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
        const auto objects = cs::read_content_objects_untyped(pack);
        if (!objects) break;
        if (n == 0) files = cs::read_content_file_refs(pack);
        const std::span<const uint8_t> content = cs::content_bytes(pack);
        for (const cs::ContentObjectRow& o : *objects) {
            if (o.type != 183) continue;
            ++effects;
            const auto u32 = [&](size_t at) {
                uint32_t v = 0;
                if (o.offset + at + 4 <= content.size()) std::memcpy(&v, content.data() + o.offset + at, 4);
                return v;
            };
            if (!(u32(ex::kEffectFlagsAt) & ex::kEffectPlaysOwnersClip)) continue;
            const uint32_t kind = u32(0x28);
            ++kinds[kind];
            if (kind == 6 && u32(120) < files.size()) models.insert(files[u32(120)]);
        }
    }
    std::printf("    %zu effects; with the flag %zu models' (%zu files) and %zu groups\n", effects, kinds[6], models.size(), kinds[1]);
    CHECK(effects > 10000);
    CHECK_EQ(kinds[6], size_t{48});
    CHECK_EQ(models.size(), size_t{43});
    CHECK_EQ(kinds[1], size_t{26});
}
