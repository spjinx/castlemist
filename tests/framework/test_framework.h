/// @file
/// @brief A ~200-line test framework with no dependencies beyond the standard library.
///
/// castlemist is built with a bare MinGW toolchain and no package manager, so
/// pulling in GoogleTest or Catch2 would mean one more checkout under external/
/// for very little. The needs here are modest -- assert, group, report, filter,
/// skip -- so the framework is local.
///
/// Usage:
/// @code
/// #include "test_framework.h"
/// #include "castlemist/core/bytes.h"
///
/// CM_TEST(bytes, u32_is_little_endian) {
///     const uint8_t raw[] = {0x78, 0x56, 0x34, 0x12};
///     castlemist::core::Bytes b(raw, sizeof raw);
///     CHECK_EQ(b.u32(0), 0x12345678u);
/// }
/// @endcode
///
/// Every test executable links `test_main.cpp`, which runs the registry and
/// returns a non-zero exit code on the first failing suite. Pass a substring on
/// the command line to run only matching tests.

#pragma once

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::test {

/// @brief Thrown by the CHECK_* macros; carries the already-formatted message.
struct Failure {
    std::string message;
};

/// @brief Why a skip happened, which decides whether a verification gate accepts it
///        (docs/testing.md). Outside a gate every kind is just "skipped".
enum class SkipKind {
    Plain,   ///< SKIP(): a skip no gate expects (drift, a fixture that did not build, ...)
    NoData,  ///< SKIP_NO_DATA(): a real-data input (Gw2.dat, index, template, exe, Bink DLL) is absent
    Device,  ///< SKIP_NO_DEVICE(): no window or no D3D11 device on this machine
    OptIn,   ///< SKIP_OPT_IN(): a run that only happens when its own variable asks for it
};

/// @brief Stable name of @p k, as written to the gate's JSON report.
inline const char* skip_kind_name(SkipKind k) {
    switch (k) {
    case SkipKind::NoData: return "data";
    case SkipKind::Device: return "device";
    case SkipKind::OptIn: return "opt-in";
    case SkipKind::Plain: break;
    }
    return "plain";
}

/// @brief Thrown by SKIP() and its kinds; reports the test as skipped rather than failed.
struct Skipped {
    std::string reason;
    SkipKind kind = SkipKind::Plain;
};

/// @brief True when the run is the data-free gate (CM_TEST_GATE=datafree).
///
/// Real-data fixtures must not even look for their inputs then: clearing the
/// GW2_TEST_* variables is not enough, because the lookups fall back to the
/// default Steam install, to dumps/ found by climbing from the build tree and to
/// a Bink DLL beside the exe. Each lookup returns "absent" first when this is true.
bool gate_data_free();

/// @brief One registered test case.
struct TestCase {
    const char* group;
    const char* name;
    void (*fn)();
};

/// @brief The process-wide registry. Defined in test_main.cpp.
std::vector<TestCase>& registry();

/// @brief Static-initialiser helper used by CM_TEST.
struct Registrar {
    Registrar(const char* group, const char* name, void (*fn)()) {
        registry().push_back(TestCase{group, name, fn});
    }
};

/// @brief A function the runner calls once per process, after main() has started and
///        before the first case (not for --list). Registered by CM_TEST_PROCESS_SETUP.
struct ProcessSetup {
    const char* name;
    void (*fn)();
};

/// @brief Every CM_TEST_PROCESS_SETUP in this executable. Defined in test_main.cpp.
std::vector<ProcessSetup>& process_setups();

/// @brief Static-initialiser helper used by CM_TEST_PROCESS_SETUP.
struct SetupRegistrar {
    SetupRegistrar(const char* name, void (*fn)()) { process_setups().push_back(ProcessSetup{name, fn}); }
};

/// @brief Run every registered test whose "group.name" contains @p filter.
/// @return Process exit code: 0 when nothing failed.
///
/// main() in test_main.cpp parses more than one filter, `--group=`, `--list` and
/// the gate variables; this entry point keeps the original one-filter behaviour.
int run_all(const char* filter);

// ---------------------------------------------------------------- formatting

inline std::string show(const std::string& v) { return "\"" + v + "\""; }
inline std::string show(const char* v) { return v ? std::string("\"") + v + "\"" : "(null)"; }
inline std::string show(bool v) { return v ? "true" : "false"; }
inline std::string show(std::nullptr_t) { return "nullptr"; }

inline std::string show(const std::wstring& v) {
    // Tests only ever compare ASCII-ish wide strings; escape the rest as \xNNNN
    // so a failure message stays printable on a code-page-935 console.
    std::string s = "L\"";
    for (wchar_t c : v) {
        if (c >= 0x20 && c < 0x7F) {
            s.push_back(static_cast<char>(c));
        } else {
            char buf[16];
            std::snprintf(buf, sizeof buf, "\\x%04X", static_cast<unsigned>(c));
            s += buf;
        }
    }
    return s + "\"";
}
inline std::string show(const wchar_t* v) { return v ? show(std::wstring(v)) : "(null)"; }

/// @brief Byte buffers print as a length plus a short hex head, never in full:
///        a mismatched decode is megabytes long and the first difference is
///        almost always in the first few bytes.
inline std::string show(const std::vector<unsigned char>& v) {
    std::string s = std::to_string(v.size()) + " bytes [";
    const size_t shown = v.size() < 12 ? v.size() : 12;
    for (size_t i = 0; i < shown; ++i) {
        char buf[8];
        std::snprintf(buf, sizeof buf, i ? " %02X" : "%02X", v[i]);
        s += buf;
    }
    return s + (shown < v.size() ? " ...]" : "]");
}

template <typename T>
std::string show(const T& v) {
    return std::to_string(v);
}

/// @brief Called with the Win32 error of each refusal a retry loop below treats as
/// transient, before it waits (or gives up): a test seam (R21 L2).
using RefusalObserver = std::function<void(unsigned long error)>;

/// @brief Move @p from over @p to (replacing it), as the gate report is published.
///
/// Windows: MoveFileExW(MOVEFILE_REPLACE_EXISTING). Only a refusal another
/// process causes for a moment is retried (R21 M4): a sharing or lock
/// violation (a virus scanner or the indexer holding the report or its
/// temporary file just written), a delete pending (by its NTSTATUS), and an
/// access denied that a DELETE probe of @p to puts down to a handle (sharing)
/// or that it cannot explain (bounded by the same budget). A folder or a
/// read-only file at @p to, a probe refused by permissions and any other error
/// fail at once. The first attempt is immediate; the waits back off from 1 to
/// 100 ms, each cut to what is left of @p budget (R21 L1). False with @p error
/// ("renaming <from> failed: <why>") when it did not happen; @p from is then
/// left for the caller. @p attempts, when given, is increased by each rename
/// tried. Elsewhere: one rename.
bool replace_file_retrying(const std::filesystem::path& from, const std::filesystem::path& to,
                           std::chrono::milliseconds budget, std::string& error,
                           const RefusalObserver& on_refused = {}, unsigned* attempts = nullptr);

/// @brief The gate report's file (CM_TEST_REPORT_DIR/<name>.json), published whole.
///
/// publish() writes the text to `<path>.tmp` and renames it over the report, so
/// a reader never sees half a report. A virus scanner or the indexer may hold
/// either file for a moment (the report is rewritten after every case): the
/// opening of the temporary file and the rename wait that out, within one
/// budget for the whole publish (replace_file_retrying's policy; the write and
/// close of the temporary file are never retried). A temporary file that
/// cannot be opened for another reason (its folder is a file or missing, a
/// folder or a denied file at its name), a write or close that fails (a full
/// disk) and a rename that can never succeed fail at once, with the OS's
/// reason. After a failure the temporary file is removed when it was written
/// (R21 L3); when that fails too, the error names it.
///
/// The first failure is kept (error()): the run exits 4 even when a later
/// publish succeeds, since the runner may have read an older report meanwhile.
/// After it, every publish makes a single attempt (no waits), so a report that
/// stays locked costs its wait once, not once per case.
class ReportFile {
public:
    explicit ReportFile(std::filesystem::path path,
                        std::chrono::milliseconds budget = std::chrono::milliseconds(2000))
        : path_(std::move(path)), budget_(budget) {}
    /// True when @p text is now the report.
    bool publish(const std::string& text, const RefusalObserver& on_refused = {});
    /// The first failure ("" while none).
    const std::string& error() const { return error_; }
    /// Attempts the last publish() made, opening the temporary file and renaming.
    unsigned attempts() const { return attempts_; }
    const std::filesystem::path& path() const { return path_; }

private:
    std::filesystem::path path_;
    std::chrono::milliseconds budget_;
    std::string error_;
    unsigned attempts_ = 0;
};

/// @brief Raise a Failure with file/line context.
[[noreturn]] inline void fail(const char* file, int line, const std::string& what) {
    throw Failure{std::string(file) + ":" + std::to_string(line) + "\n      " + what};
}

} // namespace castlemist::test

// --------------------------------------------------------------------- macros

/// @brief Define and register a test case.
/// @param group Suite name (usually the module under test).
/// @param name  Test name; must be a valid identifier.
#define CM_TEST(group, name)                                      \
    static void cm_test_##group##_##name();                       \
    static ::castlemist::test::Registrar cm_reg_##group##_##name( \
        #group, #name, &cm_test_##group##_##name);                \
    static void cm_test_##group##_##name()

/// @brief Define a function run once per process before the first case, for state every
///        case of an executable must share (a data-free guard that no case can forget).
///        Unlike a static initialiser it runs after every library global is constructed.
///        One that throws stops the run as an error.
#define CM_TEST_PROCESS_SETUP(name)                                       \
    static void cm_setup_##name();                                        \
    static ::castlemist::test::SetupRegistrar cm_setup_reg_##name(        \
        #name, &cm_setup_##name);                                         \
    static void cm_setup_##name()

/// @brief Assert that @p expr is true.
#define CHECK(expr)                                                                             \
    do {                                                                                        \
        if (!(expr)) ::castlemist::test::fail(__FILE__, __LINE__, "CHECK(" #expr ") is false"); \
    } while (0)

/// @brief Assert that @p expr is false.
#define CHECK_FALSE(expr)                                                                         \
    do {                                                                                          \
        if (expr) ::castlemist::test::fail(__FILE__, __LINE__, "CHECK_FALSE(" #expr ") is true"); \
    } while (0)

/// @brief Assert `a == b`, printing both values on failure.
///
/// The two are arguments of a call, not references of a block: `f().list.at(0)` lives as long as
/// f()'s result, and that ends with the statement that made it.
#define CHECK_EQ(a, b)                                                              \
    do {                                                                            \
        [](const auto& _a, const auto& _b) {                                        \
            if (!(_a == _b))                                                        \
                ::castlemist::test::fail(__FILE__, __LINE__,                        \
                            std::string(#a " == " #b "\n      left  = ") +          \
                                ::castlemist::test::show(_a) + "\n      right = " + \
                                ::castlemist::test::show(_b));                      \
        }((a), (b));                                                                \
    } while (0)

/// @brief Assert `a != b`.
#define CHECK_NE(a, b)                                                       \
    do {                                                                     \
        [](const auto& _a, const auto& _b) {                                 \
            if (_a == _b)                                                    \
                ::castlemist::test::fail(__FILE__, __LINE__,                 \
                                std::string(#a " != " #b " but both are ") + \
                                    ::castlemist::test::show(_a));           \
        }((a), (b));                                                         \
    } while (0)

/// @brief Assert `|a - b| <= tol` for floating-point values.
#define CHECK_NEAR(a, b, tol)                                                       \
    do {                                                                            \
        double _a = static_cast<double>(a);                                         \
        double _b = static_cast<double>(b);                                         \
        double _t = static_cast<double>(tol);                                       \
        double _d = _a > _b ? _a - _b : _b - _a;                                    \
        if (!(_d <= _t))                                                            \
            ::castlemist::test::fail(__FILE__, __LINE__,                            \
                            std::string(#a " ~= " #b "\n      left  = ") +          \
                                ::castlemist::test::show(_a) + "\n      right = " + \
                                ::castlemist::test::show(_b) + "\n      delta = " + \
                                ::castlemist::test::show(_d));                      \
    } while (0)

/// @brief Abandon the current test, reporting it as skipped (missing fixture, no dat, ...).
#define SKIP(reason) \
    throw ::castlemist::test::Skipped { reason }

/// @brief Skip because a real-data input is absent (no Gw2.dat, index, struct template,
///        client exe at GW2_TEST_EXE, Bink DLL or arcdps log at GW2_TEST_ARCDPS_LOG).
///        Expected by the data-free gate, unexpected in the Real Data gate.
#define SKIP_NO_DATA(reason) \
    throw ::castlemist::test::Skipped { reason, ::castlemist::test::SkipKind::NoData }

/// @brief Skip because this machine has no window station or no D3D11 device (not even
///        WARP). Unexpected in every gate unless the runner allows device skips.
#define SKIP_NO_DEVICE(reason) \
    throw ::castlemist::test::Skipped { reason, ::castlemist::test::SkipKind::Device }

/// @brief Skip a run that its own opt-in variable did not ask for (a smoke export, a
///        measurement). Expected in every gate.
#define SKIP_OPT_IN(reason) \
    throw ::castlemist::test::Skipped { reason, ::castlemist::test::SkipKind::OptIn }
