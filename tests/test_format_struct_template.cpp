/// @file
/// @brief castlemist::tpl::auto_load_candidates: the places auto_load() looks, which
///        Tools > Set up castlemist also writes a generated template to.

#include "test_framework.h"

#include "castlemist/format/struct_template.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

CM_TEST(struct_template, auto_load_candidates_start_beside_the_exe) {
    const std::vector<std::string> c = castlemist::tpl::auto_load_candidates();
    CHECK(c.size() >= 2);
    if (c.empty()) return;
    // Exe-relative first (absolute: "X:\..."), the working-directory ones after.
    CHECK(c.front().size() > 2 && c.front()[1] == ':');
    CHECK(c.front().ends_with("\\gw2_packfile.json"));
    CHECK(c.back() == "gw2_packfile.json");
    // The repository's dumps\packfile\ from build/<preset>/bin/, where the setup window prefers to write.
    const bool has_dumps = std::any_of(c.begin(), c.end(), [](const std::string& s) {
        return s.find("..\\..\\..\\dumps\\packfile\\gw2_packfile.json") != std::string::npos;
    });
    CHECK(has_dumps);
}

CM_TEST(struct_template, preferred_location_is_first_and_can_be_reset) {
    using namespace castlemist::tpl;
    const auto automatic = auto_load_candidates();
    struct Restore {
        ~Restore() { set_preferred_path({}); }
    } restore;

    const std::string preferred = "D:\\Custom game data\\template.json";
    set_preferred_path(preferred);
    const auto chosen = auto_load_candidates();
    CHECK_EQ(chosen.size(), automatic.size() + 1);
    CHECK_EQ(chosen.front(), preferred);
    CHECK(std::equal(automatic.begin(), automatic.end(), chosen.begin() + 1));

    set_preferred_path({});
    CHECK(auto_load_candidates() == automatic);
}

CM_TEST(struct_template, available_finds_the_file_without_parsing_it) {
    using namespace castlemist::tpl;
    if (get()) return;  // another test in this binary already loaded one
    struct Restore {
        std::filesystem::path file;
        ~Restore() {
            set_preferred_path({});
            std::error_code ec;
            std::filesystem::remove(file, ec);
        }
    } restore;
    restore.file = std::filesystem::temp_directory_path() / "cm_tpl_available_test.json";
    { std::ofstream(restore.file) << "{ not json"; }
    set_preferred_path(restore.file.string());
    CHECK(available());
    // Nothing was parsed (the file would not have parsed anyway).
    CHECK(get() == nullptr);
}
