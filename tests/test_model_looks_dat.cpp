/// @file
/// @brief Real-data checks for the looks of a model. Needs Gw2.dat (GW2_TEST_DAT) and the struct template
///        (GW2_TEST_TEMPLATE).

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/extract/model_looks.h"
#include "castlemist/format/struct_template.h"

#include "nlohmann/json.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace ex = castlemist::extract;

CM_TEST(model_looks_dat, known_models) {
    const char* path = std::getenv("GW2_TEST_DAT");
    if (castlemist::test::gate_data_free() || !path || !*path) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto tpl = castlemist::tpl::get();
    const struct { uint32_t file; const char* parts; const char* sets; } kModels[] = {
        {1964084, "Red|Green|Blue", ""},                                                    // a pistol: "drawna" to "drawnc"
        {2591905, "Primordus|Kralkatorrik|Jormag|Soowon|Zhaitan|Mordremoth|Aurene", ""},     // a dragon at a time
        {3442732, "Pole|Trident|Javelin|Thick|Pair", ""},                                    // by the clips of skills
        {3745375, "Stowed A|Drawn B|Stowed B|Drawn C|Stowed C|Branch A|Branch B|Branch C", ""},
        {1023893, "", "Worker|Caster|Soldier|Wanderer"},                                     // sets of materials
        {1759822, "", "Left head|Right head|Both heads"},
        {74146, "", "Winter"},
        {1601876, "", "Smoke"},                                                              // only its effects change
        {39911, "", "Cutscenes"},                                                            // hair: its own textures only there
        {31379, "", ""},                                                                     // "cinematic" is only another shader
        {573768, "", ""},                                                                    // one look
    };
    for (const auto& m : kModels) {
        const uint32_t base = get_by_base_id(dat, m.file);
        CHECK(base != 0 && base <= dat.mft_data_list.size());
        ModelLoadOptions o;
        o.wantGame = o.decodeTextures = o.resolveAnimImports = false;
        o.clothMeshes = true;
        const auto model = load_model_by_fileid(dat, m.file, o);
        CHECK(model != nullptr);
        if (!model) continue;
        std::string parts, sets;
        for (const ex::PartLook& l : ex::part_looks(*model).looks) parts += (parts.empty() ? "" : "|") + l.name;
        for (const ex::MaterialSet& s : ex::material_sets(read_entry(path, dat.mft_data_list[base - 1]), *tpl)) sets += (sets.empty() ? "" : "|") + s.name;
        std::printf("    %u  parts: %s  materials: %s\n", m.file, parts.c_str(), sets.c_str());
        CHECK_EQ(parts, std::string(m.parts));
        CHECK_EQ(sets, std::string(m.sets));
    }
}
