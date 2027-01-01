/// @file
/// @brief Homestead layouts in the Map Window: asking for one, reading it off the UI thread, and
///        handing it to the window that shows it (world/homestead_lookup.h finds what it means).
///
/// A layout opens its own map: the window is made new for it, on the map its map id names, with the
/// decorations placed among the map's props (group kHomesteadGroup) before the world comes in. The
/// window takes its HomesteadForWindow as it is made; one nobody took goes with the next open.
///
/// Every function here runs on the UI thread.
#pragma once

#include "castlemist/armor/stand_figure.h"
#include "castlemist/world/homestead_lookup.h"

#include <windows.h>
#include <oleidl.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace castlemist::ui {

/// @brief What each of HomesteadPlan::stands holds, by the same index, found and ready to build.
using HomesteadStandLooks = std::vector<castlemist::armor::StandLook>;
/// @brief Finds them. Needs the content map in memory, as resolve_homestead; null when the layout has none.
std::shared_ptr<const HomesteadStandLooks> find_stand_looks(Gw2Dat& dat, const castlemist::world::HomesteadPlan& plan);

/// @brief What a stand holds, in lines for a person: skins, dyes, pose, and what is not as in the game.
std::string stand_text(const castlemist::armor::StandLook& look);
/// @brief The same for a decoration whose payload is no figure or weapon on show: a sign's words, or why it is empty.
std::string payload_text(const castlemist::world::HomesteadProp& prop);

/// @brief What a Map window about to open starts with.
struct HomesteadForWindow {
    std::shared_ptr<const castlemist::world::HomesteadPlan> plan;   ///< null: the map without a layout
    std::shared_ptr<const HomesteadStandLooks> stands;              ///< null: none
    uint32_t mapFileId = 0;
    uint64_t archive = 0;      ///< archive_generation() when it was read
    std::wstring note;         ///< said before the count: why this map
};

/// @brief Where a layout is shown, or why it is not. @p open: the map in the Map Window (0: none);
///        @p same: it is the file the layout names. Pure.
struct HomesteadTarget {
    uint32_t mapFileId = 0;   ///< 0: nowhere, and `text` says why
    std::wstring text;        ///< else a note for the window, or empty
};
HomesteadTarget homestead_target(const castlemist::world::HomesteadPlan& plan, uint32_t open, bool same);

/// @brief Asks for a layout file (Windows' file window), then opens it. Returns at once.
void ask_homestead_layout(HWND owner);
/// @brief Reads the layout at @p path and shows it in the Map Window, or says why not. Returns at
///        once. A second call replaces the first.
void open_homestead_layout(const std::wstring& path);
/// @brief The same for the layout opened last, from the archive that is open now. False without one.
bool open_homestead_again();
/// @brief The Map Window's map again without its layout, the camera where it is.
void remove_homestead_layout();

/// @brief The layout waiting for a window of map @p mapFileId; whatever waited is gone after this.
HomesteadForWindow take_homestead(uint32_t mapFileId);
/// @brief An open of its own (the user picked a map): nothing waits any more.
void forget_homestead();
/// @brief The layout the Map Window shows on map @p mapFileId, for that map's exports; null without one.
std::shared_ptr<const castlemist::world::HomesteadPlan> homestead_on_map(uint32_t mapFileId);
/// @brief The main window closes.
void stop_homestead();

/// @brief The drop target accept_file_drops() gives a window (one reference, the caller's).
IDropTarget* make_file_drop(std::function<void(const std::vector<std::wstring>&)> dropped);
/// @brief Files dropped on @p wnd or its child windows go to @p dropped, on a later turn of the
///        message loop. Replaces the window's drop target.
void accept_file_drops(HWND wnd, std::function<void(const std::vector<std::wstring>&)> dropped);
/// @brief Before @p wnd is destroyed.
void refuse_file_drops(HWND wnd);
/// @brief What the Map Window does with dropped files: opens the one layout among them.
void open_dropped_layout(const std::vector<std::wstring>& files);

} // namespace castlemist::ui
