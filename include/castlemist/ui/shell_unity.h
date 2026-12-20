/// @file
/// @brief The two messages of "Export to Unity project" (src/ui/unity_export.cpp),
///        for the shell's screenshot tour: it shows them as the export does,
///        without exporting.
///
/// Every function runs on the UI thread.

#pragma once

#include <windows.h>

#include <functional>

#include "castlemist/exportgltf/unity_project.h"

namespace castlemist::ui {

/// The question before an export writes over Castlemist's previous export at
/// @p target ("Replace your last export of ...?", Replace / Cancel). @p answer gets
/// true for Replace.
void ask_unity_replace(HWND owner, const castlemist::exportgltf::UnityTarget& target,
                       std::function<void(bool)> answer);
/// The message after an export: what was written and where, missing textures,
/// what to do next (exportgltf::unity_export_message), with an icon by how it went.
void show_unity_export_message(HWND owner, const castlemist::exportgltf::UnityExportSummary& s);

} // namespace castlemist::ui
