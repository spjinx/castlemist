/// @file
/// @brief Tests for write_atomic (contract K8a): new file, replace, binary
///        bytes, long paths, failures that leave the target intact and no
///        temporary file behind, and concurrent writers.

#include "test_framework.h"
#include "fs_sandbox.h"

#include "castlemist/core/write_atomic.h"
#include "long_path.h"
#include "owned_dir.h"
#include "transient_lock.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <sddl.h>
#endif

using castlemist::core::write_atomic;
namespace fs = std::filesystem;

namespace {

std::string read_all(const fs::path& p) {
    std::ifstream f(castlemist::exportgltf::long_path(p), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

/// Entries of @p dir (names), to prove no temporary file is left behind.
std::vector<std::string> names_in(const fs::path& dir) {
    // list_entries, not directory_iterator: past MAX_PATH the latter lists the current folder (B02-F01).
    std::vector<fs::path> entries;
    std::error_code ec;
    castlemist::exportgltf::list_entries(dir, entries, ec);
    std::vector<std::string> out;
    for (const fs::path& e : entries) out.push_back(e.filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

} // namespace

// R24 L3: every case of this executable runs under bounded waits by default --
// the setup and recovery exports (sky_to and the like) and every DirHandle
// call that passes no budget -- so a real scanner holding a file cannot stall
// one call for the production 30 s, and a few such stalls the serial suite
// toward its 120 s CTest timeout. Seconds, not milliseconds: the gates run at
// -Jobs 8 under a real scanner, and 2 s per operation, 10 s per export, was
// enough there before (fs-transient). The seam is thread-local and the cases
// run on this thread; none runs an export on a thread of its own. The
// production values have their own case
// (writeatomic.wait_defaults_are_thirty_seconds), and the cases that hold a
// file on purpose shorten the limits further.
CM_TEST_PROCESS_SETUP(bounded_waits) {
    using namespace std::chrono_literals;
    static const castlemist::exportgltf::WaitSeam seam{{3000ms, 10000ms}, {}, {}};
    castlemist::exportgltf::swap_wait_seam_for_tests(&seam);
}

CM_TEST(writeatomic, creates_a_new_file) {
    const castlemist::test::FsSandbox sb("write_atomic", "new");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "a.json", std::string_view("{\"x\":1}\n"), err));
    CHECK(err.empty());
    CHECK_EQ(read_all(d / "a.json"), std::string("{\"x\":1}\n"));
    CHECK_EQ(names_in(d).size(), size_t(1));
    fs::remove_all(d);
    CHECK(sb.intact());
}

// R12: no_replace creates a target that does not exist, and leaves one that does exactly as it
// is (the write fails at the Replace step, its temporary file removed).
CM_TEST(writeatomic, no_replace_never_replaces_an_existing_file) {
    const castlemist::test::FsSandbox sb("write_atomic", "no_replace");
    const fs::path& d = sb.dir;
    castlemist::core::WriteAtomicOptions opts;
    opts.no_replace = true;
    std::string err;
    bool published = true;
    CHECK(write_atomic(d / "a.txt", std::string_view("first"), err, opts, &published));
    CHECK(published);
    CHECK_EQ(read_all(d / "a.txt"), std::string("first"));
    CHECK_FALSE(write_atomic(d / "a.txt", std::string_view("second"), err, opts, &published));
    CHECK_FALSE(published);
    CHECK(err.find("cannot replace") != std::string::npos);
    CHECK_EQ(read_all(d / "a.txt"), std::string("first"));
    CHECK_EQ(names_in(d).size(), size_t(1));   // no temporary file left
    fs::remove_all(d);
    CHECK(sb.intact());
}

CM_TEST(writeatomic, replaces_an_existing_file_shorter_or_longer) {
    const castlemist::test::FsSandbox sb("write_atomic", "replace");
    const fs::path& d = sb.dir;
    { std::ofstream(d / "a.txt", std::ios::binary) << "a much longer previous content"; }
    std::string err;
    CHECK(write_atomic(d / "a.txt", std::string_view("new"), err));
    CHECK_EQ(read_all(d / "a.txt"), std::string("new"));
    CHECK(write_atomic(d / "a.txt", std::string_view("newer and longer than before"), err));
    CHECK_EQ(read_all(d / "a.txt"), std::string("newer and longer than before"));
    CHECK(write_atomic(d / "a.txt", std::string_view(), err));   // empty is a valid content
    CHECK(fs::exists(d / "a.txt"));
    CHECK_EQ(fs::file_size(d / "a.txt"), uintmax_t(0));
    CHECK_EQ(names_in(d).size(), size_t(1));
    fs::remove_all(d);
    CHECK(sb.intact());
}

CM_TEST(writeatomic, bytes_are_written_as_given) {
    const castlemist::test::FsSandbox sb("write_atomic", "binary");
    const fs::path& d = sb.dir;
    std::vector<unsigned char> bytes;
    for (int i = 0; i < 4096; ++i) bytes.push_back(static_cast<unsigned char>(i * 7));
    bytes[10] = '\r';
    bytes[11] = '\n';
    bytes[12] = 0;
    bytes[13] = 0x1A;   // Ctrl-Z ends a text-mode read on Windows
    std::string err;
    CHECK(write_atomic(d / "b.bin", bytes.data(), bytes.size(), err));
    const std::string got = read_all(d / "b.bin");
    CHECK_EQ(got.size(), bytes.size());
    CHECK(std::equal(bytes.begin(), bytes.end(), got.begin(),
                     [](unsigned char a, char b) { return a == static_cast<unsigned char>(b); }));
    fs::remove_all(d);
    CHECK(sb.intact());
}

CM_TEST(writeatomic, missing_folder_fails_and_creates_nothing) {
    const castlemist::test::FsSandbox sb("write_atomic", "missing");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK_FALSE(write_atomic(d / "no" / "such" / "a.txt", std::string_view("x"), err));
    CHECK_FALSE(err.empty());
    CHECK_FALSE(fs::exists(d / "no"));
    CHECK_FALSE(write_atomic(fs::path(), std::string_view("x"), err));
    CHECK_FALSE(err.empty());
    fs::remove_all(d);
    CHECK(sb.intact());
}

// A folder at the target path cannot be replaced: it survives with its
// content, and the temporary file is removed.
CM_TEST(writeatomic, folder_at_target_is_left_intact) {
    const castlemist::test::FsSandbox sb("write_atomic", "folder_target");
    const fs::path& d = sb.dir;
    fs::create_directories(d / "t");
    { std::ofstream(d / "t" / "keep.txt") << "keep"; }
    std::string err;
    CHECK_FALSE(write_atomic(d / "t", std::string_view("x"), err));
    CHECK(err.find("cannot replace") != std::string::npos);
    CHECK(fs::is_directory(d / "t"));
    CHECK_EQ(read_all(d / "t" / "keep.txt"), std::string("keep"));
    CHECK_EQ(names_in(d).size(), size_t(1));
    fs::remove_all(d);
    CHECK(sb.intact());
}

#ifdef _WIN32
// A read-only target cannot be replaced: the previous content stays, and the
// temporary file is removed.
CM_TEST(writeatomic, failed_replace_keeps_the_previous_file) {
    const castlemist::test::FsSandbox sb("write_atomic", "readonly");
    const fs::path& d = sb.dir;
    const fs::path t = d / "a.txt";
    { std::ofstream(t, std::ios::binary) << "previous"; }
    SetFileAttributesW(t.c_str(), FILE_ATTRIBUTE_READONLY);
    std::string err;
    const bool ok = write_atomic(t, std::string_view("replacement"), err);
    SetFileAttributesW(t.c_str(), FILE_ATTRIBUTE_NORMAL);
    CHECK_FALSE(ok);
    CHECK(err.find("cannot replace") != std::string::npos);
    CHECK_EQ(read_all(t), std::string("previous"));
    CHECK_EQ(names_in(d).size(), size_t(1));
    fs::remove_all(d);
    CHECK(sb.intact());
}
#endif

// A target past MAX_PATH (a world export deep under a Unity project).
CM_TEST(writeatomic, long_path_target) {
    const castlemist::test::FsSandbox sb("write_atomic", "long");
    const fs::path& d = sb.dir;
    fs::path deep = d;
    while (deep.native().size() < 300) deep /= "a_rather_long_folder_name_0123456789";
    std::error_code ec;
    castlemist::exportgltf::make_dirs(deep, ec);
    CHECK_FALSE(ec);
    std::string err;
    CHECK(write_atomic(deep / "sky.json", std::string_view("{}"), err));
    CHECK_EQ(read_all(deep / "sky.json"), std::string("{}"));
    CHECK(write_atomic(deep / "sky.json", std::string_view("{\"v\":2}"), err));
    CHECK_EQ(read_all(deep / "sky.json"), std::string("{\"v\":2}"));
    // walk_files, not directory_iterator: libstdc++ lists the current folder
    // for an extended-length path past MAX_PATH (measured, GCC 16.1).
    size_t files = 0;
    CHECK(castlemist::exportgltf::walk_files(d, ec, [&](const fs::path&, uint64_t) { ++files; }));
    CHECK_EQ(files, size_t(1));
    castlemist::exportgltf::remove_tree(d, ec);
    CHECK(sb.intact());
}

// A drive that is not there: the message says so, not "Filename too long".
CM_TEST(writeatomic, a_missing_drive_is_named_as_such) {
    std::error_code ec;
    for (char c = 'Z'; c > 'C'; --c) {
        const fs::path root = std::string(1, c) + ":/";
        if (fs::exists(root, ec)) continue;
        CHECK_FALSE(castlemist::exportgltf::make_dirs(root / "a" / "b", ec));
        CHECK_EQ(ec.value(), 15);   // ERROR_INVALID_DRIVE
        return;
    }
    SKIP("every drive letter is taken");
}

// Writers racing on one target: each temporary name is unique, the target
// ends as one writer's whole content, and nothing else is left.
CM_TEST(writeatomic, concurrent_writers_never_mix) {
    const castlemist::test::FsSandbox sb("write_atomic", "race");
    const fs::path& d = sb.dir;
    const fs::path t = d / "same.txt";
    constexpr int kThreads = 8, kRounds = 25;
    std::vector<std::thread> pool;
    std::vector<int> fails(kThreads, 0);
    for (int i = 0; i < kThreads; ++i)
        pool.emplace_back([&, i] {
            const std::string body(1000 + i, static_cast<char>('a' + i));
            for (int r = 0; r < kRounds; ++r) {
                std::string err;
                // Two writers renaming over one file at the same instant may
                // see a sharing violation; that writer fails cleanly.
                if (!write_atomic(t, std::string_view(body), err)) ++fails[i];
            }
        });
    for (std::thread& th : pool) th.join();
    int total = 0;
    for (int f : fails) total += f;
    CHECK(total < kThreads * kRounds);   // most writes land
    const std::string got = read_all(t);
    CHECK(got.size() >= 1000 && got.size() < 1000 + kThreads);
    CHECK(!got.empty() && got.find_first_not_of(got[0]) == std::string::npos);   // one writer's bytes only
    CHECK_EQ(got.size(), size_t(1000 + (got[0] - 'a')));
    CHECK_EQ(names_in(d).size(), size_t(1));
    fs::remove_all(d);
    CHECK(sb.intact());
}

// ---------------------------------------------------- injected I/O faults (R4 S5)

namespace {

namespace eg = castlemist::exportgltf;

#ifdef _WIN32
constexpr unsigned long kInjected = ERROR_WRITE_FAULT;
#else
constexpr unsigned long kInjected = 5;   // EIO
#endif

/// Fails @p fail (and Cleanup too, when @p cleanup) for the test's duration.
struct Fault {
    explicit Fault(castlemist::core::AtomicStep fail, bool cleanup = false) {
        castlemist::core::set_write_atomic_fault_hook([=](castlemist::core::AtomicStep s, const std::string&) -> unsigned long {
            return (s == fail || (cleanup && s == castlemist::core::AtomicStep::Cleanup)) ? kInjected : 0;
        });
    }
    ~Fault() { castlemist::core::set_write_atomic_fault_hook(nullptr); }
};

/// Both writers: 0 the path writer, 1 the handle-relative one (owned_dir.h).
/// @p published: the separate publication flag (R8-5 handle writer, R10 path writer).
bool write_both(int which, const fs::path& dir, const char* name, std::string_view bytes, std::string& err,
                bool* published = nullptr) {
    if (which == 0) return write_atomic(dir / name, bytes, err, {}, published);
    eg::DirHandle h;
    if (!eg::DirHandle::open(dir, h, err)) return false;
    return h.write_atomic(fs::path(name).wstring(), bytes.data(), bytes.size(), true, err, published);
}

} // namespace

// Each step that fails leaves the target as it was and no temporary file, in
// both writers, and the error names the step.
CM_TEST(writeatomic, injected_step_failures_leave_target_and_no_temp) {
    const std::pair<castlemist::core::AtomicStep, const char*> steps[] = {
        {castlemist::core::AtomicStep::Create, "cannot create"}, {castlemist::core::AtomicStep::Write, "cannot write"},
        {castlemist::core::AtomicStep::Flush, "cannot flush"},   {castlemist::core::AtomicStep::Close, "cannot close"},
        {castlemist::core::AtomicStep::Replace, "cannot replace"}};
    for (int which = 0; which < 2; ++which) {
        const castlemist::test::FsSandbox sb("write_atomic", which ? "faults_handle" : "faults_path");
        const fs::path& d = sb.dir;
        std::string err;
        CHECK(write_atomic(d / "t.txt", std::string_view("old"), err));
        for (const auto& [step, words] : steps) {
            bool ok = true, published = true;
            {
                Fault f(step);
                ok = write_both(which, d, "t.txt", "new bytes", err, &published);
            }
            CHECK_FALSE(ok);
            if (err.find(words) == std::string::npos) std::printf("    step %s: %s\n", words, err.c_str());
            CHECK(err.find(words) != std::string::npos);
            // Both writers rename through the open temp handle, then close it
            // (R8-4): a Close failure comes after publication and is reported
            // as such, with the publication flag set (R8-5).
            if (step == castlemist::core::AtomicStep::Close) {
                CHECK(err.find("after publishing") != std::string::npos);
                CHECK_EQ(read_all(d / "t.txt"), std::string("new bytes"));
                CHECK(published);
                CHECK(write_atomic(d / "t.txt", std::string_view("old"), err));
            } else {
                CHECK_EQ(read_all(d / "t.txt"), std::string("old"));
                CHECK_FALSE(published);
            }
            CHECK(names_in(d) == std::vector<std::string>{"t.txt"});
        }
        CHECK(sb.intact());
    }
}

// A cleanup that fails too is reported with the temporary file's path, and
// that file is really there.
CM_TEST(writeatomic, failed_cleanup_names_the_leftover_temp) {
    for (int which = 0; which < 2; ++which) {
        const castlemist::test::FsSandbox sb("write_atomic", which ? "cleanup_handle" : "cleanup_path");
        const fs::path& d = sb.dir;
        std::string err;
        CHECK(write_atomic(d / "t.txt", std::string_view("old"), err));
        bool ok = true;
        {
            Fault f(castlemist::core::AtomicStep::Write, true);
            ok = write_both(which, d, "t.txt", "new bytes", err);
        }
        CHECK_FALSE(ok);
        CHECK(err.find("cannot write") != std::string::npos);
        CHECK(err.find("could not be removed") != std::string::npos);
        const std::vector<std::string> names = names_in(d);
        CHECK_EQ(names.size(), size_t(2));
        std::string temp;
        for (const std::string& n : names)
            if (n != "t.txt") temp = n;
        CHECK(!temp.empty() && err.find(temp) != std::string::npos);
        CHECK_EQ(read_all(d / "t.txt"), std::string("old"));
        std::error_code ec;
        fs::remove(d / temp, ec);
        CHECK_FALSE(ec);
        CHECK(sb.intact());
    }
}

#ifdef _WIN32
// R8-4: after a failed rename the temporary file is removed through the
// handle that created it, which stays open and unshared until then: nothing
// else can delete, move or replace the temporary name in the meantime, so
// cleanup can only ever remove the writer's own file.
CM_TEST(writeatomic, temp_is_removed_only_through_its_own_handle) {
    for (int which = 0; which < 2; ++which) {
        const castlemist::test::FsSandbox sb("write_atomic", which ? "held_temp_handle" : "held_temp_path");
        const fs::path& d = sb.dir;
        std::string err;
        CHECK(write_atomic(d / "t.txt", std::string_view("old"), err));
        int taken = 0, tried = 0;
        castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep s, const std::string& temp) -> unsigned long {
            if (s == castlemist::core::AtomicStep::Replace) return kInjected;
            if (s == castlemist::core::AtomicStep::Cleanup && !temp.empty()) {   // a workspace cleaner reaching for it
                ++tried;
                const std::wstring w = fs::path(temp).wstring();
                if (DeleteFileW(w.c_str())) ++taken;
                if (MoveFileW(w.c_str(), (w + L".moved").c_str())) ++taken;
            }
            return 0;
        });
        const bool ok = write_both(which, d, "t.txt", "new bytes", err);
        castlemist::core::set_write_atomic_fault_hook(nullptr);
        CHECK_FALSE(ok);
        CHECK(err.find("cannot replace") != std::string::npos);
        CHECK_EQ(tried, 1);
        CHECK_EQ(taken, 0);
        CHECK_EQ(read_all(d / "t.txt"), std::string("old"));
        CHECK(names_in(d) == std::vector<std::string>{"t.txt"});
        CHECK(sb.intact());
    }
}
#endif

// The handle writer without replace: a taken name is not replaced, the
// failure says so, and no temporary file is left.
CM_TEST(writeatomic, handle_writer_never_replaces_without_replace) {
    const castlemist::test::FsSandbox sb("write_atomic", "no_replace");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "taken.txt", std::string_view("user"), err));
    eg::DirHandle h;
    CHECK(eg::DirHandle::open(d, h, err));
    CHECK_FALSE(h.write_atomic(L"taken.txt", "ours", 4, false, err));
    CHECK(err.find("already exists") != std::string::npos);
    CHECK_EQ(read_all(d / "taken.txt"), std::string("user"));
    CHECK(names_in(d) == std::vector<std::string>{"taken.txt"});
    CHECK(h.write_atomic(L"fresh.txt", "ours", 4, false, err));
    CHECK_EQ(read_all(d / "fresh.txt"), std::string("ours"));
    CHECK(sb.intact());
}

// ------------------------------------------- the shared writer (C2 item 3)

// A target whose own name nearly fills the 255-character limit still writes: the temporary file
// takes a short name of its own then (review A11), and nothing is left beside it.
CM_TEST(writeatomic, long_file_name_uses_a_short_temp_name) {
    const castlemist::test::FsSandbox sb("write_atomic", "long_name");
    const fs::path& d = sb.dir;
    const std::string name = std::string(240, 'n') + ".avatar.json";   // 252 characters
    std::string err;
    bool saw_short = false;
    castlemist::core::set_write_atomic_fault_hook([&](castlemist::core::AtomicStep s, const std::string& temp) -> unsigned long {
        if (s == castlemist::core::AtomicStep::Write) {
            const std::string leaf = fs::path(temp).filename().string();
            saw_short = leaf.size() < 40 && leaf.front() == '.' && leaf.find(".tmp") != std::string::npos;
        }
        return 0;
    });
    const bool ok = write_atomic(d / name, std::string_view("{\"a\":1}"), err);
    castlemist::core::set_write_atomic_fault_hook(nullptr);
    CHECK(ok);
    CHECK(saw_short);
    CHECK_EQ(read_all(d / name), std::string("{\"a\":1}"));
    CHECK(names_in(d) == std::vector<std::string>{name});
    std::error_code ec;
    castlemist::exportgltf::remove_tree(d, ec);
    CHECK(sb.intact());
}

#ifdef _WIN32
// A reader holding the target without delete sharing (std::ifstream) refuses the rename for now:
// with a replace budget the writer waits for it; without one it fails and keeps the target. A
// read-only target is refused at once, saying so (the skillfx writer's rules, now shared).
CM_TEST(writeatomic, busy_target_waits_within_the_replace_budget) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "busy");
    const fs::path& d = sb.dir;
    const fs::path t = d / "report.json";
    std::string err;
    CHECK(write_atomic(t, std::string_view("v1"), err));
    {
        std::ifstream reader(t, std::ios::binary);
        CHECK(reader.is_open());
        CHECK_FALSE(write_atomic(t, std::string_view("v2"), err));   // budget 0: one attempt
        CHECK(err.find("cannot replace") != std::string::npos);
    }
    CHECK_EQ(read_all(t), std::string("v1"));
    {
        auto reader = std::make_unique<std::ifstream>(t, std::ios::binary);
        std::thread release([&] {
            std::this_thread::sleep_for(250ms);
            reader.reset();
        });
        castlemist::core::WriteAtomicOptions o;
        o.replace_budget = 3000ms;
        const auto t0 = std::chrono::steady_clock::now();
        const bool ok = write_atomic(t, std::string_view("v3"), err, o);
        const auto waited = std::chrono::steady_clock::now() - t0;
        release.join();
        CHECK(ok);
        CHECK(waited >= 150ms);
    }
    CHECK_EQ(read_all(t), std::string("v3"));
    fs::permissions(t, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove);
    castlemist::core::WriteAtomicOptions o;
    o.replace_budget = 5000ms;
    const auto t0 = std::chrono::steady_clock::now();
    CHECK_FALSE(write_atomic(t, std::string_view("v4"), err, o));
    CHECK(std::chrono::steady_clock::now() - t0 < 1000ms);
    CHECK(err.find("read-only") != std::string::npos);
    fs::permissions(t, fs::perms::owner_write, fs::perm_options::add);
    CHECK_EQ(read_all(t), std::string("v3"));
    CHECK(names_in(d) == std::vector<std::string>{"report.json"});
    fs::remove_all(d);
    CHECK(sb.intact());
}
#endif

#ifdef _WIN32
// --------------------------- transient locks (fs-transient, 2026-12-06; review R21)
//
// A virus scanner or the indexer opens a file just written for a moment. These
// cases hold a real handle the way such a process does, so the retry is proved
// against the OS and not against the fault seam (an injected step failure
// skips the OS call and stays permanent by design). What is held is released
// from the retry observer (transient_lock.h): only after the code under test
// was refused, before its next attempt (R21 L2).

namespace {

using castlemist::test::HeldFile;
using castlemist::test::kNoDeleteShare;
using castlemist::test::kShareAll;
using castlemist::test::ScopedClassicDelete;
using castlemist::test::ScopedFaultHook;
using castlemist::test::ScopedRetryObserver;

void put_text(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

/// Delete @p p with the classic disposition while @p reader (sharing delete) has
/// it open: the name stays "delete pending" until the reader closes.
bool leave_delete_pending(const fs::path& p) {
    const HANDLE h = CreateFileW(p.c_str(), DELETE, kShareAll, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    FILE_DISPOSITION_INFO d{TRUE};
    const bool ok = SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d) != 0;
    CloseHandle(h);
    return ok;
}

/// The current user's SID as a string (S-1-5-...).
std::wstring user_sid() {
    HANDLE tok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &tok)) return {};
    DWORD n = 0;
    GetTokenInformation(tok, TokenUser, nullptr, 0, &n);
    std::vector<unsigned char> buf(n ? n : 1);
    LPWSTR s = nullptr;
    std::wstring out;
    if (n && GetTokenInformation(tok, TokenUser, buf.data(), n, &n) &&
        ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buf.data())->User.Sid, &s)) {
        out = s;
        LocalFree(s);
    }
    CloseHandle(tok);
    return out;
}

/// The DACL of @p p as SDDL ("" when unreadable).
std::wstring dacl_of(const fs::path& p) {
    DWORD n = 0;
    GetFileSecurityW(p.c_str(), DACL_SECURITY_INFORMATION, nullptr, 0, &n);
    std::vector<unsigned char> sd(n ? n : 1);
    LPWSTR s = nullptr;
    std::wstring out;
    if (n && GetFileSecurityW(p.c_str(), DACL_SECURITY_INFORMATION, sd.data(), n, &n) &&
        ConvertSecurityDescriptorToStringSecurityDescriptorW(sd.data(), SDDL_REVISION_1, DACL_SECURITY_INFORMATION, &s,
                                                             nullptr)) {
        out = s;
        LocalFree(s);
    }
    return out;
}

bool set_dacl(const fs::path& p, const std::wstring& sddl) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    const bool ok = SetFileSecurityW(p.c_str(), DACL_SECURITY_INFORMATION, sd) != 0;
    LocalFree(sd);
    return ok;
}

/// R21 M4: for the scope, deleting (so replacing) @p file is denied by
/// permissions -- DELETE on the file and FILE_DELETE_CHILD on its folder,
/// denied to the current user -- and both DACLs are put back after, so the
/// sandbox can be wiped.
class DenyDelete {
public:
    DenyDelete(const fs::path& dir, const fs::path& file) : dir_(dir), file_(file) {
        const std::wstring sid = user_sid();
        dir_dacl_ = dacl_of(dir);
        file_dacl_ = dacl_of(file);
        if (sid.empty() || dir_dacl_.empty() || file_dacl_.empty()) return;
        // The deny entry goes first (before every allow entry, inherited ones too).
        std::wstring d = dir_dacl_;
        const size_t at = d.find(L'(');
        d.insert(at == std::wstring::npos ? d.size() : at, L"(D;;0x40;;;" + sid + L")");   // FILE_DELETE_CHILD
        dir_set_ = set_dacl(dir, d);
        file_set_ = set_dacl(file, L"D:P(D;;SD;;;" + sid + L")(A;;FA;;;" + sid + L")(A;;FA;;;SY)");
    }
    DenyDelete(const DenyDelete&) = delete;
    DenyDelete& operator=(const DenyDelete&) = delete;
    ~DenyDelete() {
        if (file_set_) set_dacl(file_, file_dacl_);
        if (dir_set_) set_dacl(dir_, dir_dacl_);
    }
    bool active() const { return dir_set_ && file_set_; }

private:
    fs::path dir_, file_;
    std::wstring dir_dacl_, file_dacl_;
    bool dir_set_ = false, file_set_ = false;
};

} // namespace

// The gate report's publication (tests/framework/test_main.cpp): a target or a
// temporary file held for a moment is waited out; one held throughout fails with
// the reason, leaving the target as it was; a folder at the name fails at once.
CM_TEST(harness_report, replace_waits_out_a_transient_lock) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "harness_transient");
    const fs::path& d = sb.dir;
    const fs::path target = d / "exportgltf.json", tmp = d / "exportgltf.json.tmp";
    std::string err;
    struct Case {
        fs::path held;
        DWORD share;
    };
    // The report, then the new temporary file, held without delete sharing;
    // then the report held by a reader that shares delete (a replace is still
    // refused with access denied, and the probe opens: the bounded wait).
    for (const Case& c : {Case{target, kNoDeleteShare}, Case{tmp, kNoDeleteShare}, Case{target, kShareAll}}) {
        put_text(target, "old");
        put_text(tmp, "new");
        HeldFile h(c.held, c.share);
        CHECK(h.held());
        int refused = 0;
        unsigned attempts = 0;
        const bool ok = castlemist::test::replace_file_retrying(tmp, target, 5000ms, err, [&](unsigned long) {
            ++refused;
            h.release();   // refused once: the holder lets go
        }, &attempts);
        if (!ok) std::printf("    error: %s\n", err.c_str());
        CHECK(ok);
        CHECK(refused >= 1);
        CHECK_EQ(attempts, static_cast<unsigned>(refused) + 1);
        CHECK_FALSE(h.held());
        CHECK_EQ(read_all(target), std::string("new"));
        CHECK_FALSE(fs::exists(tmp));
    }
    CHECK(sb.intact());
}

CM_TEST(harness_report, replace_fails_loudly_on_a_lasting_lock) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "harness_permanent");
    const fs::path& d = sb.dir;
    const fs::path target = d / "exportgltf.json", tmp = d / "exportgltf.json.tmp";
    put_text(target, "old");
    put_text(tmp, "new");
    std::string err;
    int refused = 0;
    {
        HeldFile h(target, kNoDeleteShare);
        CHECK(h.held());
        CHECK_FALSE(castlemist::test::replace_file_retrying(tmp, target, 200ms, err, [&](unsigned long) { ++refused; }));
    }
    CHECK(refused >= 2);
    CHECK(err.find("renaming") != std::string::npos);
    CHECK(err.find("still refused after") != std::string::npos);
    CHECK_EQ(read_all(target), std::string("old"));
    CHECK_EQ(read_all(tmp), std::string("new"));   // left for the caller

    // A folder at the name: no wait clears it, so not one refusal is waited out.
    const fs::path folder = d / "folder.json";
    fs::create_directories(folder);
    refused = 0;
    unsigned attempts = 0;
    CHECK_FALSE(castlemist::test::replace_file_retrying(tmp, folder, 5000ms, err, [&](unsigned long) { ++refused; },
                                                        &attempts));
    CHECK_EQ(refused, 0);
    CHECK_EQ(attempts, 1u);
    CHECK(err.find("still refused after") == std::string::npos);
    CHECK(err.find("a folder or read-only") != std::string::npos);
    CHECK(fs::is_directory(folder));
    CHECK(sb.intact());
}

// R21 M4: what waiting cannot fix fails at once, with the OS's reason -- the
// report's folder is a file, or a folder holds the temporary file's name --
// while a temporary name still "delete pending" (a legacy delete of an earlier
// staging file a scanner had open) is waited out.
CM_TEST(harness_report, report_file_fails_fast_unless_transient) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "harness_fail_fast");
    const fs::path& d = sb.dir;
    int refused = 0;
    const auto count = [&](unsigned long) { ++refused; };
    {
        put_text(d / "file", "x");
        castlemist::test::ReportFile r(d / "file" / "suite.json", 5000ms);
        const auto t0 = std::chrono::steady_clock::now();
        CHECK_FALSE(r.publish("{}", count));
        CHECK(std::chrono::steady_clock::now() - t0 < 1000ms);
        CHECK_EQ(r.attempts(), 1u);
        CHECK_EQ(refused, 0);
        if (r.error().find("cannot open it") == std::string::npos) std::printf("    error: %s\n", r.error().c_str());
        CHECK(r.error().find("cannot open it: ") != std::string::npos);
    }
    {
        fs::create_directories(d / "dirtmp.json.tmp");
        castlemist::test::ReportFile r(d / "dirtmp.json", 5000ms);
        CHECK_FALSE(r.publish("{}", count));
        CHECK_EQ(r.attempts(), 1u);
        CHECK_EQ(refused, 0);
        CHECK(fs::is_directory(d / "dirtmp.json.tmp"));
        CHECK_FALSE(fs::exists(d / "dirtmp.json"));
    }
    {
        const fs::path tmp = d / "pending.json.tmp";
        put_text(tmp, "stale");
        HeldFile scanner(tmp, kShareAll);
        CHECK(scanner.held());
        CHECK(leave_delete_pending(tmp));
        castlemist::test::ReportFile r(d / "pending.json", 5000ms);
        const bool ok = r.publish("{\"ok\": true}", [&](unsigned long) {
            ++refused;
            scanner.release();
        });
        if (!ok) std::printf("    error: %s\n", r.error().c_str());
        CHECK(ok);
        CHECK(refused >= 1);
        CHECK_FALSE(scanner.held());
        CHECK(r.error().empty());
        CHECK_EQ(read_all(d / "pending.json"), std::string("{\"ok\": true}"));
    }
    CHECK(sb.intact());
}

// R21 L3: the first failure stays -- a later publish that succeeds still leaves
// error() set, so the run exits 4 -- and after it every publish makes a single
// attempt (no new budget). A publish that fails removes the staging file it wrote.
CM_TEST(harness_report, report_file_first_failure_sticks) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "harness_sticky");
    const fs::path& d = sb.dir;
    const fs::path target = d / "suite.json", tmp = d / "suite.json.tmp";
    castlemist::test::ReportFile r(target, 5000ms);
    fs::create_directories(target);   // a folder at the report's name: fails at once
    CHECK_FALSE(r.publish("one"));
    const std::string first = r.error();
    CHECK(first.find("a folder or read-only") != std::string::npos);
    CHECK_FALSE(fs::exists(tmp));   // the staging file is not left behind
    fs::remove(target);

    CHECK(r.publish("two"));   // written...
    CHECK_EQ(read_all(target), std::string("two"));
    CHECK_EQ(r.error(), first);   // ...but the run still exits 4

    int refused = 0;
    {
        HeldFile h(target, kNoDeleteShare);
        CHECK(h.held());
        const auto t0 = std::chrono::steady_clock::now();
        CHECK_FALSE(r.publish("three", [&](unsigned long) { ++refused; }));
        CHECK(std::chrono::steady_clock::now() - t0 < 1000ms);
    }
    CHECK_EQ(refused, 1);          // one rename, refused once, not waited out
    CHECK_EQ(r.attempts(), 2u);    // the temporary file's open and that rename
    CHECK_EQ(r.error(), first);
    CHECK_FALSE(fs::exists(tmp));
    CHECK_EQ(read_all(target), std::string("two"));
    CHECK(r.publish("four"));
    CHECK_EQ(r.error(), first);
    CHECK(sb.intact());
}

// The production values (the owner's choice of 2026-12-06, "until finish for
// 30"): a file another program holds is retried for up to 30 s, one export
// waits at most 30 s in all, and between attempts the waits double up to
// 250 ms. Every other case runs under shorter limits (bounded_waits, or its
// own ScopedWaitLimits); this one checks that those are a test seam only:
// thread-local (another thread -- an application worker -- sees the
// defaults), installed and put back as one pair, nested scopes restoring the
// outer one, and called by no source outside the seam itself (R24 L2). That
// the export's budget is shared across its files:
// skyexport.held_files_share_one_export_wait.
CM_TEST(writeatomic, wait_defaults_are_thirty_seconds) {
    using namespace std::chrono_literals;
    CHECK(eg::kTransientBudget == 30000ms);
    CHECK(eg::kExportWait == 30000ms);
    CHECK(eg::kMaxBackoff == 250ms);
    CHECK(eg::WaitLimits{}.op == 30000ms);
    CHECK(eg::WaitLimits{}.total == 30000ms);
    const eg::WaitLimits outside = eg::wait_limits();   // bounded_waits
    CHECK(outside.op == 3000ms);
    CHECK(outside.total == 10000ms);
    const auto on_another_thread = [] {
        eg::WaitLimits l;
        std::thread([&] { l = eg::wait_limits(); }).join();
        return l;
    };
    CHECK(on_another_thread().op == eg::kTransientBudget);
    CHECK(on_another_thread().total == eg::kExportWait);
    {
        const castlemist::test::ScopedWaitLimits production(eg::kTransientBudget, eg::kExportWait);
        CHECK(eg::wait_limits().op == 30000ms);
        CHECK(eg::wait_limits().total == 30000ms);
        {
            const castlemist::test::ScopedWaitLimits quick(200ms, 400ms);
            CHECK(eg::wait_limits().op == 200ms);
            CHECK(eg::wait_limits().total == 400ms);
            CHECK(on_another_thread().op == eg::kTransientBudget);
        }
        CHECK(eg::wait_limits().op == 30000ms);   // the outer scope's, not the defaults
        CHECK(eg::wait_limits().total == 30000ms);
    }
    CHECK(eg::wait_limits().op == outside.op);
    CHECK(eg::wait_limits().total == outside.total);

    // No production source sets a wait seam (the definition and declaration aside).
    std::vector<std::string> callers;
    size_t scanned = 0;
    for (const char* top : {"src", "include", "tools"}) {
        std::error_code ec;
        for (fs::recursive_directory_iterator it(fs::path(CM_SOURCE_DIR) / top, ec), end; !ec && it != end;
             it.increment(ec)) {
            const fs::path& p = it->path();
            const std::string ext = p.extension().string();
            if (!it->is_regular_file() || (ext != ".cpp" && ext != ".h" && ext != ".hpp" && ext != ".inc")) continue;
            ++scanned;
            if (p.filename() == "owned_dir.cpp" || p.filename() == "owned_dir.h") continue;
            std::ifstream f(p, std::ios::binary);
            const std::string text((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
            if (text.find("swap_wait_seam_for_tests") != std::string::npos) callers.push_back(p.string());
        }
    }
    for (const std::string& c : callers) std::printf("    sets a wait seam: %s\n", c.c_str());
    CHECK(scanned > 100);   // the tree was read, so an empty list means something
    CHECK(callers.empty());
}

// R21 L1 / R24 M2: the budget of one operation is charged to the export's too,
// so the least of the two decides; once that is spent, every operation gets
// exactly one attempt. A cancel flag reaches the budgets below it (R24 M1).
CM_TEST(writeatomic, wait_budget_caps_each_sleep_and_is_shared) {
    using namespace std::chrono_literals;
    eg::WaitBudget none(0ms);
    CHECK(none.left() == eg::WaitBudget::Duration::zero());
    eg::WaitBudget outer(30ms);
    eg::WaitBudget op(2000ms, &outer);
    CHECK(op.left() == 30ms);
    op.charge(10ms);
    CHECK(op.used() == 10ms);
    CHECK(outer.used() == 10ms);
    CHECK(op.left() == 20ms);
    op.charge(1000ms);
    CHECK(op.left() == eg::WaitBudget::Duration::zero());   // never negative
    CHECK(outer.left() == eg::WaitBudget::Duration::zero());
    eg::WaitBudget next(2000ms, &outer);
    CHECK(next.left() == eg::WaitBudget::Duration::zero());
    std::atomic<bool> cancel{false};
    eg::WaitBudget exportWait(1000ms, nullptr, &cancel);
    eg::WaitBudget one(100ms, &exportWait);
    CHECK_FALSE(one.cancelled());
    cancel = true;
    CHECK(one.cancelled());

    // A held target with the export's budget spent: one rename, then the error.
    const castlemist::test::FsSandbox sb("write_atomic", "budget_spent");
    std::string err;
    CHECK(write_atomic(sb.dir / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(sb.dir, dir, err));
    HeldFile h(sb.dir / "t.txt", kNoDeleteShare);
    CHECK(h.held());
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent&) { ++refused; });
    eg::WaitBudget spent(2000ms, &outer);
    eg::AtomicWrite w;
    w.replace = true;
    w.budget = &spent;
    CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, w, err));
    CHECK_EQ(refused, 1);
    CHECK(err.find("still refused") != std::string::npos);
    CHECK_EQ(read_all(sb.dir / "t.txt"), std::string("v1"));
    CHECK(sb.intact());
}

// R24 M2, on a fake clock (exact): a rename refused throughout is charged the
// whole episode from its first refusal -- sleeps, and the attempts and probes
// between them (here each refusal "takes" 40 ms) -- and no attempt starts once
// the budget is spent. Sleeps only would allow 9 attempts in 300 ms (at 0, 1,
// 3 ... 255 ms); counting the attempts too leaves 6, and the episode ends at
// exactly 300 ms, not one attempt later.
CM_TEST(writeatomic, wait_charges_attempts_and_stops_at_the_deadline) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "episode_clock");
    std::string err;
    CHECK(write_atomic(sb.dir / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(sb.dir, dir, err));
    HeldFile h(sb.dir / "t.txt", kNoDeleteShare);
    CHECK(h.held());
    for (const bool slow : {false, true}) {
        castlemist::test::ScopedFakeWaitClock clock;
        std::vector<long long> at;   // fake ms of each refusal
        ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
            if (std::string(e.op) != "rename" || e.name != L"t.txt") return;
            at.push_back(std::chrono::duration_cast<std::chrono::milliseconds>(clock.elapsed()).count());
            if (slow) clock.advance(40ms);   // a slow attempt and probe
        });
        eg::WaitBudget budget(300ms);
        eg::AtomicWrite w;
        w.replace = true;
        w.budget = &budget;
        CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, w, err));
        CHECK(budget.used() == 300ms);           // both bounds: the whole budget, and no more
        CHECK(clock.elapsed() == 300ms);
        CHECK(err.find("still refused after 300 ms") != std::string::npos);
        if (!slow) CHECK(at == (std::vector<long long>{0, 1, 3, 7, 15, 31, 63, 127, 255}));
        else CHECK(at == (std::vector<long long>{0, 41, 83, 127, 175, 231}));
        CHECK_EQ(read_all(sb.dir / "t.txt"), std::string("v1"));
    }
    CHECK(names_in(sb.dir) == std::vector<std::string>{"t.txt"});
    CHECK(sb.intact());
}

// R24 M1: a cancel flag stops a wait at once -- before the next attempt, with
// the temporary file removed -- for a rename and for a name delete pending.
CM_TEST(writeatomic, cancel_stops_a_wait_at_once) {
    using namespace std::chrono_literals;
    const castlemist::test::ScopedWaitLimits production(eg::kTransientBudget, eg::kExportWait);
    const castlemist::test::FsSandbox sb("write_atomic", "cancel_wait");
    std::string err;
    CHECK(write_atomic(sb.dir / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(sb.dir, dir, err));
    std::atomic<bool> cancel{false};
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (e.name != L"t.txt") return;
        ++refused;
        cancel = true;   // the user closes the application
    });
    const auto t0 = std::chrono::steady_clock::now();
    {
        HeldFile h(sb.dir / "t.txt", kNoDeleteShare);
        CHECK(h.held());
        eg::WaitBudget exportWait(eg::kExportWait, nullptr, &cancel);
        eg::WaitBudget budget(eg::kTransientBudget, &exportWait);
        eg::AtomicWrite w;
        w.replace = true;
        w.budget = &budget;
        CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, w, err));
        CHECK_FALSE(w.published);
    }
    CHECK_EQ(refused, 1);
    if (err.find("cancelled") == std::string::npos) std::printf("    error: %s\n", err.c_str());
    CHECK(err.find("the export was cancelled") != std::string::npos);
    CHECK_EQ(read_all(sb.dir / "t.txt"), std::string("v1"));
    CHECK(names_in(sb.dir) == std::vector<std::string>{"t.txt"});   // no temporary file left

    cancel = false;
    refused = 0;
    {
        ScopedClassicDelete classic;
        HeldFile scanner(sb.dir / "t.txt", kShareAll);
        CHECK(scanner.held());
        CHECK(leave_delete_pending(sb.dir / "t.txt"));
        eg::WaitBudget exportWait(eg::kExportWait, nullptr, &cancel);
        eg::WaitBudget budget(eg::kTransientBudget, &exportWait);
        eg::ChildInfo ci;
        CHECK_FALSE(dir.stat(L"t.txt", ci, err, &budget));
    }
    CHECK_EQ(refused, 1);
    CHECK(err.find("still being deleted") != std::string::npos);
    CHECK(err.find("cancelled") != std::string::npos);
    const auto took = std::chrono::steady_clock::now() - t0;
    CHECK(took < 5s);   // not the 30 s budget
    CHECK(sb.intact());
}

// R24 M3: a reader that denies read sharing (or a name delete pending) makes
// read_file fail typed as Busy, not as a fact about the bytes; with a budget
// it is waited out. Absent is Other.
CM_TEST(writeatomic, handle_read_waits_out_a_reader_that_denies_reading) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "read_busy");
    std::string err;
    CHECK(write_atomic(sb.dir / "t.txt", std::string_view("bytes"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(sb.dir, dir, err));
    constexpr DWORD kDenyRead = FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    auto h = std::make_unique<HeldFile>(sb.dir / "t.txt", kDenyRead);
    CHECK(h->held());
    int refused = 0;
    bool release = false;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (std::string(e.op) != "read") return;
        ++refused;
        if (release) h->release();
    });
    std::string bytes;
    eg::ChildInfo ci;
    eg::ReadError re = eg::ReadError::None;
    CHECK_FALSE(dir.read_file(L"t.txt", bytes, ci, err, nullptr, &re));   // no budget: one attempt, typed
    CHECK(re == eg::ReadError::Busy);
    CHECK_EQ(refused, 1);
    {
        castlemist::test::ScopedFakeWaitClock clock;
        eg::WaitBudget budget(100ms);
        refused = 0;
        CHECK_FALSE(dir.read_file(L"t.txt", bytes, ci, err, &budget, &re));   // held throughout
        CHECK(re == eg::ReadError::Busy);
        CHECK(refused >= 2);
        CHECK(budget.used() == 100ms);
        CHECK(err.find("still refused after 100 ms") != std::string::npos);
    }
    release = true;
    refused = 0;
    eg::WaitBudget budget(5000ms);
    const bool ok = dir.read_file(L"t.txt", bytes, ci, err, &budget, &re);
    if (!ok) std::printf("    error: %s\n", err.c_str());
    CHECK(ok);
    CHECK(re == eg::ReadError::None);
    CHECK_EQ(bytes, std::string("bytes"));
    CHECK_EQ(refused, 1);
    CHECK_FALSE(dir.read_file(L"absent.txt", bytes, ci, err, &budget, &re));
    CHECK(re == eg::ReadError::Other);
    CHECK(sb.intact());
}

// R24 M3: a precheck that cannot read for now (Busy) is waited out within the
// write's budget and run again before the next attempt; only Go renames, and
// a Stop ends the write at once with its reason.
CM_TEST(writeatomic, handle_writer_waits_out_a_busy_precheck) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "precheck_busy");
    std::string err;
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(sb.dir, dir, err));
    int checks = 0;
    eg::WaitBudget budget(5000ms);
    eg::AtomicWrite w;
    w.budget = &budget;
    w.precheck = [&](std::string& why) {
        ++checks;
        why = "busy for now";
        return checks < 3 ? eg::Precheck::Busy : eg::Precheck::Go;
    };
    CHECK(dir.write_atomic(L"a.txt", "aa", 2, w, err));
    CHECK_EQ(checks, 3);
    CHECK_EQ(read_all(sb.dir / "a.txt"), std::string("aa"));
    {
        castlemist::test::ScopedFakeWaitClock clock;
        eg::WaitBudget short_(50ms);
        eg::AtomicWrite busy;
        busy.budget = &short_;
        busy.precheck = [&](std::string& why) {
            why = "cannot read the check";
            return eg::Precheck::Busy;
        };
        CHECK_FALSE(dir.write_atomic(L"b.txt", "bb", 2, busy, err));
        CHECK_FALSE(busy.published);
        CHECK(err.find("cannot read the check (still refused after 50 ms)") != std::string::npos);
    }
    checks = 0;
    eg::AtomicWrite stop;
    stop.precheck = [&](std::string& why) {
        ++checks;
        why = "changed";
        return eg::Precheck::Stop;
    };
    CHECK_FALSE(dir.write_atomic(L"c.txt", "cc", 2, stop, err));
    CHECK_EQ(checks, 1);
    CHECK(err.find("changed") == 0);
    CHECK(names_in(sb.dir) == std::vector<std::string>{"a.txt"});   // no b.txt, c.txt or temporary file
    CHECK(sb.intact());
}

// The handle-relative writer (owned_dir.h; the sky export's every file and its
// marker): a target held without delete sharing is waited out within the
// budget; with none, one attempt.
CM_TEST(writeatomic, handle_writer_waits_out_a_transient_lock) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "handle_transient");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    auto h = std::make_unique<HeldFile>(d / "t.txt", kNoDeleteShare);
    CHECK(h->held());
    int refused = 0;
    bool release = false;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (std::string(e.op) != "rename") return;
        ++refused;
        if (release) h->release();
    });
    {
        eg::WaitBudget none(0ms);
        eg::AtomicWrite w;
        w.replace = true;
        w.budget = &none;
        CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, w, err));   // the lock bites: one attempt
        CHECK(err.find("cannot replace") != std::string::npos);
        CHECK_EQ(refused, 1);
    }
    refused = 0;
    release = true;
    eg::WaitBudget budget(5000ms);
    eg::AtomicWrite w;
    w.replace = true;
    w.budget = &budget;
    const bool ok = dir.write_atomic(L"t.txt", "v3", 2, w, err);
    if (!ok) std::printf("    error: %s\n", err.c_str());
    CHECK(ok);
    CHECK(w.published);
    CHECK(refused >= 1);
    CHECK_FALSE(h->held());
    CHECK_EQ(read_all(d / "t.txt"), std::string("v3"));

    // A reader that shares delete (most scanners) still makes a replace fail
    // with access denied; the probe opens the target, so the refusal is not
    // explained and is retried within the budget (R21 M4) -- until it lets go.
    h = std::make_unique<HeldFile>(d / "t.txt", kShareAll);
    CHECK(h->held());
    refused = 0;
    eg::WaitBudget more(5000ms);
    eg::AtomicWrite w2;
    w2.replace = true;
    w2.budget = &more;
    const bool ok2 = dir.write_atomic(L"t.txt", "v4", 2, w2, err);
    if (!ok2) std::printf("    error: %s\n", err.c_str());
    CHECK(ok2);
    CHECK(refused >= 1);
    CHECK_FALSE(h->held());
    CHECK_EQ(read_all(d / "t.txt"), std::string("v4"));
    CHECK(names_in(d) == std::vector<std::string>{"t.txt"});
    CHECK(sb.intact());
}

// Held throughout, the write fails, the target keeps its bytes and no temporary
// file is left; a read-only target fails at once, saying so.
CM_TEST(writeatomic, handle_writer_fails_loudly_on_a_lasting_lock) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "handle_permanent");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent&) { ++refused; });
    {
        HeldFile h(d / "t.txt", kNoDeleteShare);
        CHECK(h.held());
        eg::WaitBudget budget(200ms);
        eg::AtomicWrite w;
        w.replace = true;
        w.budget = &budget;
        w.published = true;
        CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, w, err));
        CHECK_FALSE(w.published);
        CHECK_FALSE(w.taken);
    }
    CHECK(refused >= 2);
    CHECK(err.find("cannot replace") != std::string::npos);
    CHECK(err.find("still refused after") != std::string::npos);
    CHECK_EQ(read_all(d / "t.txt"), std::string("v1"));
    CHECK(names_in(d) == std::vector<std::string>{"t.txt"});

    refused = 0;
    fs::permissions(d / "t.txt", fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write,
                    fs::perm_options::remove);
    CHECK_FALSE(dir.write_atomic(L"t.txt", "v4", 2, true, err));
    CHECK_EQ(refused, 0);
    CHECK(err.find("read-only") != std::string::npos);
    fs::permissions(d / "t.txt", fs::perms::owner_write, fs::perm_options::add);
    CHECK_EQ(read_all(d / "t.txt"), std::string("v1"));
    CHECK(names_in(d) == std::vector<std::string>{"t.txt"});
    CHECK(sb.intact());
}

// R21 M4: a target whose permissions deny replacing it (DELETE on the file and
// FILE_DELETE_CHILD on its folder denied) fails at once: its rename gives the
// same access denied as a scanner's handle, and the DELETE probe tells them apart.
CM_TEST(writeatomic, handle_writer_permission_denial_fails_at_once) {
    const castlemist::test::FsSandbox sb("write_atomic", "handle_acl");
    const fs::path d = sb.dir / "locked";
    fs::create_directories(d);
    std::string err;
    CHECK(write_atomic(d / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent&) { ++refused; });
    {
        DenyDelete deny(d, d / "t.txt");
        CHECK(deny.active());
        CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, true, err));
    }
    if (err.find("permissions") == std::string::npos) std::printf("    error: %s\n", err.c_str());
    CHECK(err.find("the destination's permissions do not allow replacing it") != std::string::npos);
    CHECK_EQ(refused, 0);
    CHECK_EQ(read_all(d / "t.txt"), std::string("v1"));
    CHECK(names_in(d) == std::vector<std::string>{"t.txt"});
    CHECK(dir.write_atomic(L"t.txt", "v3", 2, true, err));   // permissions back: replaced
    CHECK(sb.intact());
}

// R24 L1: a reader that shares delete (most scanners) makes the rename fail
// with access denied, yet the DELETE probe opens the target: Windows denied
// the rename and the probe cannot tell why. That stays retried within the
// budget (it is how such a reader looks), and the error then says so, not
// that the destination's permissions deny it.
CM_TEST(writeatomic, handle_writer_unexplained_denial_says_so) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "handle_unexplained");
    std::string err;
    CHECK(write_atomic(sb.dir / "t.txt", std::string_view("v1"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(sb.dir, dir, err));
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) { refused += e.name == L"t.txt"; });
    {
        HeldFile h(sb.dir / "t.txt", kShareAll);
        CHECK(h.held());
        castlemist::test::ScopedFakeWaitClock clock;
        eg::WaitBudget budget(200ms);
        eg::AtomicWrite w;
        w.replace = true;
        w.budget = &budget;
        CHECK_FALSE(dir.write_atomic(L"t.txt", "v2", 2, w, err));
    }
    if (err.find("could not tell why") == std::string::npos) std::printf("    error: %s\n", err.c_str());
    CHECK(err.find("Windows denied the rename, and a probe of the destination could not tell why") != std::string::npos);
    CHECK(err.find("still refused after 200 ms") != std::string::npos);
    CHECK(err.find("permissions") == std::string::npos);
    CHECK(refused >= 2);
    CHECK_EQ(read_all(sb.dir / "t.txt"), std::string("v1"));
    CHECK(names_in(sb.dir) == std::vector<std::string>{"t.txt"});
    CHECK(sb.intact());
}

// R21 M2: with no replace, a file that holds the name when the rename runs is
// "taken" (typed, not an I/O failure); a name only delete pending there is not
// taken: it is waited out and the write goes ahead.
CM_TEST(writeatomic, handle_writer_no_replace_collision_is_typed) {
    const castlemist::test::FsSandbox sb("write_atomic", "handle_taken");
    const fs::path& d = sb.dir;
    std::string err;
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    {
        ScopedFaultHook plant([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (step == castlemist::core::AtomicStep::Replace && temp.find("late.png.tmp") != std::string::npos)
                put_text(d / "late.png", "user");
            return 0;
        });
        eg::AtomicWrite w;
        CHECK_FALSE(dir.write_atomic(L"late.png", "ours", 4, w, err));
        CHECK(w.taken);
        CHECK_FALSE(w.published);
        CHECK(err.find("already exists") != std::string::npos);
    }
    CHECK_EQ(read_all(d / "late.png"), std::string("user"));
    CHECK(names_in(d) == std::vector<std::string>{"late.png"});

    std::unique_ptr<HeldFile> reader;
    int pending = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (!e.pending) return;
        ++pending;
        if (reader) reader->release();
    });
    {
        ScopedFaultHook plant([&](castlemist::core::AtomicStep step, const std::string& temp) -> unsigned long {
            if (!reader && step == castlemist::core::AtomicStep::Replace && temp.find("gone.png.tmp") != std::string::npos) {
                put_text(d / "gone.png", "old");
                reader = std::make_unique<HeldFile>(d / "gone.png", kShareAll);
                leave_delete_pending(d / "gone.png");
            }
            return 0;
        });
        eg::AtomicWrite w;
        const bool ok = dir.write_atomic(L"gone.png", "ours", 4, w, err);
        if (!ok) std::printf("    error: %s\n", err.c_str());
        CHECK(ok);
        CHECK_FALSE(w.taken);
    }
    CHECK(pending >= 1);
    CHECK(reader && !reader->held());
    CHECK_EQ(read_all(d / "gone.png"), std::string("ours"));
    CHECK(sb.intact());
}

// A file deleted through DirHandle while another process still has it open
// (with delete sharing, as a scanner does): where the volume has POSIX delete,
// the name is gone at once and the next export can write it straight away.
// Elsewhere (and see the forced legacy cases below) it stays delete pending.
CM_TEST(writeatomic, handle_delete_frees_the_name_while_another_reader_is_open) {
    const castlemist::test::FsSandbox sb("write_atomic", "handle_delete_pending");
    const fs::path& d = sb.dir;
    const bool posix = castlemist::test::posix_delete_supported(d);
    std::printf("    POSIX delete on this volume: %s\n", posix ? "yes" : "no (legacy branch)");
    std::string err;
    CHECK(write_atomic(d / "t.png", std::string_view("old"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    HeldFile scanner(d / "t.png", kShareAll);
    CHECK(scanner.held());
    bool removed = false;
    CHECK(dir.remove_file_if(L"t.png", [](const std::string&, const eg::ChildInfo&, std::string&) { return true; },
                             removed, err));
    CHECK(removed);
    eg::ChildInfo ci;
    const bool statted = dir.stat(L"t.png", ci, err);
    if (posix) {
        if (!statted) std::printf("    error: %s\n", err.c_str());
        CHECK(statted);
        CHECK_FALSE(ci.exists);
    } else {
        CHECK_FALSE(statted);
        CHECK(err.find("delete pending") != std::string::npos);
        scanner.release();
    }
    CHECK(dir.write_atomic(L"t.png", "new", 3, false, err));
    CHECK_EQ(read_all(d / "t.png"), std::string("new"));
    CHECK(sb.intact());
}

// R21 M1, forced legacy (classic) delete: the name stays delete pending while
// the reader is open. Without a budget stat says so; with one it waits, and the
// reader closing after the first pending refusal frees the name.
CM_TEST(writeatomic, handle_legacy_pending_name_is_waited_out) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "handle_legacy_pending");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "t.png", std::string_view("old"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    HeldFile scanner(d / "t.png", kShareAll);
    CHECK(scanner.held());
    ScopedClassicDelete classic;
    bool removed = false;
    CHECK(dir.remove_file_if(L"t.png", [](const std::string&, const eg::ChildInfo&, std::string&) { return true; },
                             removed, err));
    CHECK(removed);
    eg::ChildInfo ci;
    CHECK_FALSE(dir.stat(L"t.png", ci, err));   // no budget: said, not waited
    CHECK(err.find("delete pending") != std::string::npos);
    int pending = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (!e.pending || std::string(e.op) != "stat") return;
        ++pending;
        scanner.release();
    });
    eg::WaitBudget budget(5000ms);
    const bool ok = dir.stat(L"t.png", ci, err, &budget);
    if (!ok) std::printf("    error: %s\n", err.c_str());
    CHECK(ok);
    CHECK_FALSE(ci.exists);
    CHECK(pending >= 1);
    CHECK_FALSE(scanner.held());
    CHECK(dir.write_atomic(L"t.png", "new", 3, false, err));
    CHECK_EQ(read_all(d / "t.png"), std::string("new"));
    CHECK(sb.intact());
}

// ... and held past the budget, stat fails saying the name is still being
// deleted (not an access denial); a remove of the pending name waits the same
// way and, once it is gone, finds nothing to remove.
CM_TEST(writeatomic, handle_legacy_pending_name_held_past_the_budget) {
    using namespace std::chrono_literals;
    const castlemist::test::FsSandbox sb("write_atomic", "handle_legacy_held");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "t.png", std::string_view("old"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    HeldFile scanner(d / "t.png", kShareAll);
    CHECK(scanner.held());
    CHECK(leave_delete_pending(d / "t.png"));
    int pending = 0;
    bool release = false;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (e.pending) ++pending;
        if (release) scanner.release();
    });
    eg::ChildInfo ci;
    eg::WaitBudget budget(200ms);
    CHECK_FALSE(dir.stat(L"t.png", ci, err, &budget));
    CHECK(pending >= 2);
    CHECK(err.find("still being deleted") != std::string::npos);
    CHECK(err.find("Access is denied") == std::string::npos);
    pending = 0;
    release = true;
    bool removed = true;
    eg::WaitBudget more(5000ms);
    CHECK(dir.remove_file_if(L"t.png", [](const std::string&, const eg::ChildInfo&, std::string&) { return true; },
                             removed, err, &more));
    CHECK_FALSE(removed);
    CHECK(pending >= 1);
    CHECK_FALSE(scanner.held());
    CHECK(names_in(d).empty());
    CHECK(sb.intact());
}

// A file another process holds for a moment without delete sharing is waited
// out before it is deleted (the previous export being cleared).
CM_TEST(writeatomic, handle_delete_waits_out_a_transient_lock) {
    const castlemist::test::FsSandbox sb("write_atomic", "handle_delete_transient");
    const fs::path& d = sb.dir;
    std::string err;
    CHECK(write_atomic(d / "t.png", std::string_view("old"), err));
    eg::DirHandle dir;
    CHECK(eg::DirHandle::open(d, dir, err));
    HeldFile h(d / "t.png", kNoDeleteShare);
    CHECK(h.held());
    int refused = 0;
    ScopedRetryObserver seen([&](const eg::RetryEvent& e) {
        if (std::string(e.op) != "remove") return;
        ++refused;
        h.release();
    });
    bool removed = false;
    const bool ok = dir.remove_file_if(
        L"t.png", [](const std::string&, const eg::ChildInfo&, std::string&) { return true; }, removed, err);
    if (!ok) std::printf("    error: %s\n", err.c_str());
    CHECK(ok);
    CHECK(removed);
    CHECK(refused >= 1);
    CHECK_FALSE(h.held());
    CHECK(names_in(d).empty());
    CHECK(sb.intact());
}
#endif
