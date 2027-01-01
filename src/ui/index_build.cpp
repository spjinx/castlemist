/// @file
/// @brief File > Build Index DB: status, close-prompt and result texts, and the
///        startup recovery prompt.

#include "detail/index_build.h"

#include "detail/app_state.h"  // utf8_to_wide

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwchar>
#include <filesystem>
#include <mutex>

namespace castlemist::ui {

using castlemist::db::BuildPhase;
using castlemist::db::BuildProgress;
using castlemist::db::PendingIndex;

namespace {

std::mutex g_progress_mutex;
BuildProgress g_progress;

/// The steps before the reading, times this: checking every row, then putting the file in its
/// place. Measured on the whole archive, 1.1 to 1.3.
constexpr double kAfterReading = 1.2;
/// And at least this for each file of the archive: a build that goes on from a stopped one is
/// ready to read much sooner, and checks as long.
constexpr double kAfterReadingPerFile = 30e-6;

std::wstring gigabytes(uint64_t bytes) {
    wchar_t s[32];
    // Up, never down: it is an amount to make room for.
    swprintf(s, 32, L"%.1f GB", std::ceil(static_cast<double>(bytes) / 1e8) / 10.0);
    return s;
}

std::wstring working_of(const PendingIndex& p, const std::wstring& db_path) {
    return p.working_path.empty() ? db_path + L".working" : utf8_to_wide(p.working_path);
}

} // namespace

void set_index_progress(const BuildProgress& p) {
    std::lock_guard<std::mutex> lock(g_progress_mutex);
    g_progress = p;
}

BuildProgress index_progress() {
    std::lock_guard<std::mutex> lock(g_progress_mutex);
    return g_progress;
}

void IndexClock::start(double now) {
    *this = {};
    start_ = phase_start_ = now;
}

void IndexClock::heard(const BuildProgress& p, double now) {
    if (p.phase != phase_) {
        if (phase_ < BuildPhase::Reading && p.phase >= BuildPhase::Reading) before_ = now - start_;
        // The last steps count as one.
        if (!(phase_ >= BuildPhase::Checking && p.phase > phase_)) phase_start_ = now;
        phase_ = p.phase;
    }
    const double here = now - phase_start_,
                 after = std::max(before_ * kAfterReading, static_cast<double>(p.total) * kAfterReadingPerFile);
    if (phase_ == BuildPhase::Reading) {
        // The first files say little about the rest.
        const double done = p.work_total ? static_cast<double>(p.work) / static_cast<double>(p.work_total) : 0;
        if (here < 3 || done < 0.02) return;
        left_ = here * (1 - done) / done + after;
    } else if (phase_ >= BuildPhase::Checking) {
        left_ = std::max(1.0, after - here);
    } else {
        return;
    }
    const double whole = now - start_ + left_;
    part_ = std::clamp(static_cast<float>((now - start_) / whole), std::max(part_, 0.0f), 0.99f);
}

std::wstring time_left_text(double seconds) {
    if (seconds < 50) return L"less than a minute left";
    const int minutes = static_cast<int>(std::lround(seconds / 60));
    return minutes <= 1 ? L"about a minute left" : L"about " + std::to_wstring(minutes) + L" minutes left";
}

std::wstring index_progress_text(const BuildProgress& p, const IndexClock& clock, bool update, bool menu_hint) {
    std::wstring s = update ? L"Updating the index: " : L"Building the index: ";
    if (p.phase >= BuildPhase::Finalizing) return s + L"putting the new one in its place...";
    if (p.phase >= BuildPhase::Reading && clock.part() >= 0)
        s += std::to_wstring(static_cast<int>(clock.part() * 100)) + L"%, " + time_left_text(clock.seconds_left());
    else
        s += p.phase < BuildPhase::Reading ? L"getting ready..." : p.phase == BuildPhase::Reading ? L"reading the game's files..." : L"checking it...";
    if (menu_hint) s += L" - File > Build Index to stop";
    return s;
}

std::wstring index_place_trouble(const std::wstring& path) {
    const DWORD is = GetFileAttributesW(path.c_str());
    if (is != INVALID_FILE_ATTRIBUTES && (is & FILE_ATTRIBUTE_READONLY))
        return L"Your index file is read-only: choose where to save the new one";
    // Beside the index, where the new one is made. The file goes when it is closed.
    const HANDLE f = CreateFileW((path + L".write-test").c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_ALWAYS,
                                 FILE_ATTRIBUTE_HIDDEN | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (f == INVALID_HANDLE_VALUE)
        return L"Castlemist cannot write in the folder of your index: choose where to save the new one";
    CloseHandle(f);
    return {};
}

std::wstring index_room_trouble(const std::wstring& path, uint64_t need, uint64_t free) {
    if (free >= need) return {};
    const std::wstring drive = std::filesystem::path(path).root_name().wstring();
    return L"Updating the index needs " + gigabytes(need) + L" of free space" + (drive.empty() ? L"" : L" on " + drive) +
           L", and there is " + gigabytes(free) + L". Make some room, then try again. Your index stays as it is.";
}

std::wstring index_close_question(BuildPhase phase, const std::wstring& db_path) {
    const std::wstring working = db_path + L".working";
    const wchar_t* phase_text = phase == BuildPhase::Finalizing || phase == BuildPhase::Publishing
                                  ? L"The index is being finalized or published."
                                  : L"An index build is still running.";
    return std::wstring(phase_text) + L"\n\nQuit when the index operation reaches a safe point? "
           L"Castlemist will wait for it to stop. To go on later, update the index again, or choose "
           L"File > Build Index DB and save to the same destination. The builder checks any saved work in\n" + working + L".";
}

std::wstring index_publish_offer(const PendingIndex& pending, const std::wstring& db_path) {
    return L"A completed index was found at\n" + working_of(pending, db_path) +
           L"\n\nSource archive\n" + utf8_to_wide(pending.dat_path) +
           L"\n\nPublish it as\n" + db_path +
           L"\n\nCastlemist checks the archive's file table and the saved index before publishing.";
}

} // namespace castlemist::ui
