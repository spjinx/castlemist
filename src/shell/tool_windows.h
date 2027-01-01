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
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/character/manifest.h"
#include "castlemist/ui/shell_world_map.h"

struct Gw2Dat;
namespace slint { class Window; }
namespace castlemist::ui { class ModelSurface; }

namespace castlemist::ui { class ModelSurface; }
namespace castlemist::ui::shell {
class ArmorTool;
class PropFinderTool;
class NpcTool;
class RipperTool;
class AchievementTool;
class GemStoreTool;
class CompareTool;
class MountTool;
class EmoteTool;
class MuseumTool;
class OnePageTool;
struct PageThing;
class BuildTool;
class WorldMapTool;
class CollectibleTool;
class BookTool;
class TalkTool;
class TransformationTool;
class AddonTool;
class RecipeTool;
class StoryTool;
class FavoritesTool;
class KeysTool;
class WhatsNewTool;
class ManifestTool;
class MusicTool;
class UnusedTool;
class PictureSearchTool;
class ExeShaderTool;
class SpokenTool;
struct SpokenQuery;
class ChatLinkTool;
class EmblemTool;
class SkillTool;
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

/// @p at: where it opens, as left, top, width and height; null: where Windows puts it.
void open_npc_window(HWND owner, const RECT* at = nullptr);
void open_armor_window(HWND owner);
void open_ripper_window(HWND owner);
/// Tools > What's new: what the last game update brought.
void open_whats_new_window(HWND owner);
/// Tools > Manifests (manifests_window.cpp). With @p base, the groups that hold that entry.
void open_manifests_window(uint32_t base = 0);
void install_manifests_window(App& app);
void close_manifests_window();
/// Tools > Music player: the game's music by map (music_window.cpp). Closing it ends the music.
void open_music_window();
void install_music_window(App& app);
void close_music_window();
/// Tools > Files nothing uses (unused_window.cpp).
void open_unused_window();
void install_unused_window(App& app);
void close_unused_window();
/// Tools > Search by picture (picture_search_window.cpp). @p like: at once with this texture of the archive.
void open_picture_search_window(uint32_t like = 0);
void install_picture_search_window(App& app);
void close_picture_search_window();
/// Tools > Shaders in the game program (exe_shaders_window.cpp).
void open_exe_shaders_window();
void install_exe_shaders_window(App& app);
void close_exe_shaders_window();
/// Tools > Spoken lines (spoken_window.cpp).
void open_spoken_window();
void install_spoken_window(App& app);
void close_spoken_window();
/// Opens it with the lines that have these texts alone. @p of: what they are the lines of.
void show_spoken_lines(const std::string& of, std::vector<uint32_t> texts);
/// Tools > Achievements (achievements_window.cpp).
void open_achievements_window();
void install_achievements_window(App& app);
void close_achievements_window();
/// Tools > Gem Store (gem_store_window.cpp).
void open_gem_store_window();
void install_gem_store_window(App& app);
void close_gem_store_window();
/// Tools > Compare (compare_window.cpp), with these two base ids; 0 leaves a side as it is.
void open_compare_window(uint32_t left = 0, uint32_t right = 0);
void install_compare_window(App& app);
void close_compare_window();
/// The file picked with "Compare with..." in the list, waiting for the second one; 0: none.
uint32_t compare_first();
void set_compare_first(uint32_t base);
/// Tools > Mounts and more (mounts_window.cpp).
void open_mounts_window();
void install_mounts_window(App& app);
void close_mounts_window();
/// Tools > Emotes and finishers (emotes_window.cpp).
void open_emotes_window();
void play_finisher(uint32_t id);                         ///< there
void install_emotes_window(App& app);
void close_emotes_window();
/// Tools > All about it (one_page_window.cpp). With a thing, at its page.
void open_one_page_window();
void open_one_page_window(const castlemist::ui::shell::PageThing& thing);
void install_one_page_window(App& app);
void close_one_page_window();
/// Tools > Museum (museum_window.cpp).
void open_museum_window();
void install_museum_window(App& app);
void close_museum_window();
/// Tools > Builds (builds_window.cpp).
void open_builds_window();
void install_builds_window(App& app);
void close_builds_window();
/// Opens the window with a build link in it, once the event loop comes round. False, and nothing
/// happens, when @p text is not a build link and nothing else.
bool take_build_link(const std::string& text);
/// Tools > World map (world_map_window.cpp). @p at_camera: it goes to where the Map Window's camera is.
void open_world_map_window(bool at_camera = false);
void install_world_map_window(App& app);
void close_world_map_window();
/// Opens it with these places marked.
void show_on_world_map(castlemist::ui::shell::WorldMapTool::Spots spots);
/// Tools > Find a prop (prop_finder_window.cpp). @p base: starts with that model, 0: with none; @p map_file:
/// on that map, when it stands there.
void open_prop_finder_window(uint32_t base = 0, uint32_t map_file = 0);
void install_prop_finder_window(App& app);
void close_prop_finder_window();
/// N, P and Esc in the Map Window, for a prop it was sent to from there. False: it was not.
bool prop_finder_step(int by);
/// Tools > Collectibles (collectibles_window.cpp).
void open_collectibles_window();
void install_collectibles_window(App& app);
void close_collectibles_window();
/// Tools > Books (books_window.cpp).
void open_books_window();
void install_books_window(App& app);
void close_books_window();
/// Tools > Dialogs: what people say aloud (talks_window.cpp).
void open_talks_window();
void install_talks_window(App& app);
void close_talks_window();
/// Tools > Skill preview: a character does a skill (skill_preview_window.cpp).
void open_skill_preview_window();
void install_skill_preview_window(App& app);
void close_skill_preview_window();

/// Tools > Add-ons, and the window an add-on's answer shows in (addons_window.cpp).
void open_addons_window();
void install_addons_window(App& app);
void close_addon_windows();
/// The buttons of the add-ons that are on and are for the file on show: "addon:<id>" with its
/// name, or "@addons" for more than one.
std::vector<std::pair<std::string, std::string>> addon_buttons();
/// Such a button was clicked, at @p x, @p y of the main window. False for any other action.
bool addon_clicked(const std::string& action, float x, float y);
/// Tools > Transformations (transformations_window.cpp).
void open_transformations_window();
void install_transformations_window(App& app);
void close_transformations_window();
/// Tools > Recipes (recipes_window.cpp).
void open_recipes_window();
void install_recipes_window(App& app);
void close_recipes_window();
/// Tools > Favorites (favorites_window.cpp).
void open_favorites_window();
void install_favorites_window(App& app);
void close_favorites_window();
/// And shows this list, with its name ready to be typed over when @p rename.
void show_favorites_list(const std::string& id, bool rename);
/// Tools > Stories (stories_window.cpp).
void open_stories_window();
void install_stories_window(App& app);
void close_stories_window();
/// Tools > All chat links: every link the archive can give (chat_links_window.cpp).
void open_chat_links_window();
/// The same, with one skill found in it and picked.
void show_skill_link(uint32_t skill);
/// Opens the Skill preview with the page of @p creature and plays @p skill, or its fight (cm::kFightShow).
void play_creature_skill(uint32_t creature, uint32_t skill);
void install_chat_links_window(App& app);
void close_chat_links_window();
/// Tools > Guild emblem (emblem_window.cpp).
void open_emblem_window();
/// The same, with a button that puts the emblem on a character. @p now: the one it wears. @p use says what
/// came of it. @p owner: who asked; forget_emblem_owner() takes the button away again.
void open_emblem_window_for(const void* owner, const castlemist::character::GuildEmblem& now,
                            std::function<std::string(const castlemist::character::GuildEmblem&)> use);
void forget_emblem_owner(const void* owner);
/// Its window, the emblem as armor shows it; an empty picture without one.
slint::Image emblem_image(const std::shared_ptr<const std::vector<uint8_t>>& rgba, int side);
void install_emblem_window(App& app);
void close_emblem_window();
void open_keys_window(HWND owner, std::function<void()> on_changed);
/// Tools > Character Creation: the editor over @p dat, in a 3D pane of its own.
void open_char_editor_window(HWND owner, Gw2Dat& dat);

/// The open windows and their controllers (null when closed or not ready yet).
HWND npc_top();
castlemist::ui::shell::NpcTool* npc_tool();
/// For the picture tour: the tab under the list (0 its page, 1 its skills, 2 clips, 3 uses, 4 lines), and the search box's words.
void npc_tab(int tab);
void npc_search_box(const std::string& text);
/// Shows a favorite, once the window is ready (NpcTool::show_favorite).
void npc_show_favorite(const std::string& kind, int64_t id);
void npc_point(float x, float y);   ///< moves the pointer there, for a button's tip
HWND armor_top();
void armor_show_favorite(const std::string& kind, int64_t id);
castlemist::ui::shell::ArmorTool* armor_tool();
HWND ripper_top();
castlemist::ui::shell::RipperTool* ripper_tool();
/// The Ripper's page: 0 pieces, 1 composition, 2 look.
void ripper_show_page(int page);
const slint::Window* ripper_ui();
void ripper_print();   ///< its 3D print button (print_window.h)
HWND keys_top();
castlemist::ui::shell::KeysTool* keys_tool();
HWND whats_new_top();
HWND manifests_top();
castlemist::ui::shell::ManifestTool* manifests_tool();
/// Also before it is open: then it opens there.
void place_manifests_window(int x, int y, int w, int h);
HWND music_top();
castlemist::ui::shell::MusicTool* music_tool();
/// For its tour: as place_manifests_window, and the list on the right after the tool picked a place.
void place_music_window(int x, int y, int w, int h);
void music_show_place();
void music_own_folder(const std::filesystem::path& dir);   ///< its playlists and settings go there, not to the user's
HWND unused_top();
castlemist::ui::shell::UnusedTool* unused_tool();
void unused_reveal(int row);
void place_unused_window(int x, int y, int w, int h);
HWND picture_search_top();
castlemist::ui::shell::PictureSearchTool* picture_search_tool();
void place_picture_search_window(int x, int y, int w, int h);
HWND exe_shaders_top();
castlemist::ui::shell::ExeShaderTool* exe_shaders_tool();
/// Types @p text into its search box and searches at once.
void search_exe_shaders(const std::string& text);
void show_exe_shaders_grid(bool grid);
bool exe_shaders_text_ready();   ///< the disassembly of the shader picked has landed
/// Also before it is open: then it opens there.
void place_exe_shaders_window(int x, int y, int w, int h);
HWND spoken_top();
castlemist::ui::shell::SpokenTool* spoken_tool();
void place_spoken_window(int x, int y, int w, int h);
/// For the picture tour: puts @p query into the window's boxes and searches; scrolls to @p part (0..1) of the list.
void spoken_boxes(const castlemist::ui::shell::SpokenQuery& query);
void spoken_scroll(float part);
/// The button "Show in NPC catalogue".
void spoken_show_npc();
/// The windows opened from now on play every sound as silence.
void mute_spoken_window();
HWND achievements_top();
castlemist::ui::shell::AchievementTool* achievement_tool();
void place_achievements_window(int x, int y, int w, int h);
void achievements_search_box(const std::string& text);   ///< and searches
void scroll_achievement_details(int percent);           ///< how far down they are
HWND gem_store_top();
castlemist::ui::shell::GemStoreTool* gem_store_tool();
void place_gem_store_window(int x, int y, int w, int h);
void gem_store_search_box(const std::string& text);      ///< and searches
void scroll_gem_store_details(int percent);              ///< how far down they are
HWND compare_top();
castlemist::ui::shell::CompareTool* compare_tool();
castlemist::ui::ModelSurface* compare_view(int side);
void place_compare_window(int x, int y, int w, int h);
void compare_search_box(int side, const std::string& text);   ///< and searches
/// How the two pictures show: 0 side by side, 1 wipe, 2 flip, 3 difference; 0 color, 1 alpha.
void compare_picture_view(int view, int channel, float zoom = 1, float x = 0.5f, float y = 0.5f);
void compare_play(const std::string& clip);                    ///< on both models
HWND mounts_top();
castlemist::ui::shell::MountTool* mount_tool();
void place_mounts_window(int x, int y, int w, int h);
void mounts_search_box(const std::string& text);         ///< and searches
void scroll_mounts(int px);                              ///< the right side, this far down
void mute_mounts();                                      ///< for the tours: no sound, and no pick is kept
int mount_sounds();                                      ///< so many would have been heard
HWND emotes_top();
castlemist::ui::shell::EmoteTool* emote_tool();
void place_emotes_window(int x, int y, int w, int h);
void mute_emotes();                                      ///< for the tour
int emote_sounds();                                      ///< so many would have been heard
HWND one_page_top();
castlemist::ui::shell::OnePageTool* one_page_tool();
void place_one_page_window(int x, int y, int w, int h);
void one_page_search_box(const std::string& text);       ///< and searches
void one_page_scroll(float down);                        ///< by that many pixels; 0: to the top
HWND museum_top();
castlemist::ui::shell::MuseumTool* museum_tool();
void place_museum_window(int x, int y, int w, int h);
void museum_search_box(const std::string& text);         ///< and searches
void museum_step(int dx, int dy);                        ///< as by the arrow keys
HWND builds_top();
castlemist::ui::shell::BuildTool* build_tool();
void place_builds_window(int x, int y, int w, int h);
void scroll_builds(float y);                             ///< to that far from the top
size_t builds_pictures();                                ///< how many it has
bool builds_reading();                                   ///< the text of what is picked is not there yet
HWND world_map_top();
castlemist::ui::shell::WorldMapTool* world_map_tool();
void place_world_map_window(int x, int y, int w, int h);
void world_map_search_box(const std::string& text);      ///< and searches
/// The frames the World map window drew since the last call, and the time they took to draw.
struct WorldMapFrames {
    unsigned count = 0;
    double ms = 0;
};
WorldMapFrames world_map_frames();
HWND prop_finder_top();
castlemist::ui::shell::PropFinderTool* prop_finder_tool();
void place_prop_finder_window(int x, int y, int w, int h);
HWND collectibles_top();
castlemist::ui::shell::CollectibleTool* collectible_tool();
void place_collectibles_window(int x, int y, int w, int h);
void scroll_collectibles(int row);                       ///< that row of pictures comes first
void collectibles_search_box(const std::string& text);   ///< and searches
HWND books_top();
void mute_books_window();
void point_at_books_window(float x, float y);     ///< for a tour: the pointer rests there
castlemist::ui::shell::BookTool* book_tool();
void place_books_window(int x, int y, int w, int h);
void books_search_box(const std::string& text);   ///< and searches
void books_key(const std::string& key);          ///< as if pressed in the window
HWND talks_top();
castlemist::ui::shell::TalkTool* talk_tool();
void place_talks_window(int x, int y, int w, int h);
void talks_search_box(const std::string& text);   ///< and searches
HWND emblem_top();
const slint::Window* emblem_ui();
castlemist::ui::shell::EmblemTool* emblem_tool();
/// Also before it is open: then it opens there.
void place_emblem_window(int x, int y, int w, int h);
HWND skill_preview_top();
castlemist::ui::shell::SkillTool* skill_preview_tool();
/// For its tour. Placed before it is open, it opens there; a muted one never makes a sound.
void place_skill_preview_window(int x, int y, int w, int h);
void mute_skill_preview();
void choose_in_skill_bar(int what);   ///< opens the list of a place of its skill bar, -1 closes it; for the tour
HWND addons_top();
HWND addon_answer_top();
castlemist::ui::shell::AddonTool* addon_tool();
castlemist::ui::ModelSurface* addon_surface();
void addon_ask(const std::string& id);          ///< asks whether to switch it on, as its switch does
void addon_answer_tab(int tab);
void place_addon_windows(int x, int y, int w, int h);
HWND transformations_top();
castlemist::ui::shell::TransformationTool* transformation_tool();
void place_transformations_window(int x, int y, int w, int h);
void scroll_transformations(int row);                       ///< that row comes first
void transformations_search_box(const std::string& text);   ///< and searches
HWND recipes_top();
void point_at_recipes_window(float x, float y);   ///< for a tour: the pointer rests there
castlemist::ui::shell::RecipeTool* recipe_tool();
void place_recipes_window(int x, int y, int w, int h);
void recipes_search_box(const std::string& text);        ///< and searches
HWND favorites_top();
castlemist::ui::shell::FavoritesTool* favorites_tool();
void place_favorites_window(int x, int y, int w, int h);
HWND stories_top();
castlemist::ui::shell::StoryTool* story_tool();
void place_stories_window(int x, int y, int w, int h);
void stories_search_box(const std::string& text);   ///< and searches
void scroll_story_details(int percent);             ///< how far down they are
HWND chat_links_top();
castlemist::ui::shell::ChatLinkTool* chat_links_tool();
/// For its tour. Placed before it is open, it opens there.
void place_chat_links_window(int x, int y, int w, int h);
void scroll_chat_links(size_t row);                    ///< that row comes first
void chat_links_search_box(const std::string& text);   ///< the box only: it does not search
castlemist::ui::shell::WhatsNewTool* whats_new_tool();
HWND char_top();
castlemist::ui::char_editor::CharCreator* char_tool();
class ClosetPanel;
ClosetPanel* char_closet();   ///< its Closet page (closet_panel.h)
const slint::Window* char_ui();
/// Character Creation's right side (0 the slot, 1 the meshes, 2 the wardrobe) and the slot picked; reads
/// everything again.
void char_show(int page, int slot);
/// Its wardrobe: types @p query in the search box, the number of skins on the list, and a click on one.
void char_find(const std::string& query);
int char_found();
/// Its Skin tone button: the colour dialog.
void char_pick_skin_tone();
void char_wear(int row);
void char_get_names();   ///< its Download names button
void char_point(float x, float y);   ///< the pointer over a place in its window, in Slint's pixels
/// Its wardrobe page's link row: open, with @p text in it; and used.
void char_link(const std::string& text, bool use);
void char_build(int race);   ///< another race picked, and Build pressed
void char_dye_helper();       ///< its Dye helper button
void char_emblem_window();    ///< its Guild emblem button
void emblem_put_on();         ///< that window's Put it on button
void char_random(int what);   ///< its random buttons (0 armor, 1 weapons, 2 the look, 3 dyes)
void char_undo(bool again);   ///< Undo, or Redo
void char_weapon_set(int set);   ///< a weapon set picked under the slots
void char_pose(int pose);        ///< a pose of its Moves page
void char_move();                ///< the round pad's Start or Stop there
void char_exports(bool open);    ///< the row with the export buttons
void char_versions();            ///< opens the list with the versions of the weapon in the slot on show
/// A click and a key as the window gets them; @p key: "z", with Shift "Z".
void char_click(float x, float y);
void char_key(const std::string& key, bool ctrl, bool shift);
std::string char_typed();     ///< the wardrobe's search box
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

/// CASTLEMIST_SHELL_NPC_TOUR=<dir>: the NPC catalogue as a creature book (npc_tour.cpp).
void start_npc_tour(App& app, const std::string& dir);
void stop_npc_tour();
/// CASTLEMIST_SHELL_CHAR_TOUR=<dir>: walks Character Creation the same way (char_tour.cpp).
void start_char_tour(App& app, const std::string& dir);
void stop_char_tour();

/// CASTLEMIST_SHELL_WHATS_NEW_TOUR=<dir>: walks What's new the same way (whats_new_tour.cpp).
void start_whats_new_tour(App& app, const std::string& dir);
void stop_whats_new_tour();
/// CASTLEMIST_SHELL_MANIFESTS_TOUR=<dir>: the same for Manifests (manifests_tour.cpp).
void start_manifests_tour(App& app, const std::string& dir);
void stop_manifests_tour();
/// CASTLEMIST_SHELL_MUSIC_TOUR=<dir>: the same for the Music player, without a sound (music_tour.cpp).
void start_music_tour(App& app, const std::string& dir);
void stop_music_tour();
/// CASTLEMIST_SHELL_UNUSED_TOUR=<dir>: the same for Files nothing uses (unused_tour.cpp).
void start_unused_tour(App& app, const std::string& dir);
void stop_unused_tour();
/// CASTLEMIST_SHELL_PICTURE_TOUR=<dir>: the same for Search by picture (picture_search_tour.cpp).
void start_picture_search_tour(App& app, const std::string& dir);
void stop_picture_search_tour();
/// CASTLEMIST_SHELL_EXE_SHADERS_TOUR=<dir>: the same for the shaders in the game program (exe_shaders_tour.cpp).
void start_exe_shaders_tour(App& app, const std::string& dir);
void stop_exe_shaders_tour();
/// CASTLEMIST_SHELL_SPOKEN_TOUR=<dir>: the same for Spoken lines, without a sound (spoken_tour.cpp).
void start_spoken_tour(App& app, const std::string& dir);
void stop_spoken_tour();
/// CASTLEMIST_SHELL_ACHIEVEMENTS_TOUR=<dir>: the same for Achievements (achievements_tour.cpp).
void start_achievements_tour(App& app, const std::string& dir);
void stop_achievements_tour();
/// CASTLEMIST_SHELL_GEM_STORE_TOUR=<dir>: the same for Gem Store (gem_store_tour.cpp).
void start_gem_store_tour(App& app, const std::string& dir);
void stop_gem_store_tour();
/// CASTLEMIST_SHELL_FILE_COMPARE_TOUR=<dir>: the same for Compare (file_compare_tour.cpp).
void start_file_compare_tour(App& app, const std::string& dir);
void stop_file_compare_tour();
/// CASTLEMIST_SHELL_MOUNTS_TOUR=<dir>: the same for Mounts and more (mounts_tour.cpp).
void start_mounts_tour(App& app, const std::string& dir);
void stop_mounts_tour();
/// CASTLEMIST_SHELL_EMOTES_TOUR=<dir>: the same for Emotes and finishers (emotes_tour.cpp).
void start_emotes_tour(App& app, const std::string& dir);
void stop_emotes_tour();
/// CASTLEMIST_SHELL_ONE_PAGE_TOUR=<dir>: the same for All about it (one_page_tour.cpp).
void start_one_page_tour(App& app, const std::string& dir);
void stop_one_page_tour();
/// CASTLEMIST_SHELL_MUSEUM_TOUR=<dir>: the same for the Museum (museum_tour.cpp).
void start_museum_tour(App& app, const std::string& dir);
void stop_museum_tour();
/// CASTLEMIST_SHELL_BUILDS_TOUR=<dir>: the same for Builds (builds_tour.cpp).
void start_builds_tour(App& app, const std::string& dir);
void stop_builds_tour();
void start_world_map_tour(App& app, const std::string& dir);
void stop_world_map_tour();
/// CASTLEMIST_SHELL_FIND_PROP_TOUR=<dir>: the same for Find a prop (prop_finder_tour.cpp).
void start_prop_finder_tour(App& app, const std::string& dir);
void stop_prop_finder_tour();
/// CASTLEMIST_SHELL_COLLECTIBLES_TOUR=<dir>: the same for Collectibles (collectibles_tour.cpp).
void start_collectibles_tour(App& app, const std::string& dir);
void stop_collectibles_tour();
/// CASTLEMIST_SHELL_BOOKS_TOUR=<dir>: the same for Books (books_tour.cpp).
void start_books_tour(App& app, const std::string& dir);
void stop_books_tour();
/// CASTLEMIST_SHELL_DIALOGS_TOUR=<dir>: the same for Dialogs (talks_tour.cpp).
void start_talks_tour(App& app, const std::string& dir);
void stop_talks_tour();
/// CASTLEMIST_SHELL_SKILLS_TOUR=<dir>: the same for the Skill preview, without a sound (skill_preview_tour.cpp).
void start_skill_preview_tour(App& app, const std::string& dir);
void stop_skill_preview_tour();
/// CASTLEMIST_SHELL_ADDONS_TOUR=<dir>: the same for the add-ons (addons_tour.cpp).
void start_addons_tour(App& app, const std::string& dir);
void stop_addons_tour();
/// CASTLEMIST_SHELL_TRANSFORMATIONS_TOUR=<dir>: the same for Transformations (transformations_tour.cpp).
void start_transformations_tour(App& app, const std::string& dir);
void stop_transformations_tour();
/// CASTLEMIST_SHELL_RECIPES_TOUR=<dir>: the same for Recipes (recipes_tour.cpp).
void start_recipes_tour(App& app, const std::string& dir);
void stop_recipes_tour();
/// CASTLEMIST_SHELL_FAVORITES_TOUR=<dir>: the same for Favorites and the star (favorites_tour.cpp).
void start_favorites_tour(App& app, const std::string& dir);
void stop_favorites_tour();
/// CASTLEMIST_SHELL_STARS_TOUR=<dir>: the same for the stars in the list windows (stars_tour.cpp).
void start_stars_tour(App& app, const std::string& dir);
void stop_stars_tour();
/// CASTLEMIST_SHELL_STORIES_TOUR=<dir>: the same for Stories (stories_tour.cpp).
void start_stories_tour(App& app, const std::string& dir);
void stop_stories_tour();
/// CASTLEMIST_SHELL_CHAT_LINKS_TOUR=<dir>: the same for All chat links (chat_links_tour.cpp).
void start_chat_links_tour(App& app, const std::string& dir);
void stop_chat_links_tour();
/// CASTLEMIST_SHELL_SMALL_TOUR=<dir>: every tool window at its smallest size (small_windows_tour.cpp).
void start_small_windows_tour(App& app, const std::string& dir);
void stop_small_windows_tour();
/// CASTLEMIST_SHELL_TOOLTIP_TOUR=<dir>: the "Tooltip" card in the windows that have it (tooltip_tour.cpp).
void start_tooltip_tour(App& app, const std::string& dir);
void stop_tooltip_tour();
/// CASTLEMIST_SHELL_EMBLEM_TOUR=<dir>: the same for Guild emblem (emblem_tour.cpp).
void start_emblem_tour(App& app, const std::string& dir);
void stop_emblem_tour();

} // namespace castlemist::shell
