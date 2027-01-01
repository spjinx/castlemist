/// @file
/// @brief The exports that run now, for the line with a bar that the windows show.
/// @ingroup ui
///
/// An export takes a job when it starts and reports its steps to it (core::JobProgress). The
/// main window shows every job, a tool window its own. A job leaves the list when it is
/// finished or when nothing holds it any more, so a failed or thrown export never leaves a bar.

#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/core/job_progress.h"

namespace castlemist::ui {

enum class ExportOwner { Main, Character, Creation, Npc, Armor, Music, Lines, Mounts, Emotes };

using ExportJob = std::shared_ptr<core::JobProgress>;

/// A new export: @p title is what it makes ("VRChat export: Test"). @p can_cancel: its line has a
/// Cancel button, which sets @p cancel (a flag that outlives the job), or the job's own flag.
ExportJob begin_export_job(ExportOwner owner, std::string title, bool can_cancel, std::atomic<bool>* cancel = nullptr);

struct ExportJobView {
    int id = 0;
    std::string title;
    std::string step;        ///< "2 of 5: Making the FBX in Blender (3 of 40 animations)"
    std::string time;        ///< the time passed, "1:23"
    float progress = -1.0f;  ///< 0..1, or -1 for a moving bar
    bool can_cancel = false;
    bool stopping = false;   ///< Cancel was clicked
    bool operator==(const ExportJobView&) const = default;
};
/// The running exports, oldest first: @p owner's only, or all.
std::vector<ExportJobView> export_job_views(std::optional<ExportOwner> owner = std::nullopt);
void cancel_export_job(int id);
/// Waits up to @p ms for every running export to end (the app is closing). True when none runs.
bool wait_export_jobs(int ms);

} // namespace castlemist::ui
