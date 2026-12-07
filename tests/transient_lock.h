/// @file
/// @brief Test helpers for transient Windows file locks (fs-transient, review
///        R21 L2): a handle held the way a virus scanner or the indexer holds
///        one, and scope guards for the test seams, so nothing leaks into the
///        next case when a check throws.
///
/// The retry tests release (or change) what they hold from inside the retry
/// observer (owned_dir.h set_retry_observer, or the harness's RefusalObserver):
/// the code under test has then been refused at least once, and the release
/// happens before its next attempt, on its own thread. No helper thread, no
/// guessed delay.
#pragma once

#ifdef _WIN32

#include "owned_dir.h"
#include "castlemist/core/write_atomic.h"

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <thread>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace castlemist::test {

constexpr DWORD kNoDeleteShare = FILE_SHARE_READ | FILE_SHARE_WRITE;   ///< a reader that refuses renames over it
constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

/// @p p opened with @p access and @p share, as another program holds it, until
/// release() or the end of the scope.
class HeldFile {
public:
    HeldFile(const std::filesystem::path& p, DWORD share, DWORD access = GENERIC_READ) {
        h_ = CreateFileW(p.c_str(), access, share, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    HeldFile(const HeldFile&) = delete;
    HeldFile& operator=(const HeldFile&) = delete;
    ~HeldFile() { release(); }
    bool held() const { return h_ != INVALID_HANDLE_VALUE; }
    HANDLE handle() const { return h_; }
    void release() {
        if (h_ != INVALID_HANDLE_VALUE) CloseHandle(h_);
        h_ = INVALID_HANDLE_VALUE;
    }

private:
    HANDLE h_ = INVALID_HANDLE_VALUE;
};

/// exportgltf::set_retry_observer for the scope.
class ScopedRetryObserver {
public:
    explicit ScopedRetryObserver(std::function<void(const castlemist::exportgltf::RetryEvent&)> f) {
        castlemist::exportgltf::set_retry_observer(std::move(f));
    }
    ScopedRetryObserver(const ScopedRetryObserver&) = delete;
    ScopedRetryObserver& operator=(const ScopedRetryObserver&) = delete;
    ~ScopedRetryObserver() { castlemist::exportgltf::set_retry_observer(nullptr); }
};

/// core::set_write_atomic_fault_hook for the scope.
class ScopedFaultHook {
public:
    explicit ScopedFaultHook(std::function<unsigned long(castlemist::core::AtomicStep, const std::string&)> f) {
        castlemist::core::set_write_atomic_fault_hook(std::move(f));
    }
    ScopedFaultHook(const ScopedFaultHook&) = delete;
    ScopedFaultHook& operator=(const ScopedFaultHook&) = delete;
    ~ScopedFaultHook() { castlemist::core::set_write_atomic_fault_hook(nullptr); }
};

/// exportgltf::set_classic_delete_for_tests(true) for the scope: deletes leave
/// a name "delete pending" while another handle is open, as on a file system
/// without POSIX delete.
class ScopedClassicDelete {
public:
    ScopedClassicDelete() { castlemist::exportgltf::set_classic_delete_for_tests(true); }
    ScopedClassicDelete(const ScopedClassicDelete&) = delete;
    ScopedClassicDelete& operator=(const ScopedClassicDelete&) = delete;
    ~ScopedClassicDelete() { castlemist::exportgltf::set_classic_delete_for_tests(false); }
};

/// exportgltf::swap_wait_seam_for_tests for the scope (review R24 L2): retry
/// loops and skybox exports run *on this thread* wait @p op per operation and
/// @p total per export, not the production 30 s (owned_dir.h kTransientBudget,
/// kExportWait). Thread-local, so it never reaches another thread's export;
/// the limits are installed as one pair, an outer scope's fake clock is kept,
/// and the end of the scope puts back exactly what was there before (an outer
/// ScopedWaitLimits, or the process default, bounded_waits).
class ScopedWaitLimits {
public:
    ScopedWaitLimits(std::chrono::milliseconds op, std::chrono::milliseconds total) {
        seam_.limits = {op, total};
        prev_ = castlemist::exportgltf::swap_wait_seam_for_tests(&seam_);
        if (prev_) {
            seam_.now = prev_->now;
            seam_.sleep = prev_->sleep;
        }
    }
    ScopedWaitLimits(const ScopedWaitLimits&) = delete;
    ScopedWaitLimits& operator=(const ScopedWaitLimits&) = delete;
    ~ScopedWaitLimits() { castlemist::exportgltf::swap_wait_seam_for_tests(prev_); }

private:
    castlemist::exportgltf::WaitSeam seam_;
    const castlemist::exportgltf::WaitSeam* prev_ = nullptr;
};

/// A fake clock for the retry loops on this thread, for the scope (R24 L3):
/// a sleep advances it by exactly the time asked and nothing else does, so
/// what a wait is charged -- its sleeps; attempts take no time on it -- is
/// exact, and a test can check both bounds. The limits in force are kept.
/// @p alsoSleep: each sleep also passes for real, so a real scanner that
/// refuses some other file meanwhile is still given real time to let go
/// (an export test; the fake time stays exact).
class ScopedFakeWaitClock {
public:
    using Clock = std::chrono::steady_clock;
    explicit ScopedFakeWaitClock(bool alsoSleep = false) {
        prev_ = castlemist::exportgltf::swap_wait_seam_for_tests(&seam_);
        seam_.limits = prev_ ? prev_->limits : castlemist::exportgltf::WaitLimits{};
        seam_.now = [this] { return now_; };
        seam_.sleep = [this, alsoSleep](Clock::duration d) {
            now_ += d;
            if (alsoSleep) std::this_thread::sleep_for(d);
        };
    }
    ScopedFakeWaitClock(const ScopedFakeWaitClock&) = delete;
    ScopedFakeWaitClock& operator=(const ScopedFakeWaitClock&) = delete;
    ~ScopedFakeWaitClock() { castlemist::exportgltf::swap_wait_seam_for_tests(prev_); }
    /// The fake time since the scope began.
    Clock::duration elapsed() const { return now_ - kStart; }
    /// Let @p d pass, as a slow attempt would.
    void advance(Clock::duration d) { now_ += d; }

private:
    static constexpr Clock::time_point kStart = Clock::time_point(std::chrono::hours(1));
    castlemist::exportgltf::WaitSeam seam_;
    const castlemist::exportgltf::WaitSeam* prev_ = nullptr;
    Clock::time_point now_ = kStart;
};

/// Whether the volume of folder @p dir deletes with POSIX semantics (the name
/// goes while another handle is open: NTFS, Windows 10 1709+), tried on a file
/// of its own there. A test that needs the name gone at once asserts that only
/// where this holds, and the legacy behaviour elsewhere.
inline bool posix_delete_supported(const std::filesystem::path& dir) {
    const std::filesystem::path p = dir / "posix_delete_probe.tmp";
    const HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    struct {
        DWORD Flags;
    } ex{0x1 /*DELETE*/ | 0x2 /*POSIX_SEMANTICS*/};
    const bool posix = SetFileInformationByHandle(h, static_cast<FILE_INFO_BY_HANDLE_CLASS>(21), &ex, sizeof ex) != 0;
    if (!posix) {
        FILE_DISPOSITION_INFO d{TRUE};
        SetFileInformationByHandle(h, FileDispositionInfo, &d, sizeof d);
    }
    CloseHandle(h);
    return posix;
}

} // namespace castlemist::test

#endif
