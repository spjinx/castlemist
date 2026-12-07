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

#include <cwchar>
#include <mutex>

namespace castlemist::ui {

using castlemist::db::BuildPhase;
using castlemist::db::BuildProgress;
using castlemist::db::PendingIndex;

namespace {

std::mutex g_progress_mutex;
BuildProgress g_progress;

std::wstring pct(size_t done, size_t total) {
    wchar_t s[96];
    if (total > 0)
        swprintf(s, 96, L"%zu / %zu (%.0f%%)", done, total, 100.0 * static_cast<double>(done) / static_cast<double>(total));
    else
        swprintf(s, 96, L"%zu", done);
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

std::wstring index_progress_text(const BuildProgress& p) {
    const wchar_t* cancel = L" - File > Build Index to cancel";
    switch (p.phase) {
    case BuildPhase::LoadingMft: return std::wstring(L"Building index: loading the archive's file table...") + cancel;
    case BuildPhase::Reading:
        return L"Building index: reading entries " + pct(p.processed + p.skipped, p.total) + cancel;
    case BuildPhase::Checking:
        // Every entry is read, but the index is not finished: say so, or 100% looks done.
        if (p.steps == 0) return std::wstring(L"Building index: all entries read; checking the index...") + cancel;
        return L"Building index: all entries read; checking the index " + pct(p.step, p.steps) + cancel;
    case BuildPhase::Finalizing: return L"Building index: finishing the index file...";
    case BuildPhase::Publishing: return L"Building index: publishing the new index...";
    }
    return L"Building index...";
}

std::wstring index_close_question(BuildPhase phase, const std::wstring& db_path) {
    const std::wstring working = db_path + L".working";
    const wchar_t* phase_text = phase == BuildPhase::Finalizing || phase == BuildPhase::Publishing
                                  ? L"The index is being finalized or published."
                                  : L"An index build is still running.";
    return std::wstring(phase_text) + L"\n\nQuit when the index operation reaches a safe point? "
           L"Castlemist will wait for it to stop. To resume later, choose File > Build Index DB "
           L"and save to the same destination. The builder checks any saved work in\n" + working + L".";
}

std::wstring index_publish_offer(const PendingIndex& pending, const std::wstring& db_path) {
    return L"A completed index was found at\n" + working_of(pending, db_path) +
           L"\n\nSource archive\n" + utf8_to_wide(pending.dat_path) +
           L"\n\nPublish it as\n" + db_path +
           L"\n\nCastlemist checks the archive's file table and the saved index before publishing.";
}

} // namespace castlemist::ui
