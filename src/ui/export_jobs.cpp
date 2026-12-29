/// @file
/// @brief castlemist/ui/export_jobs.h.

#include "castlemist/ui/export_jobs.h"

#include "detail/app_state.h"

#include "castlemist/ui/shell_popups.h"

#include <commctrl.h>

#include <chrono>
#include <mutex>
#include <utility>

namespace castlemist::ui {
namespace {

struct Entry {
    int id = 0;
    ExportOwner owner = ExportOwner::Main;
    std::string title;
    bool can_cancel = false;
    std::weak_ptr<core::JobProgress> job;
};

std::mutex g_mutex;
std::vector<Entry> g_jobs;
int g_next_id = 1;

// The classic window (--classic) has no line of its own for exports: its status text and
// moving bar follow the oldest one.
void CALLBACK classic_tick(HWND, UINT, UINT_PTR id, DWORD) {
    const std::vector<ExportJobView> jobs = export_job_views();
    if (!g_app || !g_app->hwnd_progress || jobs.empty()) {
        KillTimer(nullptr, id);
        if (g_app && g_app->hwnd_progress) ShowWindow(g_app->hwnd_progress, SW_HIDE);
        return;
    }
    const ExportJobView& v = jobs.front();
    SetWindowTextW(g_app->hwnd_status_label, utf8_to_wide(v.title + "  " + v.step + "  " + v.time).c_str());
    if (!(GetWindowLongW(g_app->hwnd_progress, GWL_STYLE) & WS_VISIBLE)) {
        ShowWindow(g_app->hwnd_progress, SW_SHOW);
        SendMessageW(g_app->hwnd_progress, PBM_SETMARQUEE, TRUE, 30);
    }
}

} // namespace

ExportJob begin_export_job(ExportOwner owner, std::string title, bool can_cancel, std::atomic<bool>* cancel) {
    auto job = std::make_shared<core::JobProgress>(cancel);
    if (g_app && g_app->hwnd_progress && !shell::popup_hosted()) SetTimer(nullptr, 0, 500, classic_tick);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_jobs.push_back(Entry{g_next_id++, owner, std::move(title), can_cancel, job});
    return job;
}

std::vector<ExportJobView> export_job_views(std::optional<ExportOwner> owner) {
    std::vector<ExportJobView> out;
    std::lock_guard<std::mutex> lock(g_mutex);
    std::erase_if(g_jobs, [](const Entry& e) {
        const auto job = e.job.lock();
        return !job || job->finished();
    });
    for (const Entry& e : g_jobs) {
        if (owner && e.owner != *owner) continue;
        const auto job = e.job.lock();
        if (!job) continue;
        const core::JobProgress::State s = job->state();
        ExportJobView v;
        v.id = e.id;
        v.title = e.title;
        v.can_cancel = e.can_cancel;
        v.stopping = job->cancelled();
        v.step = v.stopping ? "Stopping..." : core::job_step_text(s);
        v.time = core::job_time_text(job->seconds());
        v.progress = v.stopping ? -1.0f : core::job_fraction(s);
        out.push_back(std::move(v));
    }
    return out;
}

void cancel_export_job(int id) {
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Entry& e : g_jobs)
        if (e.id == id && e.can_cancel)
            if (const auto job = e.job.lock()) job->cancel();
}

bool wait_export_jobs(int ms) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (!export_job_views().empty()) {
        if (std::chrono::steady_clock::now() >= until) return false;
        Sleep(10);
    }
    return true;
}

} // namespace castlemist::ui
