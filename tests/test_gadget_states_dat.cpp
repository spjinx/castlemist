/// @file
/// @brief Real-data checks for gadgets: the models known as gadgets, and the states of six of them.
///        Needs Gw2.dat (GW2_TEST_DAT) and the struct template (GW2_TEST_TEMPLATE).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/gadget_states.h"
#include "castlemist/format/cntc_pack.h"
#include "castlemist/format/gadgets.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ex = castlemist::extract;

CM_TEST(gadget_states_dat, six_models) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto t0 = std::chrono::steady_clock::now();
    const castlemist::cschema::GadgetTable g = castlemist::cschema::read_gadgets([&](uint32_t file) {
        const uint32_t base = get_by_base_id(dat, file);
        if (base == 0 || base > dat.mft_data_list.size()) return std::vector<uint8_t>();
        const auto& row = dat.mft_data_list[base - 1];
        return castlemist::cntc::decompress_cntc(read_entry_bytes(dat.file_info.file_path, row), row.compression_flag != 0);
    });
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::printf("    %zu gadgets, %zu models, %zu lost, %.0f ms\n", g.gadgets, g.kinds.size(), g.lost, ms);
    CHECK(g.gadgets > 4000 && g.lost * 100 < g.gadgets);
    CHECK(g.rings.size() == 1 && g.rings.count(592648) && g.rings.at(592648) == 347728);   // the mine cart
    CHECK(!g.find(499261) || !g.find(499261)->empty());

    const struct { uint32_t file; const char* label; const char* has; } kModels[] = {
        {60010, "Gadget: container, resource", "Closed|Open"},
        {3377888, "Gadget", "Closed|Open"},
        {60669, "Gadget: resource", "Off|On"},
        {60651, "Gadget: turret, siege weapon site", "Base|Half|Full"},
        {592648, "Gadget: capture point", "White|White, flashing|Blue|Blue, flashing|Red"},
        {3376931, "Gadget: door", "Closed|Open"},
    };
    for (const auto& m : kModels) {
        const std::vector<uint32_t>* kinds = g.find(m.file);
        CHECK(kinds != nullptr);
        if (!kinds) continue;
        CHECK_EQ(castlemist::cschema::gadget_label(*kinds), std::string(m.label));
        const std::shared_ptr<ModelPreview> model = load_model_by_fileid(dat, m.file, false);
        CHECK(model != nullptr);
        if (!model) continue;
        std::string all;
        for (const ex::GadgetState& s : ex::gadget_states(*model)) {
            all += (all.empty() ? "" : "|") + s.label();
            std::printf("    %u  %-20s %-14s %5.2f s %s%s\n", m.file, s.label().c_str(), s.name.c_str(), s.seconds,
                        s.still ? "still" : s.repeat ? "loops" : "once", s.start >= 0 || s.end >= 0 ? ", in parts" : "");
        }
        if (all.find(m.has) == std::string::npos) std::printf("    %u: %s\n", m.file, all.c_str());
        CHECK(all.find(m.has) != std::string::npos);
    }
}
