/// @file
/// @brief The shell's own tool windows: the NPC catalogue, the armor sets, the
///        Character Ripper, the API key manager and the Character Creation editor as Slint windows
///        (ui/tools.slint) over castlemist/ui/shell_npc.h,
///        castlemist/ui/shell_armor.h,
///        castlemist/ui/shell_character.h and castlemist/ui/char_creator.h.
///
/// install_tool_windows registers them with the classic openers
/// (castlemist/ui/shell_tools.h), so Tools > Character Ripper, Tools > NPC
/// catalogue, the command palette and the data-status card open these. The
/// accessors below are for the screenshot tour (tools_tour.cpp).

#pragma once

#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>

struct Gw2Dat;

namespace castlemist::ui::shell {
class ArmorTool;
class NpcTool;
class RipperTool;
class KeysTool;
class WhatsNewTool;
class ManifestTool;
} // namespace castlemist::ui::shell
namespace castlemist::ui::char_editor {
class CharCreator;
class CharWardrobe;
}

namespace castlemist::shell {

class App;

/// Once the classic window is embedded. Also starts the tools tour when
/// CASTLEMIST_SHELL_TOOLS_TOUR (or one of the other tours below) names a folder.
void install_tool_windows(App& app);
/// The shell is quitting: closes every tool window and takes the openers back.
void close_tool_windows();

void open_npc_window(HWND owner);
void open_armor_window(HWND owner);
void open_ripper_window(HWND owner);
/// Tools > What's new: what the last game update brought.
void open_whats_new_window(HWND owner);
/// Tools > Manifests (manifests_window.cpp). With @p base, the groups that hold that entry.
void open_manifests_window(uint32_t base = 0);
void install_manifests_window(App& app);
void close_manifests_window();
void open_keys_window(HWND owner, std::function<void()> on_changed);
/// Tools > Character Creation: the editor over @p dat, in a 3D pane of its own.
void open_char_editor_window(HWND owner, Gw2Dat& dat);

/// The open windows and their controllers (null when closed or not ready yet).
HWND npc_top();
castlemist::ui::shell::NpcTool* npc_tool();
/// For the picture tour: the tab under the list (0 clips, 1 uses, 2 lines), and the search box's words.
void npc_tab(int tab);
void npc_search_box(const std::string& text);
HWND armor_top();
castlemist::ui::shell::ArmorTool* armor_tool();
HWND ripper_top();
castlemist::ui::shell::RipperTool* ripper_tool();
/// The Ripper's page: 0 pieces, 1 composition, 2 look.
void ripper_show_page(int page);
HWND keys_top();
castlemist::ui::shell::KeysTool* keys_tool();
HWND whats_new_top();
HWND manifests_top();
castlemist::ui::shell::ManifestTool* manifests_tool();
/// Also before it is open: then it opens there.
void place_manifests_window(int x, int y, int w, int h);
castlemist::ui::shell::WhatsNewTool* whats_new_tool();
HWND char_top();
castlemist::ui::char_editor::CharCreator* char_tool();
/// Character Creation's right side (0 the slot, 1 the meshes, 2 the wardrobe) and the slot picked; reads
/// everything again.
void char_show(int page, int slot);
/// Its wardrobe: types @p query in the search box, the number of skins on the list, and a click on one.
void char_find(const std::string& query);
int char_found();
void char_wear(int row);
void char_get_names();   ///< its Download names button
castlemist::ui::char_editor::CharWardrobe* char_wardrobe();
void close_tool_window(HWND top);
/// Frames Slint has drawn on an open tool window (0 on the software renderer).
int tool_window_frames(HWND top);
/// Moves and sizes an open tool window (physical pixels).
void place_tool_window(HWND top, int x, int y, int w, int h);

/// CASTLEMIST_SHELL_TOOLS_TOUR=<dir>: opens both tools, previews an NPC and a
/// character, writes a PNG of each into <dir> with a tools-tour.txt of what
/// happened, and closes the application (tools_tour.cpp).
void start_tools_tour(App& app, const std::string& dir);
/// CASTLEMIST_SHELL_ARMOR_TOUR=<dir>: the same for the Armor sets window: the list,
/// a set, a dyed set, a charr and an asura, a search and each export into <dir>.
void start_armor_tour(App& app, const std::string& dir);
void stop_tools_tour();

/// CASTLEMIST_SHELL_CHAR_TOUR=<dir>: walks Character Creation the same way (char_tour.cpp).
void start_char_tour(App& app, const std::string& dir);
void stop_char_tour();

/// CASTLEMIST_SHELL_WHATS_NEW_TOUR=<dir>: walks What's new the same way (whats_new_tour.cpp).
void start_whats_new_tour(App& app, const std::string& dir);
void stop_whats_new_tour();
/// CASTLEMIST_SHELL_MANIFESTS_TOUR=<dir>: the same for Manifests (manifests_tour.cpp).
void start_manifests_tour(App& app, const std::string& dir);
void stop_manifests_tour();

} // namespace castlemist::shell
