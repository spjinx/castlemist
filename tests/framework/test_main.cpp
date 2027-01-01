/// @file
/// @brief Test-runner entry point shared by every castlemist test executable.
///
/// Run by hand, an executable runs every case (or those its selectors pick), prints
/// one line per case and returns non-zero only when a case failed. A skip is not a
/// failure.
///
/// Command line (all optional):
///
///     cm_test_<layer>.exe [filter ...] [--group=<g> ...] [--exclude-group=<g> ...]
///                         [--exclude=<s> ...] [--require-match] [--list]
///
///   filter          run the cases whose "group.name" contains it (several: any of them)
///   --group=<g>     run the cases of group <g> exactly (a filter "dat." also matches
///                   "world_export_dat.x"; a group does not)
///   --exclude-group=<g>  never run group <g> (with no filter or --group: run all others)
///   --exclude=<s>   never run a case whose "group.name" contains <s>
///   --require-match fail when the selection matches no case, and when any one selector
///                   matches none: each filter and --group must pick a case that is not
///                   excluded, each --exclude-group and --exclude must name a case
///   --list          print every registered "group.name", one per line, and run nothing
///
/// An empty selector ("", --group=, ...) and an unknown "--" option are usage errors.
/// Before the gate work a second filter was ignored and an unknown "--x" was taken as a
/// filter; both changed deliberately (docs/testing.md).
///
/// Exit codes: 0 pass, 1 a case failed or a gate rule did, 2 usage error, 3 the gate could
/// not run (bad CM_TEST_GATE, a real-data variable set in the data-free gate, a process
/// setup that threw), 4 the gate report could not be written.
///
/// The verification gates (docs/testing.md) drive it through the environment:
///
///   CM_TEST_GATE=datafree|realdata
///       A skip whose kind the gate does not expect fails the run, and so does a
///       selection that matches no case (--require-match is implied). datafree accepts
///       SKIP_NO_DATA and SKIP_OPT_IN; realdata accepts only SKIP_OPT_IN. A plain SKIP()
///       is never expected. In datafree the real-data fixtures never look for their
///       inputs (gate_data_free()), and a set GW2_TEST_DAT, GW2_TEST_INDEX_DB,
///       GW2_TEST_TEMPLATE, GW2_TEST_EXE, GW2_BINK_DLL, GW2_TEST_ARCDPS_LOG,
///       GW2_TEST_ORACLE_EXE or GW2_TEST_ORACLE_TEMPLATE is an error.
///   CM_TEST_ALLOW_SKIPS=<kind>[,<kind>...]
///       More kinds the gate accepts (the runner's -AllowDeviceSkips sets "device").
///   CM_TEST_REPORT_DIR=<dir>
///       Write <dir>/<CM_TEST_NAME or layer>.json: every case with its status,
///       time and skip reason. It is rewritten after each case with verdict
///       "incomplete", so a run killed by a timeout still says how far it got.
///   CM_TEST_NAME=<name>
///       The CTest name, so two CTest entries of one executable keep separate reports.
///   CM_TEST_RUN_ID=<id>
///       Copied into the report, so the gate runner can tell this run's report from a
///       stale one left by another.

#include "test_framework.h"

#include "castlemist/core/end_process.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace castlemist::test {

std::vector<TestCase>& registry() {
    // Function-local so registration from other translation units' static
    // initialisers cannot race the vector's own construction.
    static std::vector<TestCase> cases;
    return cases;
}

std::vector<ProcessSetup>& process_setups() {
    static std::vector<ProcessSetup> setups;
    return setups;
}

namespace {

std::string os_message(unsigned long e) {
    return std::error_code(static_cast<int>(e), std::system_category()).message();
}

/// The waits of one publish: the first attempt is immediate, then 1, 2, 4 ...
/// up to 100 ms, each cut to what is left before @p deadline (R21 L1).
class ReportBackoff {
public:
    explicit ReportBackoff(std::chrono::steady_clock::time_point deadline) : deadline_(deadline) {}
    /// Sleep before the next attempt; false, without sleeping, when no time is left.
    bool again() {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline_ - std::chrono::steady_clock::now());
        if (left <= std::chrono::milliseconds(0)) return false;
        std::this_thread::sleep_for(std::min(left, std::chrono::milliseconds(next_)));
        next_ = std::min(next_ * 2, 100);
        return true;
    }

private:
    std::chrono::steady_clock::time_point deadline_;
    int next_ = 1;
};

#ifdef _WIN32
/// The NTSTATUS of the calling thread's last failed call (ntdll), which tells a
/// delete pending from a denial: Win32 maps both to ERROR_ACCESS_DENIED.
long last_nt_status() {
    using Fn = LONG(NTAPI*)();
    static const Fn fn = [] {
        HMODULE m = GetModuleHandleW(L"ntdll.dll");
        return m ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(m, "RtlGetLastNtStatus"))) : nullptr;
    }();
    return fn ? fn() : 0;
}
constexpr long kStDeletePending = static_cast<long>(0xC0000056L);

/// A refusal another process causes for a moment, read right after the failed call.
bool busy(DWORD e) {
    return e == ERROR_SHARING_VIOLATION || e == ERROR_LOCK_VIOLATION ||
           (e == ERROR_ACCESS_DENIED && last_nt_status() == kStDeletePending);
}

/// Why access denied renaming over @p to cannot pass by waiting, or "" when it
/// may: one DELETE open of it with full sharing, read by its error (R21 M4).
std::string permanent_denial(const std::filesystem::path& to) {
    const DWORD attrs = GetFileAttributesW(to.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & (FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_DIRECTORY)))
        return "the report path is a folder or read-only";
    const HANDLE h = CreateFileW(to.c_str(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h != INVALID_HANDLE_VALUE) {   // whatever refused has let go: retried, within the budget
        CloseHandle(h);
        return {};
    }
    const DWORD e = GetLastError();
    if (busy(e) || e == ERROR_FILE_NOT_FOUND) return {};
    return e == ERROR_ACCESS_DENIED ? "the report's permissions do not allow replacing it" : os_message(e);
}
#endif

} // namespace

bool replace_file_retrying(const std::filesystem::path& from, const std::filesystem::path& to,
                           std::chrono::milliseconds budget, std::string& error, const RefusalObserver& on_refused,
                           unsigned* attempts) {
    error.clear();
#ifdef _WIN32
    const auto t0 = std::chrono::steady_clock::now();
    ReportBackoff backoff(t0 + budget);
    for (;;) {
        if (attempts) ++*attempts;
        if (MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
        const DWORD e = GetLastError();
        std::string permanent;
        if (!busy(e)) permanent = e == ERROR_ACCESS_DENIED ? permanent_denial(to) : os_message(e);
        if (permanent.empty() && on_refused) on_refused(e);
        if (!permanent.empty() || !backoff.again()) {
            const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0);
            error = "renaming " + from.string() + " failed: " + os_message(e) +
                    (permanent == os_message(e) ? std::string()
                     : !permanent.empty()       ? " (" + permanent + ")"
                                                : " (still refused after " + std::to_string(waited.count()) + " ms)");
            return false;
        }
    }
#else
    (void)budget;
    (void)on_refused;
    if (attempts) ++*attempts;
    std::error_code ec;
    std::filesystem::rename(from, to, ec);
    if (!ec) return true;
    error = "renaming " + from.string() + " failed: " + ec.message();
    return false;
#endif
}

bool ReportFile::publish(const std::string& text, const RefusalObserver& on_refused) {
    attempts_ = 0;
    std::filesystem::path tmp = path_;
    tmp += ".tmp";
    // After a failure the run exits 4 whatever happens: one attempt, no waits.
    const std::chrono::milliseconds budget = error_.empty() ? budget_ : std::chrono::milliseconds(0);
    const auto t0 = std::chrono::steady_clock::now();
    const auto fail = [&](const std::string& why, bool remove_tmp) {
        std::string note;
        if (remove_tmp) {   // R21 L3: the staging file this publish wrote goes too
            std::error_code ec;
            std::filesystem::remove(tmp, ec);
            if (ec) note = "; the staging file " + tmp.string() + " was left (" + ec.message() + ")";
        }
        if (error_.empty()) error_ = why + note;
        return false;
    };
#ifdef _WIN32
    ReportBackoff backoff(t0 + budget);
    HANDLE h = INVALID_HANDLE_VALUE;
    for (;;) {
        ++attempts_;
        h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) break;
        const DWORD e = GetLastError();
        const bool transient = busy(e);
        if (transient && on_refused) on_refused(e);
        if (!transient || !backoff.again())
            return fail("writing " + tmp.string() + " failed: cannot open it: " + os_message(e) +
                            (transient ? " (still held by another program)" : std::string()),
                        false);
    }
    DWORD wrote = 0;
    const bool written = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &wrote, nullptr) && wrote == text.size();
    const DWORD we = written ? 0 : (GetLastError() ? GetLastError() : static_cast<DWORD>(ERROR_WRITE_FAULT));
    const bool closed = CloseHandle(h) != 0;
    const DWORD ce = closed ? 0 : GetLastError();
    if (!written || !closed)
        return fail("writing " + tmp.string() + " failed: " + os_message(written ? ce : we), true);
#else
    {
        ++attempts_;
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        f << text;
        f.close();
        if (!f) return fail("writing " + tmp.string() + " failed", true);
    }
#endif
    const auto left = std::max(std::chrono::milliseconds(0),
                               std::chrono::duration_cast<std::chrono::milliseconds>(t0 + budget - std::chrono::steady_clock::now()));
    std::string why;
    if (replace_file_retrying(tmp, path_, left, why, on_refused, &attempts_)) return true;
    return fail(why, true);
}

namespace {

/// Every variable a real-data fixture reads. The data-free gate refuses to run with one set.
/// tests/CMakeLists.txt reads this list to clear them in the gate self-tests.
constexpr const char* kDataVars[] = {"GW2_TEST_DAT", "GW2_TEST_INDEX_DB", "GW2_TEST_TEMPLATE",
                                     "GW2_TEST_EXE", "GW2_BINK_DLL", "GW2_TEST_ARCDPS_LOG",
                                     "GW2_TEST_ORACLE_EXE", "GW2_TEST_ORACLE_TEMPLATE"};

std::string env_or_empty(const char* name) {
    const char* v = std::getenv(name);
    return v ? std::string(v) : std::string();
}

/// The gate this process runs under ("" outside a gate). Read once.
const std::string& gate_mode() {
    static const std::string mode = env_or_empty("CM_TEST_GATE");
    return mode;
}

/// What one run selects and how it reports.
struct Options {
    std::string suite;                   // "dat" for cm_test_dat.exe
    std::vector<std::string> args;       // the command line after argv[0], as given
    std::vector<std::string> filters;    // substrings of "group.name"; any matches
    std::vector<std::string> groups;     // exact group names; any matches
    std::vector<std::string> excluded;   // exact group names never run
    std::vector<std::string> excluded_names;  // substrings of "group.name" never run
    bool require_match = false;
    bool list = false;
};

struct CaseResult {
    std::string name;
    const char* status = "pass";         // pass | fail | skip
    double ms = 0;
    std::string reason;                  // skip reason or failure message
    const char* kind = nullptr;          // skip kind
    bool expected = true;                // skip only
};

std::string json_escape(const std::string& s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                o += buf;
            } else {
                o.push_back(static_cast<char>(c));  // UTF-8 passes through
            }
        }
    }
    return o;
}

std::string q(const std::string& s) { return "\"" + json_escape(s) + "\""; }

/// A UTF-8 string as a path (std::filesystem::u8path is deprecated in C++20).
std::filesystem::path u8(const std::string& s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

std::string list_json(const std::vector<std::string>& v) {
    std::string o = "[";
    for (size_t i = 0; i < v.size(); ++i) o += (i ? "," : "") + q(v[i]);
    return o + "]";
}

std::string utc_now() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
    gmtime_s(&tm, &t);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

/// The JSON report (CM_TEST_REPORT_DIR). Written through a temporary file and a rename, so
/// a reader never sees half a report. A write that fails is remembered: run() then exits 4
/// rather than leave the runner reading an older report as if it were this run's.
///
/// The file itself is a ReportFile (test_framework.h): a virus scanner or the indexer holding
/// the report or its temporary file for a moment is waited out, other failures are not, and
/// the first failure stays (exit 4) even when a later write succeeds.
class Report {
public:
    Report(const Options& o, std::vector<std::string> expected_kinds)
        : opt_(o), expected_kinds_(std::move(expected_kinds)) {
        const std::string dir = env_or_empty("CM_TEST_REPORT_DIR");
        if (dir.empty()) return;
        std::string name = env_or_empty("CM_TEST_NAME");
        if (name.empty()) name = o.suite;
        std::error_code ec;
        std::filesystem::create_directories(u8(dir), ec);
        path_ = u8(dir) / u8(name + ".json");
        file_ = std::make_unique<ReportFile>(path_);
        test_name_ = name;
        run_id_ = env_or_empty("CM_TEST_RUN_ID");
        started_ = utc_now();
    }

    bool enabled() const { return !path_.empty(); }
    /// Why a write failed ("" when every write so far succeeded).
    const std::string& write_error() const { return file_ ? file_->error() : no_error_; }
    std::string path_string() const { return path_.string(); }

    void set_setups(std::vector<std::string> names) { setups_ = std::move(names); }

    void write(const std::vector<CaseResult>& cases, size_t registered, size_t matched, const char* verdict,
               const std::string& error, const std::string& running, double total_ms) {
        if (!enabled()) return;
        size_t passed = 0, failed = 0, skipped = 0, unexpected = 0;
        for (const CaseResult& c : cases) {
            if (std::strcmp(c.status, "pass") == 0) ++passed;
            else if (std::strcmp(c.status, "fail") == 0) ++failed;
            else {
                ++skipped;
                if (!c.expected) ++unexpected;
            }
        }
        std::string o = "{\n";
        o += "  \"schema\": \"castlemist.test-report/2\",\n";
        o += "  \"suite\": " + q(opt_.suite) + ",\n";
        o += "  \"test_name\": " + q(test_name_) + ",\n";
        o += "  \"run_id\": " + q(run_id_) + ",\n";
        o += "  \"gate\": " + q(gate_mode()) + ",\n";
        o += "  \"args\": " + list_json(opt_.args) + ",\n";
        o += "  \"filters\": " + list_json(opt_.filters) + ",\n";
        o += "  \"groups\": " + list_json(opt_.groups) + ",\n";
        o += "  \"excluded_groups\": " + list_json(opt_.excluded) + ",\n";
        o += "  \"excluded\": " + list_json(opt_.excluded_names) + ",\n";
        o += "  \"require_match\": " + std::string(opt_.require_match ? "true" : "false") + ",\n";
        o += "  \"expected_skip_kinds\": " + list_json(expected_kinds_) + ",\n";
        o += "  \"process_setups\": " + list_json(setups_) + ",\n";
        o += "  \"started_utc\": " + q(started_) + ",\n";
        o += "  \"duration_ms\": " + std::to_string(static_cast<long long>(total_ms)) + ",\n";
        o += "  \"verdict\": " + q(verdict) + ",\n";
        o += "  \"error\": " + q(error) + ",\n";
        o += "  \"running\": " + q(running) + ",\n";
        o += "  \"counts\": {\"registered\": " + std::to_string(registered) +
             ", \"matched\": " + std::to_string(matched) + ", \"run\": " + std::to_string(cases.size()) +
             ", \"passed\": " + std::to_string(passed) + ", \"failed\": " + std::to_string(failed) +
             ", \"skipped\": " + std::to_string(skipped) + ", \"skipped_unexpected\": " +
             std::to_string(unexpected) + "},\n";
        o += "  \"cases\": [";
        for (size_t i = 0; i < cases.size(); ++i) {
            const CaseResult& c = cases[i];
            o += i ? ",\n    " : "\n    ";
            o += "{\"name\": " + q(c.name) + ", \"status\": " + q(c.status) +
                 ", \"ms\": " + std::to_string(static_cast<long long>(c.ms));
            if (std::strcmp(c.status, "skip") == 0) {
                o += ", \"kind\": " + q(c.kind ? c.kind : "plain") + ", \"expected\": " +
                     (c.expected ? "true" : "false") + ", \"reason\": " + q(c.reason);
            } else if (std::strcmp(c.status, "fail") == 0) {
                o += ", \"message\": " + q(c.reason);
            }
            o += "}";
        }
        o += cases.empty() ? "]\n}\n" : "\n  ]\n}\n";

        file_->publish(o);
    }

private:
    const Options& opt_;
    std::vector<std::string> expected_kinds_;
    std::vector<std::string> setups_;
    std::filesystem::path path_;
    std::string test_name_;
    std::string run_id_;
    std::string started_;
    std::unique_ptr<ReportFile> file_;
    const std::string no_error_;
};

bool excluded(const Options& o, const TestCase& t, const std::string& full) {
    for (const std::string& g : o.excluded)
        if (g == t.group) return true;
    for (const std::string& s : o.excluded_names)
        if (full.find(s) != std::string::npos) return true;
    return false;
}

bool selected(const Options& o, const TestCase& t, const std::string& full) {
    if (excluded(o, t, full)) return false;
    if (o.filters.empty() && o.groups.empty()) return true;
    for (const std::string& f : o.filters)
        if (full.find(f) != std::string::npos) return true;
    for (const std::string& g : o.groups)
        if (g == t.group) return true;
    return false;
}

/// Under --require-match: every selector on its own must match something. A filter or
/// --group must pick a case that is not excluded; an exclusion must name a registered
/// case. Returns one message per selector that does not.
std::vector<std::string> dead_selectors(const Options& o, const std::vector<TestCase>& cases) {
    std::vector<std::string> out;
    auto any = [&](auto pred) {
        for (const TestCase& t : cases) {
            const std::string full = std::string(t.group) + "." + t.name;
            if (pred(t, full)) return true;
        }
        return false;
    };
    for (const std::string& f : o.filters)
        if (!any([&](const TestCase& t, const std::string& full) {
                return full.find(f) != std::string::npos && !excluded(o, t, full);
            }))
            out.push_back("the filter \"" + f + "\" matches no case that is not excluded");
    for (const std::string& g : o.groups)
        if (!any([&](const TestCase& t, const std::string& full) { return g == t.group && !excluded(o, t, full); }))
            out.push_back("--group=" + g + " matches no case that is not excluded");
    for (const std::string& g : o.excluded)
        if (!any([&](const TestCase& t, const std::string&) { return g == t.group; }))
            out.push_back("--exclude-group=" + g + " names no registered group");
    for (const std::string& s : o.excluded_names)
        if (!any([&](const TestCase&, const std::string& full) { return full.find(s) != std::string::npos; }))
            out.push_back("--exclude=" + s + " matches no registered case");
    return out;
}

std::vector<std::string> split_csv(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= s.size()) {
        size_t end = s.find(',', start);
        if (end == std::string::npos) end = s.size();
        std::string part = s.substr(start, end - start);
        if (!part.empty()) out.push_back(part);
        start = end + 1;
    }
    return out;
}

/// The last step of every run that writes a report: a write that failed anywhere
/// overrides the verdict with exit 4.
int finish(const Report& report, int code) {
    if (report.enabled() && !report.write_error().empty()) {
        std::printf("FAIL: the gate report %s could not be written (%s)\n", report.path_string().c_str(),
                    report.write_error().c_str());
        std::fflush(stdout);
        return 4;
    }
    return code;
}

int run(Options opt) {
    std::vector<TestCase>& cases = registry();
    std::stable_sort(cases.begin(), cases.end(), [](const TestCase& a, const TestCase& b) {
        int c = std::strcmp(a.group, b.group);
        return c != 0 ? c < 0 : std::strcmp(a.name, b.name) < 0;
    });

    if (opt.list) {
        for (const TestCase& t : cases) std::printf("%s.%s\n", t.group, t.name);
        std::fflush(stdout);
        return std::ferror(stdout) ? 1 : 0;
    }

    // ---- gate policy
    const std::string& gate = gate_mode();
    std::vector<std::string> expected_kinds;
    std::string error;
    if (gate == "datafree") {
        expected_kinds = {"data", "opt-in"};
        for (const char* v : kDataVars)
            if (!env_or_empty(v).empty())
                error += std::string(error.empty() ? "" : "; ") + v + " is set in the data-free gate";
    } else if (gate == "realdata") {
        expected_kinds = {"opt-in"};
    } else if (!gate.empty()) {
        error = "CM_TEST_GATE=" + gate + " is not datafree or realdata";
    }
    if (!gate.empty()) {
        opt.require_match = true;
        for (const std::string& k : split_csv(env_or_empty("CM_TEST_ALLOW_SKIPS")))
            if (std::find(expected_kinds.begin(), expected_kinds.end(), k) == expected_kinds.end())
                expected_kinds.push_back(k);
    }
    auto expected_kind = [&](const char* kind) {
        return gate.empty() || std::find(expected_kinds.begin(), expected_kinds.end(), kind) != expected_kinds.end();
    };

    Report report(opt, expected_kinds);
    std::vector<CaseResult> results;
    const auto t0 = std::chrono::steady_clock::now();
    auto since = [](std::chrono::steady_clock::time_point a) {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
    };

    size_t matched = 0;
    for (const TestCase& t : cases)
        if (selected(opt, t, std::string(t.group) + "." + t.name)) ++matched;

    if (!error.empty()) {
        std::printf("gate error: %s\n", error.c_str());
        report.write(results, cases.size(), matched, "error", error, "", since(t0));
        return finish(report, 3);
    }

    // ---- process setups (CM_TEST_PROCESS_SETUP), once, before the first case
    std::vector<std::string> setup_names;
    for (const ProcessSetup& s : process_setups()) {
        setup_names.push_back(s.name);
        try {
            s.fn();
        } catch (const Failure& f) {
            error = std::string("process setup ") + s.name + " failed: " + f.message;
        } catch (const std::exception& e) {
            error = std::string("process setup ") + s.name + " threw: " + e.what();
        } catch (...) {
            error = std::string("process setup ") + s.name + " threw";
        }
        if (!error.empty()) break;
    }
    report.set_setups(setup_names);
    if (!error.empty()) {
        std::printf("gate error: %s\n", error.c_str());
        report.write(results, cases.size(), matched, "error", error, "", since(t0));
        return finish(report, 3);
    }

    int passed = 0, failed = 0, skipped = 0, unexpected = 0;
    const char* group = nullptr;

    for (const TestCase& t : cases) {
        std::string full = std::string(t.group) + "." + t.name;
        if (!selected(opt, t, full)) continue;

        if (!group || std::strcmp(group, t.group) != 0) {
            group = t.group;
            std::printf("\n[%s]\n", group);
        }
        report.write(results, cases.size(), matched, "incomplete", "", full, since(t0));

        CaseResult r;
        r.name = full;
        const auto c0 = std::chrono::steady_clock::now();
        try {
            t.fn();
            r.ms = since(c0);
            std::printf("  ok    %s\n", t.name);
            ++passed;
        } catch (const Skipped& s) {
            r.ms = since(c0);
            r.status = "skip";
            r.reason = s.reason;
            r.kind = skip_kind_name(s.kind);
            r.expected = expected_kind(r.kind);
            if (r.expected) {
                std::printf("  skip  %s  (%s)\n", t.name, s.reason.c_str());
            } else {
                std::printf("  skip  %s  (%s)  [UNEXPECTED: a %s skip fails the %s gate]\n", t.name,
                            s.reason.c_str(), r.kind, gate.c_str());
                ++unexpected;
            }
            ++skipped;
        } catch (const Failure& f) {
            r.ms = since(c0);
            r.status = "fail";
            r.reason = f.message;
            std::printf("  FAIL  %s\n      %s\n", t.name, f.message.c_str());
            ++failed;
        } catch (const std::exception& e) {
            r.ms = since(c0);
            r.status = "fail";
            r.reason = std::string("unexpected exception: ") + e.what();
            std::printf("  FAIL  %s\n      unexpected exception: %s\n", t.name, e.what());
            ++failed;
        } catch (...) {
            r.ms = since(c0);
            r.status = "fail";
            r.reason = "unexpected non-standard exception";
            std::printf("  FAIL  %s\n      unexpected non-standard exception\n", t.name);
            ++failed;
        }
        results.push_back(std::move(r));
        std::fflush(stdout);  // a run killed by a CTest timeout still shows how far it got
    }

    std::printf("\n%d passed, %d failed, %d skipped\n", passed, failed, skipped);

    const bool zero_match = opt.require_match && matched == 0;
    if (zero_match) {
        std::string sel;
        for (const std::string& f : opt.filters) sel += " \"" + f + "\"";
        for (const std::string& g : opt.groups) sel += " --group=" + g;
        for (const std::string& g : opt.excluded) sel += " --exclude-group=" + g;
        for (const std::string& s : opt.excluded_names) sel += " --exclude=" + s;
        error = "the selection" + sel + " matches no case of " + std::to_string(cases.size());
        std::printf("FAIL: %s\n", error.c_str());
    }
    const std::vector<std::string> dead = opt.require_match ? dead_selectors(opt, cases) : std::vector<std::string>{};
    for (const std::string& d : dead) {
        error += std::string(error.empty() ? "" : "; ") + d;
        std::printf("FAIL: %s\n", d.c_str());
    }
    if (unexpected) {
        error += std::string(error.empty() ? "" : "; ") + std::to_string(unexpected) + " unexpected skip(s) in the " +
                 gate + " gate";
        std::printf("FAIL: %d unexpected skip(s) in the %s gate\n", unexpected, gate.c_str());
    }
    const bool ok = failed == 0 && unexpected == 0 && !zero_match && dead.empty();
    report.write(results, cases.size(), matched, ok ? "pass" : "fail", error, "", since(t0));
    std::fflush(stdout);
    return finish(report, ok ? 0 : 1);
}

std::string suite_of(const char* argv0) {
    std::string s = std::filesystem::path(argv0 ? argv0 : "").stem().string();
    if (s.rfind("cm_test_", 0) == 0) s = s.substr(8);
    return s;
}

} // namespace

bool gate_data_free() { return gate_mode() == "datafree"; }

int run_all(const char* filter) {
    Options o;
    if (filter && *filter) o.filters.push_back(filter);
    return run(o);
}

} // namespace castlemist::test

int main(int argc, char** argv) {
    castlemist::test::Options o;
    o.suite = castlemist::test::suite_of(argc > 0 ? argv[0] : nullptr);
    auto value = [](const std::string& a, size_t prefix, std::vector<std::string>& into) {
        if (a.size() == prefix) {
            std::printf("empty value for %s\n", a.c_str());
            return false;
        }
        into.push_back(a.substr(prefix));
        return true;
    };
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        o.args.push_back(a);
        bool ok = true;
        if (a == "--list") o.list = true;
        else if (a == "--require-match") o.require_match = true;
        else if (a.rfind("--group=", 0) == 0) ok = value(a, 8, o.groups);
        else if (a.rfind("--exclude-group=", 0) == 0) ok = value(a, 16, o.excluded);
        else if (a.rfind("--exclude=", 0) == 0) ok = value(a, 10, o.excluded_names);
        else if (a.rfind("--", 0) == 0) {
            std::printf("unknown option %s\n", a.c_str());
            ok = false;
        } else if (a.empty()) {
            std::printf("empty filter (argument %d)\n", i);
            ok = false;
        } else o.filters.push_back(a);
        if (!ok) return 2;
    }
    // Threads of a tool that a test has closed may still run.
    castlemist::core::end_process(castlemist::test::run(o));
}
