/// @file
/// @brief Prop and weather sounds (content types 108 and 266) on a real Gw2.dat, read by
///        `gw2dat_cli map-sounds`: a torch, a waterfall, and a map with no prop sound.
///
/// Needs GW2_TEST_DAT, GW2_TEST_TEMPLATE and GW2_TEST_INDEX_DB (the content packs are found
/// through the index); skips without them.

#include "test_framework.h"

#include "nlohmann/json.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#ifdef CM_GW2DAT_CLI
namespace {

using nlohmann::json;

json map_sounds(uint32_t mapFileId) {
    if (::castlemist::test::gate_data_free()) SKIP_NO_DATA("data-free gate");
    const char* dat = std::getenv("GW2_TEST_DAT");
    const char* tpl = std::getenv("GW2_TEST_TEMPLATE");
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!dat || !*dat || !tpl || !*tpl || !idx || !*idx)
        SKIP_NO_DATA("needs GW2_TEST_DAT, GW2_TEST_TEMPLATE and GW2_TEST_INDEX_DB");
    // cmd /c strips one pair of outer quotes: wrap the whole line in one more.
    const std::string cmd = "\"\"" + std::string(CM_GW2DAT_CLI) + "\" map-sounds --dat \"" + dat + "\" --template \"" +
                            tpl + "\" --index \"" + idx + "\" --file-id " + std::to_string(mapFileId) + " 2>NUL\"";
    std::string out;
    FILE* p = _popen(cmd.c_str(), "rb");
    CHECK(p != nullptr);
    if (!p) return json::object();
    char buf[65536];
    for (size_t n; (n = std::fread(buf, 1, sizeof buf, p)) > 0;) out.append(buf, n);
    CHECK_EQ(_pclose(p), 0);
    json j = json::parse(out, nullptr, false);
    CHECK(j.is_object());
    return j.is_object() ? j : json::object();
}

/// Whether @p script has a looping sound called @p name with a file.
bool loops(const json& j, uint32_t script, const char* name) {
    for (const json& s : j.value("scripts", json::array())) {
        if (s.value("script", 0u) != script) continue;
        for (const json& x : s.value("sounds", json::array()))
            if (x.value("name", "") == name && x.value("loopMode", 0) == 1 && x.value("files", 0) > 0) return true;
    }
    return false;
}

/// How many props of @p model are tied to @p script.
int uses(const json& j, uint32_t script, uint32_t model) {
    return j.value("modelsByScript", json::object()).value(std::to_string(script), json::object())
            .value(std::to_string(model), 0);
}

} // namespace

// Map 191000: torch model 72618 burns ("fire"), waterfall model 1011430 roars ("riverfalls").
CM_TEST(map_sounds_dat, torch_and_waterfall) {
    const json j = map_sounds(191000);
    CHECK(j.value("emitters", 0) > 0);
    CHECK(uses(j, 3728929, 72618) > 0);
    CHECK(loops(j, 3728929, "fire"));
    CHECK(uses(j, 1188090, 1011430) > 0);
    CHECK(loops(j, 1188090, "riverfalls"));
}

// The Clock Tower 506739: no prop sound; rain in two env blocks, each with its script.
CM_TEST(map_sounds_dat, map_without_prop_sounds) {
    const json j = map_sounds(506739);
    CHECK_EQ(j.value("emitters", -1), 0);
    bool light = false, heavy = false;
    for (const json& w : j.value("weather", json::array())) {
        light = light || (w.value("token", "") == "rainlight" && w.value("script", 0u) == 42799);
        heavy = heavy || (w.value("token", "") == "rainheavy" && w.value("script", 0u) == 42803);
    }
    CHECK(light);
    CHECK(heavy);
}
#endif
