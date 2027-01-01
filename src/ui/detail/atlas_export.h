/// @file
/// @brief The baked UV atlas export, on a thread of its own (atlas_export.cpp).
///
/// The bake draws with the Game 1:1 view, which only the window's thread may do. So the job has a
/// hidden view of its own, the worker does everything else, and it hands the short pieces that
/// draw to that view's window: one at a time, between the window's own messages.
///
/// @warning Not a public header -- internal to `src/ui/`. Every function runs on the UI thread.

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/ui/export_jobs.h"

namespace castlemist::ui {

struct AtlasExportIn {
    std::shared_ptr<ModelPreview> model;   ///< a copy of its own: the bake changes it
    std::string dat_path;
    uint32_t row = 0;                      ///< the model's row in that archive
    uint32_t file_id = 0;                  ///< its file id, 0 when not known
    uint64_t material_set = 0;             ///< the named set of materials on show, 0: the first
    std::set<uint32_t> materials;          ///< ModelMaterialCPU::index of those to bake
    bool game_light = false;
    std::optional<castlemist::gw2bgfxview::ViewTurn> turn;   ///< how the user turned it
    uint32_t resolution = 2048;
    std::wstring path;                     ///< the .glb
    HWND main_view = nullptr;              ///< the main Game 1:1 surface's window, or null: no bake
    ExportJob job;
};

struct AtlasExportResult {
    castlemist::exportgltf::GltfExportResult gltf;
    std::string humanoid_note, note;
    bool cancelled = false;   ///< then there is no new file
};

/// An atlas export runs (one at a time; the others wait).
bool atlas_export_running();
/// Starts it, or has it wait for those before it. @p done runs on this thread, from the message
/// loop (at once when it cannot start), unless stop_atlas_export() came first.
void begin_atlas_export(AtlasExportIn in, std::function<void(const AtlasExportResult&)> done);
/// Cancels the running one and those that wait, and closes its view. Call before
/// gw2bgfxview::shutdown(): the bake holds what it made on that device. True when there was one.
bool stop_atlas_export();
/// Waits up to @p ms for its thread to end; true when none runs.
bool wait_atlas_export(int ms);

} // namespace castlemist::ui
