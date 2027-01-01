/// @file
/// @brief What the effects of all emotes say of themselves, on the real archive (castlemist/skillfx/emote_book.h):
///        which are as long as the emote, which fade at its end, and which stay where they began. Skips without
///        GW2_TEST_DAT.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/skillfx/emote_book.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>

using namespace castlemist::skillfx;

namespace {

const EmoteBook& book() {
    static EmoteBook b;
    if (!b.emotes.empty()) return b;
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    b = read_emote_book(read_content_packs([&](uint32_t id) -> std::vector<uint8_t> {
        const uint32_t base = get_by_base_id(dat, id);
        if (base == 0 || base > dat.mft_data_list.size()) return {};
        const auto& row = dat.mft_data_list[base - 1];
        return castlemist::cntc::decompress_cntc(read_entry_bytes(path, row), row.compression_flag != 0);
    }));
    return b;
}

std::string name(uint64_t token) { return token ? castlemist::model::labelName64(token) : std::string("-"); }

}  // namespace

CM_TEST(emote_book_dat, what_the_effects_of_an_emote_say) {
    std::map<std::string, size_t> rules, bones[2], times[2];
    for (const BookEmote& e : book().emotes)
        for (const EmoteEffect& x : e.effects) {
            const bool moved = x.from != std::array<float, 3>{};
            ++rules[std::string(x.held ? "held " : "timed ") + (x.fades ? "fades " : "- ") + (x.part.stays ? "stays " : "- ") + (moved ? "moved" : "-")];
            ++bones[x.fades][name(x.part.bone)];
            ++times[x.fades][x.held ? "held" : std::to_string(x.part.last_ms)];
            if (std::getenv("CM_EMOTE_ROWS"))
                std::printf("ROW\t%u\t%s\t%u\t%d\t%d\t%d\t%u\t%g,%g,%g\t%s\t%u\t%s\t%u\t%u\t%d\t%d\n", e.id, name(e.clip).c_str(), x.part.kind, x.held, x.fades, x.part.stays,
                            x.part.last_ms, double(x.from[0]), double(x.from[1]), double(x.from[2]), name(x.part.bone).c_str(), x.part.model, name(x.part.clip).c_str(),
                            x.part.sound, x.part.entry, x.race, x.sex);
        }
    for (const auto& [k, n] : rules) std::printf("  %-28s %zu\n", k.c_str(), n);
    for (const bool f : {false, true}) {
        std::printf("  %s, at:", f ? "fades" : "plays its end");
        for (const auto& [k, n] : bones[f]) std::printf(" %s %zu,", k.c_str(), n);
        std::printf("\n    ms:");
        for (const auto& [k, n] : times[f]) std::printf(" %s %zu,", k.c_str(), n);
        std::printf("\n");
    }
}
