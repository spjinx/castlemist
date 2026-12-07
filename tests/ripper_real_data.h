#pragma once
/// @file
/// @brief The one fixture every real-data ripper test starts with (R11-6): the dat from
///        GW2_TEST_DAT, and the struct template loaded once per process -- GW2_TEST_TEMPLATE
///        first, then the usual locations (tpl::auto_load). Each test calls it itself, so a
///        test run alone (a name filter, ctest -R) has the same setup as a full run, never
///        one an earlier test happened to leave behind.

#include "test_framework.h"

#include "castlemist/format/struct_template.h"

#include <cstdlib>
#include <string>

namespace castlemist::test_ripper {

/// Why the template could not be loaded ("" when it is loaded). Tried once per process.
inline const std::string& real_data_template_error() {
    static const std::string error = [] {
        const char* env = std::getenv("GW2_TEST_TEMPLATE");
        if (env && *env) {  // configured explicitly: it must load
            std::string err;
            if (castlemist::tpl::load_from_file(env, err)) return std::string();
            return "GW2_TEST_TEMPLATE=" + std::string(env) + " could not be loaded: " + err;
        }
        if (castlemist::tpl::get() || castlemist::tpl::auto_load()) return std::string();
        return std::string("no struct template found: set GW2_TEST_TEMPLATE to gw2_packfile.json");
    }();
    return error;
}

/// The real Gw2.dat (GW2_TEST_DAT), with the struct template loaded. Skips without a dat or
/// without any template; fails when GW2_TEST_TEMPLATE names one that does not load.
inline const char* real_dat() {
    if (::castlemist::test::gate_data_free()) SKIP_NO_DATA("set GW2_TEST_DAT to run against a real Gw2.dat");
    const char* dat = std::getenv("GW2_TEST_DAT");
    if (!dat || !*dat) SKIP_NO_DATA("set GW2_TEST_DAT to run against a real Gw2.dat");
    const std::string& err = real_data_template_error();
    if (!err.empty()) {
        const char* env = std::getenv("GW2_TEST_TEMPLATE");
        if (env && *env) ::castlemist::test::fail(__FILE__, __LINE__, err);
        SKIP_NO_DATA(err);
    }
    return dat;
}

} // namespace castlemist::test_ripper
