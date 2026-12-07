/// @file
/// @brief The harness's gate rules on cases that skip by each kind (docs/testing.md).
///
/// tests/CMakeLists.txt runs this executable under each gate with a chosen selection and
/// checks the exit code and the harness's message: a data skip passes the data-free gate
/// and fails the Real Data gate, a plain skip fails both, an opt-in skip passes both, a
/// selection (or any one selector) that matches no case fails any gate while a hand run
/// stays as it was, a process setup that fails is an error, and a report that cannot be
/// written exits 4.

#include "test_framework.h"

#include <cstdlib>

// Fails only when CM_SELFTEST_FAIL_SETUP is set (gate_selftest_datafree_setup_failure_is_an_error).
CM_TEST_PROCESS_SETUP(fails_when_asked) {
    const char* v = std::getenv("CM_SELFTEST_FAIL_SETUP");
    if (v && *v) ::castlemist::test::fail(__FILE__, __LINE__, "synthetic: CM_SELFTEST_FAIL_SETUP is set");
}

CM_TEST(pass, passes) { CHECK(true); }

CM_TEST(data, skips_for_absent_data) { SKIP_NO_DATA("synthetic: no Gw2.dat"); }

CM_TEST(device, skips_for_absent_device) { SKIP_NO_DEVICE("synthetic: no window"); }

CM_TEST(optin, skips_unless_asked) { SKIP_OPT_IN("synthetic: set CM_SELFTEST_OPT_IN"); }

CM_TEST(plain, skips_plainly) { SKIP("synthetic: the fixture did not build"); }
