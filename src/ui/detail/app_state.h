/// @file
/// @brief The Win32 shell's shared state: window handles, control ids and the app model.
///
/// castlemist's UI is one window with one selected entry, so its state is one
/// struct. It is split across several translation units by *area of the window*
/// -- layout, preview, audio transport, video transport, content browser, file
/// commands, dialogs, window procedures -- and this header is the seam between
/// them.
///
/// @warning Not a public header -- internal to `src/ui/`.

#pragma once

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <optional>
#include <set>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/sliced.h"
#include "castlemist/ui/theme.h"

#include "castlemist/character/key_vault.h"
#include "castlemist/character/manifest.h"
#include "castlemist/db/data_status.h"
#include "castlemist/db/index_db.h"
#include "castlemist/exportgltf/gltf_export.h"
#include "castlemist/extract/entry_extractor.h"
#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"
#include "castlemist/format/map_names.h"
#include "castlemist/format/map_pictures.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/media/video_player.h"
#include "castlemist/render/d3d_renderer.h"
#include "castlemist/render/gw2bgfx_view.h"
#include "castlemist/render/model_renderer.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/armor_preview.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/BinaryParser.h"
#include "castlemist/ui/export_jobs.h"
#include "castlemist/ui/hexview.h"
#include "castlemist/ui/info_panel.h"
#include "castlemist/ui/mft_listview.h"
#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/splitter.h"
#include "castlemist/ui/struct_tree.h"
#include "castlemist/ui/texture_panel.h"
#include "index_columns.h"
#include "video_subtitles.h"

namespace castlemist::exportgltf::sky {
struct SkyInputs;
struct GroundOptions;
} // namespace castlemist::exportgltf::sky

namespace castlemist::ui {

namespace shell {
enum class WebDoc : int;
/// Hands the user's part choices to "Game 1:1", which forgets them when it loads the model.
void carry_parts_to_game_view();
/// The Portrait button (shell_model_portrait.cpp). Reset view: back from the portrait, and to the rest if
/// the button left it.
void end_portrait();
/// Game 1:1 has just loaded the model: it shows the portrait too if the other view does.
void carry_portrait_to_game_view();
void carry_pose_to_game_view();   ///< castlemist/ui/shell_pose.h
}

constexpr wchar_t kMainClassName[] = L"Gw2BrowserMain";
constexpr wchar_t kPreviewClassName[] = L"Gw2PreviewSurface";
constexpr wchar_t kModelClassName[] = L"Gw2ModelSurface";
/// The "Game 1:1" surface. A sibling of the model surface, not a replacement:
/// bgfx owns a device of its own and cannot share the one castlemist::render
/// created, so the two views get a window each and only one is shown at a time.
constexpr wchar_t kBgfxClassName[] = L"Gw2BgfxSurface";

constexpr int kSplitterThickness = 5;
// id row + Type/Container row + Content row + Era/Seen row
constexpr int kSearchBarHeight = 144;
constexpr int kMinPaneSize = 80;
constexpr int kTabHeight = 26;
constexpr int kToolbarHeight = 28;
constexpr int kStatusBarHeight = 26;
// Preview toolbar controls (layout_children): the common button width, the gap between
// controls, the image view's channel buttons ("RGB" is 8 px wider) and "Full atlas".
constexpr int kToolbarButtonW = 70;
constexpr int kToolbarGap = 6;
constexpr int kChannelButtonW = 36;
constexpr int kFullAtlasButtonW = 80;

/// Whether a toolbar control @p w wide, due at @p x on a row starting at @p row_left, goes
/// to the start of the next row instead: it would pass @p right. A row's first control
/// stays (clipped on a pane narrower than itself) rather than wrap again.
inline bool toolbar_wraps(int x, int w, int row_left, int right) { return x > row_left && x + w > right; }

/// A control's place on a wrapping toolbar: @p x from the pane's left edge, on row @p row.
struct ToolbarPlace {
    int x = 0;
    int row = 0;
};

/// @brief The still-image toolbar of a preview pane @p pane_w wide (review R45b L1).
///
/// Its groups, in order: Zoom in, Zoom out, Rotate, Fit and Alpha (one 70 px button each;
/// Alpha off shows RGB, on composites over a checkerboard); the channel buttons RGB, R, G,
/// B, A as one group (A alone is the alpha mask as greyscale); and, for a PIMG atlas, Full
/// atlas. A group that would pass the pane's edge starts the next row, so on a narrow pane
/// nothing runs over the splitter and the info panel and nothing overlaps; the image
/// surface starts below the last row. On a wide pane every group stays on the first row,
/// where it always was.
struct ImageToolbarLayout {
    std::array<ToolbarPlace, 5> buttons{};  ///< Zoom in, Zoom out, Rotate, Fit, Alpha
    ToolbarPlace channels{};                ///< the left edge of the RGB, R, G, B, A group
    ToolbarPlace full_atlas{};              ///< meaningful when laid out with the button
    int rows = 1;
};
/// The channel group's width: "RGB" is 8 px wider than R, G, B and A.
inline constexpr int kChannelGroupW = (kChannelButtonW + 8) + 4 * kChannelButtonW;
inline ImageToolbarLayout image_toolbar_layout(int pane_w, bool full_atlas) {
    ImageToolbarLayout l;
    const int right = pane_w - kToolbarGap;
    int x = kToolbarGap, row = 0;  // x: where the previous control ended (the row's left edge at first)
    auto place = [&](int w, int gap) {
        int at = x == kToolbarGap ? x : x + gap;
        if (toolbar_wraps(at, w, kToolbarGap, right)) {
            ++row;
            at = kToolbarGap;
        }
        x = at + w;
        return ToolbarPlace{at, row};
    };
    for (auto& b : l.buttons) b = place(kToolbarButtonW, kToolbarGap);
    l.channels = place(kChannelGroupW, 2 * kToolbarGap);
    if (full_atlas) l.full_atlas = place(kFullAtlasButtonW, 2 * kToolbarGap);
    l.rows = row + 1;
    return l;
}

/// Where "Full atlas" goes on the image toolbar of a preview pane @p pane_w wide: after the
/// channel buttons on their row, or at the start of the next row when it would pass the
/// pane's edge (a 1000 px window's default 590 px pane).
inline ToolbarPlace full_atlas_button_place(int pane_w) { return image_toolbar_layout(pane_w, true).full_atlas; }

constexpr UINT_PTR ID_FILE_OPEN = 1001;
constexpr UINT_PTR ID_FILE_EXPORT_COMPRESSED = 1002;
constexpr UINT_PTR ID_FILE_EXPORT_DECOMPRESSED = 1003;
constexpr UINT_PTR ID_FILE_EXIT = 1004;
constexpr UINT_PTR ID_FILE_LOAD_TEMPLATE = 1005;
constexpr UINT_PTR ID_FILE_LOAD_KEYS = 1006;
constexpr UINT_PTR ID_FILE_OPEN_INDEX = 1007;
constexpr UINT_PTR ID_TOOLS_DECODE_LINK = 1008;
constexpr UINT_PTR ID_FILE_OPEN_LOOSE = 1009;  // 1008 is taken; WM_COMMAND ids must be unique
// View > Theme.
constexpr UINT_PTR ID_FILE_BUILD_INDEX = 1014;  // build an index DB from a .dat
constexpr UINT_PTR ID_FILE_UPDATE_INDEX = 1031; // the open index anew, in its own place
constexpr UINT_PTR ID_VIEW_THEME_DARK   = 1010;
constexpr UINT_PTR ID_VIEW_THEME_LIGHT  = 1011;
constexpr UINT_PTR ID_VIEW_THEME_CUSTOM = 1012;
constexpr UINT_PTR ID_VIEW_THEME_ACCENT = 1013;
constexpr UINT_PTR ID_TOOLS_CHARACTER = 1019;      // Character Ripper (GW2 API) dialog
constexpr UINT_PTR ID_TOOLS_DOWNLOAD_NAMES = 1020; // fetch every game name into content_names.tsv
constexpr LPARAM kNamesAsked = 1;                  // with it: a button of a window asked, no question
constexpr UINT_PTR ID_TOOLS_DECODE_TOKEN = 1015;   // token/filename-bytes decoder popup
constexpr UINT_PTR ID_TOOLS_NPC_CATALOGUE = 1023;  // NPC catalogue window
constexpr UINT_PTR ID_TOOLS_DATA_STATUS = 1021;    // Data status window: is every export input current?
constexpr UINT_PTR ID_TOOLS_MAP_WINDOW = 1022;     // Map Window: fly/walk one map (ui/map_window.cpp)
constexpr UINT_PTR ID_TOOLS_SETUP = 1024;          // Set up castlemist: the guided first-run setup (ui/setup_wizard.cpp)
constexpr UINT_PTR ID_TOOLS_ARMOR_SETS = 1026;       // Armor sets window (castlemist/ui/shell_armor.h)
constexpr UINT_PTR ID_TOOLS_WHATS_NEW = 1027;        // What's new window (castlemist/ui/shell_whats_new.h)
constexpr UINT_PTR ID_TOOLS_MANIFESTS = 1028;        // Manifests window (castlemist/ui/shell_manifests.h)
constexpr UINT_PTR ID_TOOLS_UNUSED_FILES = 1041;     // Files nothing uses window (castlemist/ui/shell_unused.h)
constexpr UINT_PTR ID_TOOLS_PICTURE_SEARCH = 1210;   // Search by picture window (castlemist/ui/shell_picture_search.h)
constexpr UINT_PTR ID_TOOLS_EXE_SHADERS = 1033;      // Shaders in the game program window (castlemist/ui/shell_exe_shaders.h)
constexpr UINT_PTR ID_TOOLS_SPOKEN_LINES = 1035;     // Spoken lines window (castlemist/ui/shell_spoken.h)
constexpr UINT_PTR ID_TOOLS_HOMESTEAD = 1029;        // Open a homestead layout in the Map Window (detail/homestead_open.h)
constexpr UINT_PTR ID_TOOLS_MUSIC = 1032;            // Music player window (castlemist/ui/shell_music.h)
constexpr UINT_PTR ID_TOOLS_ACHIEVEMENTS = 1110;     // Achievements window (castlemist/ui/shell_achievements.h)
constexpr UINT_PTR ID_TOOLS_COLLECTIBLES = 1070;     // Collectibles window (castlemist/ui/shell_collectibles.h)
constexpr UINT_PTR ID_TOOLS_TRANSFORMATIONS = 1120;  // Transformations window (castlemist/ui/shell_transformations.h)
constexpr UINT_PTR ID_TOOLS_GEM_STORE = 1130;        // Gem Store window (castlemist/ui/shell_gem_store.h)
constexpr UINT_PTR ID_TOOLS_COMPARE = 1190;          // Compare window (castlemist/ui/shell_compare.h)
constexpr UINT_PTR ID_TOOLS_MOUNTS = 1250;           // Mounts and more window (castlemist/ui/shell_mounts.h)
constexpr UINT_PTR ID_TOOLS_MUSEUM = 1220;           // Museum window (castlemist/ui/shell_museum.h)
constexpr UINT_PTR ID_TOOLS_EMOTES = 1260;           // Emotes and finishers window (castlemist/ui/shell_emotes.h)
constexpr UINT_PTR ID_TOOLS_ONE_PAGE = 1270;         // All about it window (castlemist/ui/shell_one_page.h)
constexpr UINT_PTR ID_TOOLS_BUILDS = 1240;           // Builds window (castlemist/ui/shell_builds.h)
constexpr UINT_PTR ID_TOOLS_WORLD_MAP = 1230;        // World map window (castlemist/ui/shell_world_map.h)
constexpr UINT_PTR ID_TOOLS_FIND_PROP = 1280;        // Find a prop window (castlemist/ui/shell_prop_finder.h)
constexpr UINT_PTR ID_TOOLS_STORIES = 1140;          // Stories window (castlemist/ui/shell_stories.h)
constexpr UINT_PTR ID_TOOLS_ADDONS = 1180;  // Add-ons window (castlemist/ui/shell_addons.h)
constexpr UINT_PTR ID_TOOLS_FAVORITES = 1200;        // Favorites window (castlemist/ui/shell_favorites.h)
constexpr UINT_PTR ID_TOOLS_POSE = 1060;             // Pose maker: bend the model on show (castlemist/ui/shell_pose.h)
constexpr UINT_PTR ID_TOOLS_BOOKS = 1090;            // Books window (castlemist/ui/shell_books.h)
constexpr UINT_PTR ID_TOOLS_TALKS = 1150;            // Dialogs window (castlemist/ui/shell_talks.h)
constexpr UINT_PTR ID_TOOLS_SKILL_PREVIEW = 1050;    // Skill preview window (castlemist/ui/shell_skills.h)
constexpr UINT_PTR ID_TOOLS_RECIPES = 1100;          // Recipes window (castlemist/ui/shell_recipes.h)
constexpr UINT_PTR ID_TOOLS_CHAT_LINKS = 1030;       // All chat links window (castlemist/ui/shell_chat_links.h)
constexpr UINT_PTR ID_TOOLS_GUILD_EMBLEM = 1080;     // Guild emblem window (castlemist/ui/shell_emblem.h)
constexpr UINT_PTR ID_TOOLS_CHARACTER_EDITOR = 1025; // Character Creation: dress and pose a race on Game 1:1 (ui/char_editor.cpp)
constexpr UINT_PTR ID_VIEW_TEXTURE_GALLERY = 2240; // Texture Gallery: thumbnails of every image entry (ui/texture_gallery.cpp)
constexpr UINT_PTR ID_VIEW_PARTICLE_BROWSER = 2241; // Particle Browser: every effect model / object, run by fxsim (ui/particle_browser.cpp)
constexpr UINT_PTR ID_FILE_EXPORT_GLTF_MODEL = 1016; // Export glTF... (single model, plain decoded textures)
constexpr UINT_PTR ID_FILE_EXPORT_WORLD_MAP = 1017;  // Export World (Map)... (cell folder, manifest, per-cell glTF, FBX)
constexpr UINT_PTR ID_FILE_EXPORT_GLTF_MODEL_ATLAS = 1018; // Export glTF... (single model, baked to a fresh UV atlas)
constexpr UINT_PTR ID_FILE_EXPORT_VRCHAT_MODEL = 2185;     // Export for VRChat (Model)... (folder: glb, fbx, blend, Textures, materials.json)
constexpr UINT_PTR ID_FILE_EXPORT_SKYBOX_MAP = 2186;       // Export Skybox (Map)... (folder: sky.json, <mode>/baked, <mode>/skybox)
constexpr UINT_PTR ID_FILE_EXPORT_UNITY = 2187;            // Export to Unity project... (model or map, unity_export.h)
constexpr UINT_PTR ID_FILE_EXPORT_PRINT3D = 2193;          // Export for 3D Printing... (castlemist/ui/shell_print.h)
constexpr UINT_PTR ID_FILE_EXPORT_SIMPLE_OBJ = 2194;       // Export Simple OBJ (for RefOBJ)... (castlemist/ui/shell_simple_obj.h)
constexpr UINT_PTR ID_FILE_EXPORT_PNG = 2191;              // Export Picture as PNG... (image_export.cpp)
constexpr UINT_PTR ID_FILE_UNITY_PROJECT = 2188;           // Choose Unity project...
constexpr UINT_PTR ID_FILE_EXPORT_STARS_3D = 2192;         // checked item: map exports for Unity get live 3D stars
constexpr UINT_PTR ID_FILE_EXPORT_MAP_ALL = 2197;           // checked item: map exports hold every festival at once
constexpr UINT_PTR ID_FILE_EXPORT_FAR_COPIES = 2190;        // checked item: exports of one model keep its far copies
constexpr UINT_PTR ID_FILE_EXPORT_MAP_SOUNDS = 2189;       // checked item: map exports include prop and weather sounds
// Chat-link decoder popup controls.
constexpr int ID_CL_INPUT = 2070;
constexpr UINT_PTR ID_CL_DECODE = 2071;
constexpr int ID_CL_OUTPUT = 2072;
constexpr UINT_PTR ID_CL_SEARCH_BASE = 2073;
constexpr UINT_PTR ID_CL_SEARCH_FILE = 2074;
constexpr UINT_PTR ID_CL_CLOSE = 2075;
constexpr UINT_PTR ID_CL_RESOLVE = 2076;
constexpr UINT_PTR ID_CL_OPEN_ICON = 2077;
constexpr UINT_PTR ID_CL_OPEN_MODEL = 2078;
constexpr UINT_PTR ID_CL_REBUILD = 2080;
constexpr int ID_CL_LABEL = 2068;   // "Paste a chat link" caption
constexpr int ID_CL_STATUS = 2069;  // the status line under the readout

// Character Ripper dialog (character_dialog.cpp) and its key manager (character_keys_dialog.cpp).
constexpr UINT_PTR ID_CH_KEY_COMBO = 2150;
constexpr UINT_PTR ID_CH_MANAGE = 2151;
constexpr UINT_PTR ID_CH_FETCH = 2152;
constexpr UINT_PTR ID_CH_CHAR_LIST = 2153;
constexpr UINT_PTR ID_CH_TAB_COMBO = 2154;
constexpr UINT_PTR ID_CH_TABLE = 2155;
constexpr UINT_PTR ID_CH_OPEN_MODEL = 2156;
constexpr UINT_PTR ID_CH_SAVE = 2157;
constexpr UINT_PTR ID_CH_CLOSE = 2158;
constexpr UINT_PTR ID_CH_BUILD_MAP = 2159;
constexpr UINT_PTR ID_CK_LIST = 2160;
constexpr UINT_PTR ID_CK_NAME = 2161;
constexpr UINT_PTR ID_CK_KEY = 2162;
constexpr UINT_PTR ID_CK_SHOW = 2163;
constexpr UINT_PTR ID_CK_SAVE = 2164;
constexpr UINT_PTR ID_CK_RENAME = 2165;
constexpr UINT_PTR ID_CK_REMOVE = 2166;
constexpr UINT_PTR ID_CK_CLOSE = 2167;
constexpr UINT_PTR ID_CH_EXPORT = 2168;
constexpr UINT_PTR ID_CH_ASSEMBLE = 2169;
constexpr UINT_PTR ID_CH_COMBINE = 2170;  // "Combine into one file" checkbox
// The Look row: face / hair style combos, skin / hair / hair 2 colour swatches.
constexpr UINT_PTR ID_CH_FACE = 2171;
constexpr UINT_PTR ID_CH_HAIR = 2172;
constexpr UINT_PTR ID_CH_SKIN_COLOR = 2173;
constexpr UINT_PTR ID_CH_HAIR_COLOR = 2174;
constexpr UINT_PTR ID_CH_HAIR_COLOR2 = 2175;
constexpr UINT_PTR ID_CH_SAVE_LOOK = 2176;
constexpr UINT_PTR ID_CH_EDIT_LOOK = 2177;  // opens the Look dialog
constexpr UINT_PTR ID_CH_VRCHAT = 2178;     // Export for VRChat...
constexpr UINT_PTR ID_CH_UNITY = 2179;      // Export to Unity...
constexpr UINT_PTR ID_CH_HIDE_COVERED = 2198;  // "Hide body under armor" checkbox (one-file export)
constexpr int ID_LISTVIEW = 2001;
constexpr int ID_HEX_BEFORE = 2002;
constexpr int ID_HEX_AFTER = 2003;
constexpr int ID_STRUCT_TREE = 2110; // "Structure" tab: JSON-template-driven parsed field tree
constexpr int ID_STRUCT_CONTAINER_COMBO = 2130; // manual container/chunk-schema override for the tree above
constexpr int ID_INFO_PANEL = 2004;
constexpr int ID_TAB = 2005;
constexpr int ID_SPLIT_LIST_MIDDLE = 2010;
constexpr int ID_SPLIT_MIDDLE_INFO = 2011;
constexpr int ID_SPLIT_CONTENT = 2012;    // cntc: browser block | preview
constexpr int ID_SPLIT_CONTENT_H = 2013;  // cntc: top tables | assets table
constexpr int ID_SEARCH_EDIT = 2020;
constexpr int ID_SEARCH_FILEID_CHECK = 2021;
constexpr UINT_PTR ID_SEARCH_BUTTON = 2022;
constexpr UINT_PTR ID_CLEAR_BUTTON = 2023;
constexpr int ID_FILTER_TYPE = 2024;
constexpr int ID_FILTER_CONTAINER = 2025;
constexpr int ID_FILTER_CONTENT = 2026;
/// Release dating filters (asset_ages_ui.cpp): the estimated era, and "new in the
/// latest update" from this install's observation history.
constexpr int ID_FILTER_ERA = 2027;
constexpr int ID_FILTER_SEEN = 2028;

/// Separates a filter combo's raw db value (a bare `entries.type`/`entries.container`
/// value, e.g. "MODL") from the friendly name index_ui.cpp appends after it (e.g.
/// "MODL — Model"), so file_ops.cpp's combo_sel() can strip it back off before
/// the value goes into a SQL WHERE clause. Never appears in a raw type/container
/// value itself (those are plain ASCII fourccs/words with no dash).
inline constexpr const wchar_t* kFilterLabelSep = L" — ";

/// @brief One entry in the index-mode "Content" filter combo.
///
/// Maps a human label to a ::castlemist::db::ContentFilter. Kept here so the
/// combo that displays them and the query that applies them cannot drift: the
/// combo is populated by walking this table, and the selected index reads back
/// out of it.
struct ContentFilterChoice {
    const wchar_t* label;
    const char* magics;         ///< comma-separated entries.magic values, "" = any
    const char* require_chunk;  ///< chunk fourcc the entry must carry
    const char* exclude_chunk;  ///< chunk fourcc the entry must NOT carry
};

/// Index 0 must stay the no-op so "(any content)" is the default selection.
///
/// The MODL pair is the reason this exists: 198330 entries declare the MODL
/// container but only 183166 carry a GEOM chunk, so "container = MODL" alone
/// mixes 15164 animation-only files in with the actual meshes. Note "DDS "
/// carries a trailing pad byte in the index -- that is the stored magic, not a
/// typo.
/// The ArenaNet texture family. `gw2_atex.hpp` accepts ATEX/ATTX/ATEC/ATEP/ATEU/
/// ATET; the archive additionally carries CTEX, and the C-prefixed variants pair
/// with the A-prefixed ones. Listed in full rather than trimmed to what one
/// archive happens to hold, so the filter still works on a different .dat.
#define CM_TEXTURE_MAGICS "ATEX,ATTX,ATEC,ATEP,ATEU,ATET,CTEX,CTTX,CTEC,CTEP,CTEU,CTET"

inline constexpr ContentFilterChoice kContentFilters[] = {
    {L"(any content)",                  "",                  "",     ""},
    // Counts below are from the shipped archive, as a sanity check on the predicate.
    {L"3D models with a mesh",          "",                  "GEOM", ""},        // 183166
    // NOT just "no GEOM" -- that matches every texture and sound too (624989).
    // Anim-only models are the ones that carry ANIM but no mesh.
    {L"Animations without a mesh",      "",                  "ANIM", "GEOM"},    // 15164
    {L"With a skeleton",                "",                  "SKEL", ""},        // 183166
    {L"With collision",                 "",                  "COLL", ""},        // 111626
    {L"With properties (PRPS)",         "",                  "PRPS", ""},
    {L"Textures in the game's formats", CM_TEXTURE_MAGICS,   "",     ""},        // 425437
    {L"Textures: ATEX",                 "ATEX",              "",     ""},        // 334887
    {L"Textures: ATEU",                 "ATEU",              "",     ""},        // 46439
    {L"Textures: ATEP",                 "ATEP",              "",     ""},        // 44045
    {L"Textures: ATEC",                 "ATEC",              "",     ""},
    {L"Textures: ATTX",                 "ATTX",              "",     ""},
    {L"Textures: ATET",                 "ATET",              "",     ""},
    {L"Textures: CTEX",                 "CTEX",              "",     ""},        // 66
    {L"Textures: DDS",                  "DDS ",              "",     ""},        // 17727 (padded magic)
    {L"Cinematic scenes",               "",                  "CSCN", ""},        // 1446
    {L"Material shaders",               "",                  "BGFX", ""},        // 2817
    {L"Maps with props",                "",                  "prp2", ""},        // 284
    // The fourcc really is "trn." with a trailing dot, like "env." and "msn.".
    {L"Maps with terrain",              "",                  "trn.", ""},        // 284
};
constexpr UINT_PTR ID_ZOOM_IN = 2030;
constexpr UINT_PTR ID_ZOOM_OUT = 2031;
constexpr UINT_PTR ID_ROTATE = 2032;
constexpr UINT_PTR ID_FIT = 2033;
constexpr UINT_PTR ID_MODE_FULL = 2034;
constexpr UINT_PTR ID_MODE_PLAIN = 2035;
constexpr UINT_PTR ID_MODE_WIRE = 2036;
constexpr UINT_PTR ID_MODEL_RESET = 2037;
constexpr UINT_PTR ID_MODE_SKEL = 2038;
constexpr UINT_PTR ID_MODE_SHADER = 2039;
/// "Game 1:1" -- switches the model pane to the bgfx surface (a second,
/// independent view; the Direct3D 11 renderer keeps its own modes above).
constexpr UINT_PTR ID_MODE_GW2BGFX = 2131;
constexpr UINT_PTR ID_ANIM_COMBO = 2050;
constexpr UINT_PTR ID_ANIM_PLAY = 2051;
constexpr UINT_PTR ID_LAYER_PROP = 2052;
constexpr UINT_PTR ID_LAYER_ZONE = 2053;
constexpr UINT_PTR ID_LAYER_COLL = 2054;
/// Terrain had no toggle -- it was forced on -- so the ground plane could not be
/// hidden to look at what sits under it.
constexpr UINT_PTR ID_LAYER_TERRAIN = 2132;
/// "Map": with a map and a model both loaded, picks which owns the surface.
constexpr UINT_PTR ID_SHOW_MAP = 2134;
constexpr UINT_PTR ID_LAYER_WATER = 2135;
constexpr UINT_PTR ID_LAYER_NAVMESH = 2136;
constexpr UINT_PTR ID_UV_MAP_BTN = 2137;  // single-model: opens the UV map viewer popup
constexpr UINT_PTR ID_UV_CLOSE = 2138;    // UV map viewer popup's own "Close" button
constexpr UINT_PTR ID_BAKESEL_LIST = 2139;    // atlas-bake material selection popup: the checked list
constexpr UINT_PTR ID_BAKESEL_ALL = 2140;     // "Select All" button
constexpr UINT_PTR ID_BAKESEL_NONE = 2141;    // "Select None" button
constexpr UINT_PTR ID_BAKESEL_OK = 2142;      // "Bake Selected" button
constexpr UINT_PTR ID_BAKESEL_CANCEL = 2143;  // cancels the export entirely
constexpr UINT_PTR ID_BAKESEL_LIGHT_NONE = 2144;  // "None (for game engines)"
constexpr UINT_PTR ID_BAKESEL_LIGHT_GAME = 2145;  // "As in Game 1:1"
constexpr UINT_PTR ID_TEX_FULLRES = 2055;
constexpr UINT_PTR ID_ARMOR_DYES = 2195;    // "Dyes": the armor dye channels window
constexpr UINT_PTR ID_MATERIALS = 2196;     // "Materials": the game-shader material editor
constexpr UINT_PTR ID_AUDIO_PLAY = 2056;
constexpr UINT_PTR ID_AUDIO_STOP = 2057;
constexpr UINT_PTR ID_AUDIO_COMBO = 2058;
constexpr UINT_PTR ID_CONTENT_LIST = 2059;   // master: content types
constexpr UINT_PTR ID_CONTENT_CHILD = 2079;  // child: entries of the selected type
constexpr UINT_PTR ID_LIGHT_PREPASS = 2060;
constexpr UINT_PTR ID_ALPHA_TOGGLE = 2061;
// Texture channel view: RGB, R, G, B, A (consecutive; castlemist::gfx::set_channel order).
constexpr UINT_PTR ID_CHANNEL_RGB = 2180;
constexpr UINT_PTR ID_CHANNEL_A = ID_CHANNEL_RGB + 4;
constexpr UINT_PTR ID_SUBMESH_COMBO = 2062;
constexpr UINT_PTR ID_LOD_COMBO = 2063;
constexpr UINT_PTR ID_TEX_REDUCED = 2064;
constexpr UINT_PTR ID_LOD_SIDE_BY_SIDE = 2242;  // single model: every LOD level in a row
constexpr UINT_PTR ID_ANIM_SEEK = 2243;         // model view: animation scrub trackbar (permille of the clip)
constexpr UINT_PTR ID_COLOR_BY = 2245;          // model view: the "Colour by" debug view list
constexpr UINT_PTR ID_ALPHA_CUTOFF = 2246;      // model view: the Shader view's alpha cutoff trackbar
constexpr UINT_PTR ID_ALPHA_CUTOFF_RESET = 2247;   // model view: every material's own cutoff again
constexpr UINT_PTR ID_RIG_TURN = 2290;         // model view: the game light's turn trackbar, degrees + 180
constexpr UINT_PTR ID_RIG_HEIGHT = 2291;       // model view: its height trackbar, degrees + 90
constexpr UINT_PTR ID_RIG_RESET = 2292;        // model view: the game's own light again
constexpr UINT_PTR ID_PIMG_FULL_ATLAS = 2244;   // image view: "Full atlas" for a PIMG atlas preview
constexpr UINT_PTR ID_EFFECTS_TOGGLE = 2065;
constexpr UINT_PTR ID_LIGHT_SLIDER = 2081;   // model light intensity trackbar
constexpr UINT_PTR ID_LIGHT_ANGLE = 2090;    // model headlight angle trackbar
constexpr UINT_PTR ID_LIGHT_FOLLOW = 2091;   // "follow camera" (headlight) toggle
constexpr UINT_PTR ID_LIGHT_GW2RIG = 2092;   // "GW2 rig" -- the game's own preview light rig
constexpr UINT_PTR ID_CONTENT_ASSET_LIST = 2082; // cntc entry asset selector (sortable table)
// Blender-style transform gizmo controls (single-model surface).
constexpr UINT_PTR ID_GIZMO_MOVE = 2083;
constexpr UINT_PTR ID_GIZMO_ROTATE = 2084;
constexpr UINT_PTR ID_GIZMO_SCALE = 2085;
constexpr UINT_PTR ID_GIZMO_GRID = 2086;
constexpr UINT_PTR ID_GIZMO_RESET = 2087;
constexpr UINT_PTR ID_TEX_PANEL = 2103;     // single-model: "Textures" toggle for the panel below
constexpr int ID_TEX_INFO = 2104;           // the per-submesh texture panel itself (bottom right)
constexpr int ID_SPLIT_INFO_TEX = 2105;     // horizontal: info panel | texture panel
// Token / filename-bytes decoder popup controls.
constexpr int ID_TD_SHADER_IN = 2120;       // shader/material token32 (hex) input
constexpr UINT_PTR ID_TD_SHADER_DECODE = 2121;  // token32 -> name
constexpr UINT_PTR ID_TD_SHADER_ENCODE = 2122;  // name -> token32
constexpr int ID_TD_BONE_IN = 2123;         // bone name input
constexpr UINT_PTR ID_TD_BONE_ENCODE = 2124;    // name -> token64
constexpr int ID_TD_FID_IN = 2125;          // filename-record hex bytes input
constexpr UINT_PTR ID_TD_FID_DECODE = 2126;     // bytes -> fileId/subId
constexpr int ID_TD_OUTPUT = 2127;          // shared read-only log
constexpr UINT_PTR ID_TD_CLOSE = 2128;
constexpr UINT_PTR ID_MAP_PREVIEW = 2088;   // map: toggle the picked-prop inset preview
constexpr UINT_PTR ID_CLOTH_TOGGLE = 2089;  // single-model: live cloth simulation on/off
constexpr UINT_PTR ID_AUDIO_SEEK = 2092;    // audio playback position / seek trackbar
constexpr UINT_PTR ID_STRS_LIST = 2093;     // strs string-table report table
// Bink video player controls (Preview surface for KB2*/BIK* cinematics).
constexpr UINT_PTR ID_VIDEO_PLAY = 2094;    // Play / Pause toggle
constexpr UINT_PTR ID_VIDEO_STOP = 2095;    // stop + rewind to frame 1
constexpr UINT_PTR ID_VIDEO_LOOP = 2096;    // loop toggle
constexpr UINT_PTR ID_VIDEO_MUTE = 2097;    // mute toggle
constexpr UINT_PTR ID_VIDEO_SEEK = 2098;    // position / seek trackbar (permille)
constexpr UINT_PTR ID_VIDEO_VOLUME = 2099;  // volume trackbar (0..100)
constexpr UINT_PTR ID_VIDEO_TRACK = 2100;   // audio-track selector (multi-track Binks)
constexpr UINT_PTR ID_VIDEO_SUBS = 2101;    // subtitle toggle (searches the CINP scripts)
constexpr UINT_PTR ID_VIDEO_CLIP = 2102;    // which movie of a CINP cinematic to play
constexpr UINT_PTR TIMER_AUDIO = 2;         // ~10 Hz refresh of the audio seek bar / time
constexpr UINT_PTR TIMER_VIDEO = 3;         // video frame pump (see on_video_tick)
constexpr int kAnimSeekMax = 1000;          // animation scrub trackbar range (permille of the clip)
constexpr int kAudioSeekMax = 1000;         // seek trackbar range (permille of duration)
constexpr int kVideoSeekMax = 1000;         // video seek trackbar range (permille of frames)
// Data status window (data_status_ui.cpp) and the status-bar badge that opens it.
constexpr UINT_PTR ID_DATA_BADGE = 2200;
constexpr UINT_PTR ID_DS_LIST = 2201;
constexpr UINT_PTR ID_DS_FIX = 2202;
constexpr UINT_PTR ID_DS_KEYS = 2203;
constexpr UINT_PTR ID_DS_REFRESH = 2204;
constexpr UINT_PTR ID_DS_CLOSE = 2205;
constexpr UINT_PTR ID_DS_SETUP = 2206;  // "Set up castlemist..."
constexpr UINT_PTR ID_DS_INTRO = 2207;  // the line above the list
constexpr UINT_PTR ID_DS_NOTE = 2208;   // the summary under it
// The Set up castlemist window (setup_wizard.cpp): one run button per step, then the rest.
constexpr UINT_PTR ID_SW_RUN_FIRST = 2250;  // 2250..2253: step 1..4's run / cancel button
constexpr UINT_PTR ID_SW_BROWSE = 2254;     // step 1: pick the game folder
constexpr UINT_PTR ID_SW_LOAD_JSON = 2255;  // step 2: File > Load Struct JSON
constexpr UINT_PTR ID_SW_BINK = 2256;       // step 4: point videos at the game's Bink DLL
constexpr UINT_PTR ID_SW_ALL = 2257;        // Do everything / Stop
constexpr UINT_PTR ID_SW_NO_STARTUP = 2258; // "Don't open this at startup"
constexpr UINT_PTR ID_SW_STATUS = 2259;     // Data status...
constexpr UINT_PTR ID_SW_CLOSE = 2260;
constexpr UINT_PTR ID_SW_LOCATIONS = 2261;
// Its texts and progress bars. They take no clicks; the ids are how the browser shell's
// window finds each one (castlemist/ui/shell_dialogs.h).
constexpr UINT_PTR ID_SW_INTRO = 2262;
constexpr UINT_PTR ID_SW_NOTE = 2263;            // what the last action did
constexpr UINT_PTR ID_SW_BINK_NOTE = 2264;       // step 4: the Bink line
constexpr UINT_PTR ID_SW_TITLE_FIRST = 2266;     // 2266..2269: step 1..4's title
constexpr UINT_PTR ID_SW_STATE_FIRST = 2270;     // 2270..2273: its state (Done, Missing, ...)
constexpr UINT_PTR ID_SW_DETAIL_FIRST = 2274;    // 2274..2277: what it found
constexpr UINT_PTR ID_SW_PROGRESS_FIRST = 2278;  // 2279, 2280: step 2's and step 3's progress bar
constexpr UINT_PTR TIMER_SW_REFRESH = 8;    // on the setup window: re-reads every step's state
// Map window (map_window.cpp): its toolbar, surface, status line and warnings panel.
constexpr UINT_PTR ID_MW_WALK = 2210;
constexpr UINT_PTR ID_MW_FLY = 2211;
constexpr UINT_PTR ID_MW_TERRAIN = 2212;
constexpr UINT_PTR ID_MW_PROPS = 2213;
constexpr UINT_PTR ID_MW_COLLISION = 2214;
constexpr UINT_PTR ID_MW_WATER = 2215;
constexpr UINT_PTR ID_MW_RESET = 2216;
constexpr UINT_PTR ID_MW_WARNINGS = 2217;
constexpr int ID_MW_SURFACE = 2218;
constexpr int ID_MW_STATUS = 2219;
constexpr int ID_MW_WARN_EDIT = 2220;
constexpr UINT_PTR ID_MW_MATERIALS = 2221;
constexpr UINT_PTR ID_MW_MOTION = 2222;
constexpr UINT_PTR ID_MW_SHADER = 2223;
constexpr UINT_PTR ID_MW_SKY = 2224;
/// The Foliage toggle (a split button) and its menu's sub-modes (spec D6).
constexpr UINT_PTR ID_MW_FOLIAGE = 2225;
constexpr UINT_PTR ID_MW_FOLIAGE_COLLIDERS = 2226;
constexpr UINT_PTR ID_MW_FOLIAGE_ALL = 2227;
/// The Map window's approximate-sky toggle (on: the approximate sky; off: proven-only).
constexpr UINT_PTR ID_MW_SKY_APPROX = 2228;
/// The Map window's In-game shading toggle (docs/research/map-game-look-plan.md).
constexpr UINT_PTR ID_MW_INGAME = 2229;
/// The Map window's Fog toggle (WorldMaterialSettings::fog; kept in HKCU as MapWindowFog).
constexpr UINT_PTR ID_MW_FOG = 2230;
/// The Map window's Filter toggle (WorldMaterialSettings::colourFilter; kept in HKCU as MapWindowFilter).
constexpr UINT_PTR ID_MW_FILTER = 2296;
/// The Map window's Wind toggle (WorldView::set_wind; kept in HKCU as MapWindowWind).
constexpr UINT_PTR ID_MW_WIND = 2248;
/// The Map window's Picture button (WorldMaterialSettings::picture; kept in HKCU as MapWindowPicture).
constexpr UINT_PTR ID_MW_PICTURE = 2286;
/// The Map window's Event weather toggle (WorldView::set_event_weather; kept in HKCU as MapWindowEventWeather).
constexpr UINT_PTR ID_MW_EVENT = 2297;
/// The Map window's Sounds toggle (map_window_sounds.h; kept in HKCU as MapWindowSounds).
constexpr UINT_PTR ID_MW_SOUNDS = 2231;
/// The Map window's Echo toggle, beside Sounds (kept in HKCU as MapWindowEcho).
constexpr UINT_PTR ID_MW_ECHO = 2249;
/// The Map window's Walls toggle, beside Echo (kept in HKCU as MapWindowWalls).
constexpr UINT_PTR ID_MW_WALLS = 2285;
/// The Map window's Effects toggle (WorldView::set_effects; kept in HKCU as MapWindowEffects).
constexpr UINT_PTR ID_MW_EFFECTS = 2232;
/// The Map window's homestead layout (detail/homestead_open.h): its layer, and open, frame, take
/// away, and what was placed.
constexpr UINT_PTR ID_MW_HOMESTEAD = 2233;
constexpr UINT_PTR ID_MW_HOMESTEAD_OPEN = 2234;
constexpr UINT_PTR ID_MW_HOMESTEAD_FRAME = 2235;
constexpr UINT_PTR ID_MW_HOMESTEAD_OFF = 2236;
constexpr UINT_PTR ID_MW_HOMESTEAD_TEXT = 2237;
constexpr UINT_PTR ID_MW_MARKERS = 2238;
constexpr UINT_PTR ID_MW_MARKER_KINDS = 2239;
/// The Map window's Shadows toggle (map_window_shadows.h; kept in HKCU as MapWindowShadows).
constexpr UINT_PTR ID_MW_SHADOWS = 2293;
constexpr UINT_PTR ID_MW_FOLLOW = 2294;      // the running game's character (map_window_live.h)
constexpr UINT_PTR ID_MW_FOLLOW_HOW = 2295;
/// Walking with the game's field of view (kept in HKCU as MapWindowGameView).
constexpr UINT_PTR ID_MW_GAME_VIEW = 2298;
/// Walking: on foot or on a mount (map_window_travel.h).
constexpr UINT_PTR ID_MW_TRAVEL = 2299;
/// Walking: whose body is on show (map_window_body.h; kept in HKCU as MapWindowBody).
constexpr UINT_PTR ID_MW_WHO = 2283;
/// What is on the map: a normal day, a festival, a version of its keeps (world/map_states.h).
constexpr UINT_PTR ID_MW_STATES = 2284;
/// The map window's own timer: the ~4 Hz status line.
constexpr UINT_PTR TIMER_MW_STATUS = 7;
/// Re-checks the dat on disk now and then, so a patch applied while castlemist
/// is open shows up without a click.
constexpr UINT_PTR TIMER_DATA_STATUS = 5;
constexpr UINT kDataStatusPollMs = 2 * 60 * 1000;
/// Looks whether the views' graphics device is still there (check_lost_views).
constexpr UINT_PTR TIMER_LOST_VIEWS = 9;
constexpr UINT kLostViewsMs = 1000;
constexpr int ID_STATUS_LABEL = 2040;
constexpr int ID_PROGRESS = 2041;

constexpr UINT WM_APP_EXTRACT_DONE = WM_APP + 1;
constexpr UINT WM_APP_CMAP_DONE = WM_APP + 2;
/// Posted from the index-build worker; wparam = entries done, lparam = total.
/// Progress has to cross threads by message: the builder runs off the UI thread
/// and must never touch a window handle itself.
constexpr UINT WM_APP_INDEX_PROGRESS = WM_APP + 3;
/// Posted when the build (or its deferred publication) ends; wparam = castlemist::db::BuildOutcome.
constexpr UINT WM_APP_INDEX_DONE = WM_APP + 4;
/// Posted when a background glTF export finishes; lparam owns the result (wparam 1: GltfExportMsg, 0: a map's).
constexpr UINT WM_APP_GLTF_EXPORT_DONE = WM_APP + 5;
// Character Ripper workers -> dialog; lParam owns a heap result the dialog deletes.
constexpr UINT WM_APP_CHAR_NAMES_DONE = WM_APP + 6;
constexpr UINT WM_APP_CHAR_FETCH_DONE = WM_APP + 7;
constexpr UINT WM_APP_CHAR_EXPORT_DONE = WM_APP + 8;
constexpr UINT WM_APP_CHAR_ASSEMBLE_DONE = WM_APP + 9;
constexpr UINT WM_APP_CHAR_VRCHAT_DONE = WM_APP + 11;  // (+10, +12: look_dialog)
/// Posted to the main window when game names for content objects arrive.
constexpr UINT WM_APP_CONTENT_NAMES_DONE = WM_APP + 13;
/// Download all game names: wparam = done, lparam = total; then done (wparam = ok).
constexpr UINT WM_APP_NAMES_PROGRESS = WM_APP + 14;
constexpr UINT WM_APP_NAMES_BULK_DONE = WM_APP + 15;
/// "Export for VRChat (Model)" finished (lparam = heap VrchatModelReport*, owned by the handler).
constexpr UINT WM_APP_VRCHAT_MODEL_DONE = WM_APP + 16;
/// "Export Skybox (Map)" finished (lparam = heap SkyExportReport*, owned by the handler).
constexpr UINT WM_APP_SKYBOX_EXPORT_DONE = WM_APP + 17;
/// Run the data-status checks (wparam = 1: also check the API keys online).
/// Posted, never sent, so any thread may ask and a burst of asks runs once.
constexpr UINT WM_APP_DATA_STATUS_REFRESH = WM_APP + 18;
/// The checks finished; lparam = heap std::vector<DataRow>*, owned by the handler.
constexpr UINT WM_APP_DATA_STATUS_DONE = WM_APP + 19;
/// Map window worker results. lparam is a heap payload the map window takes
/// ownership of (map_window.cpp); each carries the window generation and is
/// dropped when it no longer matches.
constexpr UINT WM_APP_MAPWIN_WORLD = WM_APP + 20;
constexpr UINT WM_APP_MAPWIN_MODELS = WM_APP + 21;
constexpr UINT WM_APP_MAPWIN_COLLISION = WM_APP + 22;
constexpr UINT WM_APP_MAPWIN_TEXTURES = WM_APP + 23;
constexpr UINT WM_APP_MAPWIN_SKY = WM_APP + 24;
constexpr UINT WM_APP_MAPWIN_SHADER = WM_APP + 25;
// name_guesses.cpp -> main window: guessed names (models the API cannot name) are ready.
constexpr UINT WM_APP_NAME_GUESSES_DONE = WM_APP + 26;
// setup_wizard.cpp's workers -> the setup window. lparam owns a heap result the window
// deletes (drained on close, R10); progress carries wparam = permille and no payload.
constexpr UINT WM_APP_SETUP_DAT_LOADED = WM_APP + 27;
constexpr UINT WM_APP_SETUP_TPL_PROGRESS = WM_APP + 28;
constexpr UINT WM_APP_SETUP_TPL_DONE = WM_APP + 29;
// (+30, +31: npc_dialog)
/// asset_ages_ui.cpp's worker -> main window: release dating for the open index is built
/// (or failed). lparam = heap AssetAgesResult*, owned by the handler (drained on close).
constexpr UINT WM_APP_ASSET_AGES_DONE = WM_APP + 32;
/// The Structure tab's reader -> main window: an entry is read (or could not be).
/// lparam = heap StructRead*, owned by the handler (detail/struct_reader.h).
constexpr UINT WM_APP_STRUCT_READ = WM_APP + 33;
/// video_ui.cpp's worker -> main window: the search for a movie's subtitles ended.
/// lparam = heap VideoSubtitlesResult*, owned by the handler.
constexpr UINT WM_APP_VIDEO_SUBS_DONE = WM_APP + 34;
/// shell_map_names.cpp: the worker read the maps' names (on_map_names_done takes them).
constexpr UINT WM_APP_MAP_NAMES_DONE = WM_APP + 35;
/// shell_map_pictures.cpp: the worker read what the paged pictures are (on_map_pictures_done).
constexpr UINT WM_APP_MAP_PICTURES_DONE = WM_APP + 49;
/// Map window worker result, as WM_APP_MAPWIN_WORLD and the rest: the props' particles.
constexpr UINT WM_APP_MAPWIN_EFFECTS = WM_APP + 36;
/// Map window worker result: the ground alone, before WM_APP_MAPWIN_WORLD.
constexpr UINT WM_APP_MAPWIN_GROUND = WM_APP + 39;
/// preview.cpp's worker -> main window: the see-through surfaces of the model on show are ready.
/// wparam = the job's id (on_surfaces_done).
constexpr UINT WM_APP_SURFACES_DONE = WM_APP + 37;
/// background_open.cpp: a read ended (wparam: its number).
constexpr UINT WM_APP_BACKGROUND_READ = WM_APP + 38;
/// decoration_list.cpp: the game's lists of decorations are read (on_decorations_read).
constexpr UINT WM_APP_DECORATIONS_READ = WM_APP + 40;
/// file_ops.cpp's index worker: the new index is ready to take the open one's place
/// (on_index_release). wparam = the job's id.
constexpr UINT WM_APP_INDEX_RELEASE = WM_APP + 42;

enum class MiddleTab { Compressed = 0, Decompressed = 1, Structure = 2, Preview = 3 };

namespace guess {
struct GuessResult;  // detail/name_guess_worker.h
}

// Result of a background extract_entry() call, handed back to the UI thread
// via PostMessageW (WPARAM = generation, LPARAM = heap pointer to this,
// ownership transferred to whoever handles WM_APP_EXTRACT_DONE).
struct ExtractResult {
    uint64_t generation = 0;
    uint32_t mft_index = 0;
    bool success = false;
    std::string error_message;
    ExtractedEntry entry;
    /// A model's name guess (guess::guess_from_bytes on the bytes extracted), worked out
    /// on the worker with the struct template @p name_guess_tpl, so the UI thread does not
    /// parse the model a second time to show it (UI2 audit F4). Null when not worked out.
    std::shared_ptr<const guess::GuessResult> name_guess;
    std::shared_ptr<const nlohmann::json> name_guess_tpl;
};

inline HINSTANCE g_hinstance = nullptr;
inline HMENU g_file_menu = nullptr;
inline HMENU g_theme_menu = nullptr;  // View > Theme, for the radio mark

/// The preview extraction the list asked for last (on_entry_selected): its generation,
/// which a worker's result must match to be shown, its row, and whether its worker is still
/// running. That last is its own flag: it used to be read as "has_loaded_entry is false",
/// which a FAILED extraction leaves false too, so after a failure the row counted as in
/// flight for good and opening it again (a click, "Open model") did nothing.
struct PreviewRequest {
    uint64_t generation = 0;
    uint32_t mft_index = 0;
    bool in_flight = false;
    /// A request for @p mft_index: false, and nothing changes, when that row is in flight.
    bool start(uint32_t mft_index_) {
        if (in_flight && mft_index_ == mft_index) return false;
        ++generation;
        mft_index = mft_index_;
        in_flight = true;
        return true;
    }
    /// The worker for @p gen finished, whether or not it extracted the entry: true when that
    /// is the current request, which is then no longer in flight.
    bool finish(uint64_t gen) {
        if (gen != generation) return false;
        in_flight = false;
        return true;
    }
    /// Drops the request in flight (a newly opened archive): its result will be discarded.
    void invalidate() {
        ++generation;
        in_flight = false;
    }
};

/// What the main window does with a preview worker's result (WM_APP_EXTRACT_DONE).
enum class ExtractDone {
    Discard,   ///< superseded by a newer request (another row, or a newly opened archive)
    Requeue,   ///< the current request, but a PIMG atlas drawn at the other extent: extract again
    Show,      ///< the current request: show it, or its failure
};

/// Settles worker @p generation's result with @p request (PreviewRequest::finish), then says
/// what to do with it. "Full atlas" can be toggled while the worker runs: the worker reads
/// the setting once, and a toggle during the load starts no request of its own (there is no
/// loaded entry to re-composite, and PreviewRequest::start drops a repeat of the row in
/// flight). An atlas drawn at an extent the setting no longer asks for is therefore extracted
/// again rather than shown, or the checkbox would say one thing and the canvas and the info
/// note another. Each requeue reads the setting afresh, so it ends once the toggling stops.
inline ExtractDone settle_extract_result(PreviewRequest& request, uint64_t generation, bool success,
                                         const ExtractedEntry& entry, bool full_atlas_now) {
    if (!request.finish(generation)) return ExtractDone::Discard;
    if (success && entry.is_pimg_atlas && entry.pimg_full_extent != full_atlas_now) return ExtractDone::Requeue;
    return ExtractDone::Show;
}

struct AppState {
    Gw2Dat data_gw2;
    std::shared_ptr<ExtractedEntry> current_entry_owner = std::make_shared<ExtractedEntry>();
    std::optional<shell::WebDoc> current_web_kind;

    ExtractedEntry& current_entry() { return *current_entry_owner; }
    const ExtractedEntry& current_entry() const { return *current_entry_owner; }

    void set_current_entry(ExtractedEntry&& entry) {
        if (current_entry_owner.use_count() == 1) *current_entry_owner = std::move(entry);
        else current_entry_owner = std::make_shared<ExtractedEntry>(std::move(entry));
        current_web_kind.reset();
    }
    uint32_t current_mft_index = 0;
    /// Armor dye channels the viewer bakes into armor's rebuilt atlas. Kept
    /// across models, like a wardrobe's dye pick.
    std::array<castlemist::ripper::DyeChoice, 4> armor_dyes{};
    /// Dye channels of models dyed in the shader (mounts: ripper/shader_dye.h).
    /// Colour id 0 leaves a channel as authored, which is where every channel
    /// starts. Kept across models, apart from the armor picks.
    std::array<castlemist::ripper::DyeChoice, 4> shader_dyes = {{{0, 0}, {0, 0}, {0, 0}, {0, 0}}};
    /// What a channel without a pick wears on the current model: the dyes the game gives a homestead's door
    /// (worn_dyes). Colour id 0: as authored, as on every other model.
    std::array<castlemist::ripper::DyeChoice, 4> own_dyes = {{{0, 0}, {0, 0}, {0, 0}, {0, 0}}};
    /// The current model as extracted, before its atlas stand-in or shader dyes
    /// were applied (null when it has no dye channels): re-dyeing rebuilds from it.
    std::shared_ptr<ModelPreview> armor_pristine;
    std::array<bool, 4> armor_channels{};  // which channels the current piece has
    /// The current model dyes in the shader (shader_dyes), not in the armor atlas (armor_dyes).
    bool dye_in_shader = false;
    bool dat_loaded = false;

    // Index-DB navigation (Stage 2). When an index is loaded, the list gains
    // Type/Container columns + filters. index_meta maps base_id -> places in the two
    // name lists, so 800k rows cost ~3MB, not per-cell SQL (detail/index_columns.h).
    bool index_loaded = false;
    // N10: an index refused for the open archive (unverified, unfinished, or another
    // revision) is closed, so nothing mistakes "no answer" for "no entries"; its path
    // is kept so Data Status can still show it and offer the rebuild.
    std::wstring rejected_index_path;
    std::string rejected_index_reason;
    std::vector<std::string> idx_type_names, idx_cont_names;
    IndexMeta index_meta;
    // Real decompressed size per base_id, straight from the index. base_ids are
    // dense (1..N with density 1.000 on a retail dat), so a flat array indexed by
    // base_id is both the smallest and fastest choice (~6MB for 808k entries) --
    // the list asks for this on every visible-row repaint.
    std::vector<uint64_t> index_usize;
    std::unordered_map<uint32_t, std::wstring> index_asset_paths;  // model baseId -> developer path
    bool has_loaded_entry = false; // current_entry reflects a *completed* extraction, safe to export
    std::wstring loose_path;       // the file current_entry came from, when it is not an archive entry
    uint64_t loose_bytes = 0;      // that file's size on disk, for the inspector
    /// A preview a tool made (an NPC's dressed body): its name and what it is. It is no
    /// archive entry and no file, so the header and the inspector say these instead.
    std::string made_title, made_note;
    /// The loose file's identity: path and size go and come back together.
    struct LooseFile {
        std::wstring path;
        uint64_t bytes = 0;
    };
    void set_loose(LooseFile f) {
        loose_path = std::move(f.path);
        loose_bytes = loose_path.empty() ? 0 : f.bytes;
        made_title.clear();
        made_note.clear();
    }
    void clear_loose() { set_loose({}); }
    /// Runs @p apply (which re-applies the entry and so forgets a loose file) and gives
    /// the loose file its identity back after it. True when there was one to restore.
    template <class Apply> bool keep_loose_across(Apply&& apply) {
        LooseFile kept{std::move(loose_path), loose_bytes};
        clear_loose();
        apply();
        if (kept.path.empty()) return false;
        set_loose(std::move(kept));
        return true;
    }
    /// The shown entry goes with its archive: nothing loaded, no loose file named.
    void drop_entry() {
        set_current_entry({});
        has_loaded_entry = false;
        clear_loose();
    }

    // Its generation is bumped on every new selection (and on opening a new archive);
    // a background result is only applied if its snapshot still matches it when it
    // comes back -- anything older is silently discarded, which is what makes
    // "select something else before the old one finishes" work.
    PreviewRequest preview_request;

    HWND hwnd_main = nullptr;
    HWND hwnd_status_label = nullptr;
    HWND hwnd_progress = nullptr;
    HWND hwnd_data_badge = nullptr;  // "Data: up to date" / "Data: 2 stale"; click for the Data status window
    bool data_badge_alert = false;   // something is stale or missing: draw the badge in the warning colour
    HWND hwnd_search_edit = nullptr;
    HWND hwnd_filter_type = nullptr;       // index-mode type filter combo
    HWND hwnd_filter_container = nullptr;  // index-mode container filter combo
    HWND hwnd_filter_content = nullptr;    // index-mode "what does it contain" filter combo
    HWND hwnd_filter_era = nullptr;        // index-mode release era filter (asset_ages_ui.cpp)
    HWND hwnd_filter_seen = nullptr;       // index-mode "new in latest update" filter
    HWND hwnd_search_fileid_check = nullptr;
    HWND hwnd_search_button = nullptr;
    HWND hwnd_clear_button = nullptr;
    HWND hwnd_list = nullptr;
    HWND hwnd_tab = nullptr;
    HWND hwnd_preview = nullptr;      // image D3D surface (gw2gfx)
    HWND hwnd_model = nullptr;        // model D3D surface (gw2m3d)
    HWND hwnd_text_preview = nullptr; // text read-only edit
    HWND hwnd_strs_list = nullptr;    // strs string table as a sortable report table
    HWND hwnd_star_view = nullptr;    // STAR star field: dome / panorama map with its own toolbar (star_view.cpp)
    HWND hwnd_content_list = nullptr;  // master: cntc content TYPES (kind == Content)
    HWND hwnd_content_child = nullptr; // child: the entries (objects) of the selected type
    int content_type_sel = -1;         // selected master type row (into content_types)
    int content_obj_sel = -1;          // selected entry -> index into content_objects
    // Distinct content types present in current_entry.content_objects, each with
    // its object count. Master list row i <-> content_types[i]. Rebuilt per entry.
    std::vector<std::pair<uint32_t, uint32_t>> content_types;
    // Child list row -> index into content_objects (the entries of the selected type).
    std::vector<int> content_child_objidx;
    HWND hwnd_content_asset_list = nullptr; // asset selector table for the selected entry
    // Per-table sort state (0 = types, 1 = entries, 2 = assets); col < 0 = unsorted.
    int content_sort_col[3] = {-1, -1, -1};
    bool content_sort_asc[3] = {true, true, true};
    ExtractedEntry content_sub;       // the asset currently selected in the content list
    bool content_sub_loaded = false;  // content_sub holds a valid loaded asset
    uint32_t content_sub_fid = 0;     // the fileId content_sub was loaded from (to reload it)
    HWND hwnd_info = nullptr;
    // Bottom of the right-hand column: the per-submesh texture panel, with its own
    // horizontal splitter against the info panel above it. Only claims space while
    // a model preview is up and the "Textures" toggle is on.
    HWND hwnd_tex_info = nullptr;
    HWND hwnd_split_info_tex = nullptr;
    double tex_panel_ratio = 0.42;   // fraction of the right column the panel gets
    HWND hwnd_hex_before = nullptr;
    HWND hwnd_hex_after = nullptr;
    // "Structure" tab: the current entry's decompressed bytes walked against
    // the loaded JSON struct template and shown as a category tree (chunk ->
    // fields), immediately after the two hex panels in tab order.
    HWND hwnd_struct_tree = nullptr;
    // "Container:" combo above the Structure tree is a navigator, not a type
    // filter: it lists every top-level entry actually present in the CURRENT
    // entry's own parsed packfile (the PF header row, plus one row per real
    // chunk -- fourcc, version, and its resolved schema name -- see
    // populate_struct_container_combo()), sourced straight from the last
    // ParsedNode tree BinaryParser produced for these bytes. Picking one jumps
    // the tree view to that node (struct_tree::select_chunk_by_offset) instead
    // of reparsing anything, since the tree already holds every chunk this
    // file actually has. Item 0 is always "(select a chunk)".
    // struct_root keeps that last-parsed tree alive so the combo can be
    // rebuilt (e.g. after switching entries) without re-running BinaryParser;
    // it mirrors what struct_tree.cpp itself is already holding onto for the
    // visible tree, just reachable from app state too.
    ParsedNodePtr struct_root;
    HWND hwnd_struct_container_label = nullptr;
    HWND hwnd_struct_container_combo = nullptr;
    // True when the struct tree is stale for the currently selected entry --
    // set whenever a new entry is selected, cleared once populate_struct_tree()
    // actually runs. Keeps the Structure tab lazy: the struct-template JSON and
    // the per-entry binary walk only happen the first time the tab is actually
    // shown for a given entry, not on every entry click regardless of which
    // tab the user is looking at.
    bool struct_tree_dirty = false;
    HWND hwnd_split_list_middle = nullptr;
    HWND hwnd_split_middle_info = nullptr;
    HWND hwnd_zoom_in = nullptr;
    HWND hwnd_zoom_out = nullptr;
    HWND hwnd_rotate = nullptr;
    HWND hwnd_fit = nullptr;
    HWND hwnd_alpha = nullptr;
    HWND hwnd_channel[5] = {};  // RGB, R, G, B, A
    ULONGLONG last_device_loss = 0;   // GetTickCount64; 0: none yet (device_lost.cpp)
    ULONGLONG said_view_gone = 0;     // when say_view_gone() last said so
    bool views_down = false;          // no graphics device: tried again when the next entry opens
    HWND hwnd_pimg_full = nullptr;  // "Full atlas": shown for a PIMG atlas preview only
    /// The "Game 1:1" bgfx surface and its toolbar toggle. Both stay null when
    /// the build has no bgfx (castlemist::gw2bgfxview::available() == false).
    HWND hwnd_model_bgfx = nullptr;
    HWND hwnd_mode_gw2bgfx = nullptr;
    HWND hwnd_mode_full = nullptr;
    HWND hwnd_mode_plain = nullptr;
    HWND hwnd_mode_wire = nullptr;
    HWND hwnd_mode_shader = nullptr;
    HWND hwnd_model_reset = nullptr;
    HWND hwnd_skel_toggle = nullptr;
    HWND hwnd_anim_combo = nullptr;
    HWND hwnd_anim_play = nullptr;
    HWND hwnd_anim_seek = nullptr;   // the selected clip's playhead: trackbar over [0, duration] (permille)
    HWND hwnd_anim_time = nullptr;   // "t / duration s" readout beside it
    bool anim_seek_dragging = false; // the user holds the thumb: playback paused, the timer leaves it alone
    HWND hwnd_tex_fullres = nullptr;
    HWND hwnd_armor_dyes = nullptr;   // "Dyes" button, shown for armor with a rebuilt atlas
    HWND hwnd_dye_wnd = nullptr;      // the Dyes window, while open
    HWND hwnd_materials = nullptr;    // "Materials" button (model view)
    HWND hwnd_light_toggle = nullptr;
    HWND hwnd_effects_toggle = nullptr;
    HWND hwnd_cloth_toggle = nullptr;
    HWND hwnd_light_label = nullptr;   // "Light" caption for the intensity slider
    HWND hwnd_light_slider = nullptr;  // model light-intensity trackbar (Full/Plain)
    HWND hwnd_light_angle = nullptr;   // headlight angle trackbar (behind-cam .. grazing)
    HWND hwnd_light_follow = nullptr;  // "Follow cam" headlight toggle
    HWND hwnd_light_gw2rig = nullptr;  // "GW2 rig" -- game's own preview lighting
    HWND hwnd_rig_turn = nullptr;      // Game 1:1 and Shader: the game light's turn, 0..360 for -180..180
    HWND hwnd_rig_height = nullptr;    // and its height, 0..180 for -90..90
    HWND hwnd_rig_reset = nullptr;     // the game's own light again
    HWND hwnd_submesh_combo = nullptr; // LOD/texture target: "All submeshes" + each submesh
    HWND hwnd_lod_combo = nullptr;     // LOD level selector
    HWND hwnd_tex_reduced = nullptr;   // reduced (half-res) texture toggle
    HWND hwnd_lod_side = nullptr;      // "Side by side": every LOD level in a row
    HWND hwnd_color_by = nullptr;      // "Colour by" debug view (render::ColorBy, in its order)
    HWND hwnd_alpha_cutoff = nullptr;        // Shader view: alpha cutoff trackbar, 0..100 for 0..1
    HWND hwnd_alpha_cutoff_reset = nullptr;  // each material's own cutoff again
    HWND hwnd_tooltip = nullptr;       // hover help for the main window's buttons (add_tooltip)
    HWND hwnd_uv_map_btn = nullptr;    // opens the UV map viewer popup
    HWND hwnd_audio_play = nullptr;
    HWND hwnd_audio_stop = nullptr;
    HWND hwnd_audio_combo = nullptr; // sound selector for multi-sound banks
    HWND hwnd_audio_seek = nullptr;  // playback position / seek trackbar (0..1000 permille)
    HWND hwnd_audio_time = nullptr;  // "m:ss / m:ss" position/duration label
    bool audio_seek_dragging = false; // user is scrubbing the seek bar (pause auto-updates)
    // Format/duration of the clip currently SELECTED (probed on every selection
    // change, before any playback). The seek bar's total time comes from here, so
    // switching sounds in a bank immediately shows that sound's real duration
    // instead of whatever was last played. Cached because probe() fully decodes.
    castlemist::snd::ClipInfo audio_sel_info;
    // --- Bink video player (Preview surface) ---
    HWND hwnd_video_play = nullptr;   // Play / Pause
    HWND hwnd_video_stop = nullptr;
    HWND hwnd_video_loop = nullptr;
    HWND hwnd_video_mute = nullptr;
    HWND hwnd_video_seek = nullptr;   // position trackbar (0..1000 permille of frames)
    HWND hwnd_video_volume = nullptr; // volume trackbar (0..100)
    HWND hwnd_video_time = nullptr;   // "m:ss / m:ss  (frame N/M)" readout
    HWND hwnd_video_track = nullptr;  // audio-track combo (only for multi-track Binks)
    HWND hwnd_video_subs = nullptr;   // "Subs" toggle
    HWND hwnd_video_subtitle = nullptr; // overlay label across the bottom of the video
    VideoSubtitles video_subs;          // the movie's lines, the switch and the search behind them
    std::wstring video_sub_shown;       // the line on screen now
    HWND     hwnd_video_clip = nullptr;   // CINP: which referenced movie is playing
    // A CINP entry's own bytes are the script; the movie it plays is a separate
    // dat entry, loaded here and kept alive for as long as gw2vid reads it.
    std::vector<uint8_t> cinp_video_bytes;
    int      cinp_video_sel = -1;
    bool video_seek_dragging = false; // scrubbing: suspend automatic seek-bar updates
    HWND hwnd_layer_prop = nullptr;
    HWND hwnd_layer_zone = nullptr;
    HWND hwnd_layer_coll = nullptr;
    HWND hwnd_layer_terrain = nullptr;
    HWND hwnd_layer_water = nullptr;
    HWND hwnd_layer_navmesh = nullptr;
    HWND hwnd_map_preview = nullptr; // map: toggle the picked-prop inset preview
    HWND hwnd_show_map = nullptr;    // "Map": surface shows the map, not the model

    // Blender-style gizmo controls + transform readout (single-model surface).
    HWND hwnd_gizmo_move = nullptr;
    HWND hwnd_gizmo_rotate = nullptr;
    HWND hwnd_gizmo_scale = nullptr;
    HWND hwnd_gizmo_grid = nullptr;
    HWND hwnd_gizmo_reset = nullptr;
    HWND hwnd_tex_panel = nullptr;     // "Textures" toggle for the bottom-right texture panel
    HWND hwnd_gizmo_readout = nullptr; // overlay label: Loc/Rot/Scale values
    bool gizmo_dragging = false;       // a gizmo handle is being dragged
    int  gizmo_hover_axis = -1;        // last hovered handle (for highlight)

    // Layout ratios (0..1) of available space; scale sanely on window resize.
    /// The window is the browser shell's embedded preview pane (shell_bridge.h): a child
    /// of the shell's window, laid out without its list column and status strip.
    bool embedded = false;
    /// Embedded and bare (shell_controls.h, set_bare): no viewer toolbars and no info
    /// column either; the viewer surface fills the window. The shell draws the controls.
    bool bare = false;
    double list_width_ratio = 0.22;
    double info_width_ratio = 0.18;
    // cntc content-browser sizing (resizable via its own splitters): total width of
    // the Types|Entries|Assets block, and the fraction of that block's height the
    // Assets table gets (Types/Entries share the rest).
    int content_browser_w = 416;
    double content_assets_ratio = 0.35;
    HWND hwnd_split_content = nullptr;   // vertical: browser block | preview surface
    HWND hwnd_split_content_h = nullptr; // horizontal: Types/Entries | Assets

    // Preview zoom/pan/rotation (mirrors gw2gfx's internal state so drag math
    // has something to read back without adding renderer getters).
    bool preview_dragging = false;
    POINT preview_drag_last{};
    float preview_zoom = 1.0f;
    float preview_pan_x = 0.0f;
    float preview_pan_y = 0.0f;
    int preview_rotation_quarters = 0;

    /// "Game 1:1" view: on = the bgfx surface is shown in place of the D3D11
    /// one. Its own orbit-drag state, since the two surfaces are separate
    /// windows with separate cameras.
    bool bgfx_view_active = false;
    bool bgfx_dragging = false;
    POINT bgfx_drag_last{};
    /// Set when the current entry has been handed to the bgfx view, so the
    /// surface is not reloaded on every repaint.
    bool bgfx_model_loaded = false;
    /// The named set of materials the model on show wears (castlemist/ui/shell_variants.h); 0: its first.
    uint64_t material_set = 0;
    /// The turn and zoom Game 1:1 had before its device was taken away, for the same model's
    /// next load (sync_bgfx_view). Gone with the next entry.
    std::optional<castlemist::gw2bgfxview::ViewTurn> bgfx_turn_kept;
    /// Tool windows with a Game 1:1 view of their own, by owner: what that view held is gone.
    std::map<const void*, std::function<void()>> on_game_views_emptied;
    /// A device was taken away and the graphics card may have been busy: while the views are
    /// drawn in software, the next file asks for the card again.
    bool ask_card_again = false;
    /// The baseId of the model an animation file or graph plays on, while the entry on show is
    /// one: what "Game 1:1" loads then, with the clips on show. 0: the entry itself.
    uint32_t anim_host_base = 0;
    /// Why "Game 1:1" could not load the model on show (set_model's error); empty: it did, or
    /// has not tried.
    std::string game_view_error;
    std::wstring game_view_note;   ///< what the greyed-out button says (game_view_reason)

    // Model orbit-drag state (mirrors the image drag state above).
    bool model_dragging = false;
    POINT model_drag_last{};
    POINT model_down{};        // where the left button went down (click-vs-drag test)
    bool map_pick_enabled = true; // map: a click (no drag) picks a prop into the inset preview
    castlemist::render::RenderMode model_mode = castlemist::render::RenderMode::Full;
    bool show_skeleton = false; // bind-pose skeleton overlay toggle (persists across models)
    bool show_tex_panel = false; // per-submesh texture strip toggle (persists across models)
};

inline AppState* g_app = nullptr;
/// Sets g_app as the ui layer sees it. With the layers built as DLLs each module has
/// its own copy of an inline variable: a test points the layer's at its own state here.
void bind_app_state(AppState* app);
/// Set by shell::start_core around the classic window's creation: WM_CREATE copies it
/// into AppState::embedded.
inline bool g_start_embedded = false;

inline HFONT g_ui_font = nullptr;   // Segoe UI, applied to every control
inline HFONT g_ui_font_bold = nullptr;

// ---------------------------------------------------------------------------
// Cross-file entry points, grouped by the file that defines them.
// ---------------------------------------------------------------------------

// ---- window_proc.cpp
/// @brief Put the radio mark on the entry matching g_theme_mode.
void sync_theme_menu();
void ensure_ui_fonts();
BOOL CALLBACK apply_font_cb(HWND child, LPARAM font);

// ---- listview_util.cpp -- report-view ListView helpers
void lv_add_col(HWND lv, int i, const wchar_t* text, int width);
int lv_add_row(HWND lv, LPARAM param, const wchar_t* col0,
               const wchar_t* col1 = nullptr, const wchar_t* col2 = nullptr,
               const wchar_t* col3 = nullptr, const wchar_t* col4 = nullptr);
LPARAM lv_selected_param(HWND lv);

// ---- layout.cpp -- where every child window goes
void layout_children(int client_w, int client_h);
void relayout();
/// relayout() once the input queue is empty (a splitter drag's mouse moves): every
/// move already queued adds to the drag, then one relayout runs.
void request_relayout();
/// MoveWindow, skipped when @p h is already at that place and size (a combo box's
/// height is its open list's, so only its position and width count). True when it
/// moved. layout_children places every child through this, so a relayout repaints
/// only what changed.
bool move_child_if_changed(HWND h, int x, int y, int w, int height, BOOL repaint = TRUE);

// ---- view_controls.cpp -- toolbar commands and the model-view controls
void set_export_enabled(bool enabled);
/// Which model LOD controls do anything right now. Neither does on the "Game 1:1"
/// surface: they drive the Direct3D 11 view hidden behind it. While "Side by side" draws
/// every level, the LOD combo's pick (a level, or one submesh's index set) is not what
/// the row shows, so it is off until the row is. "Side by side" itself is off for a model
/// whose row would show nothing new (@p rowUseful false: one level, or levels that all
/// draw the same triangles), unless it is on, so it can still be switched off.
struct LodControlState {
    bool combo = true;
    bool sideBySide = true;
};
/// What the cutoff slider says beside it: its value, or why it is greyed out. @p shader_view:
/// the Shader mode is on screen; @p value: the cutoff shown; @p own: it is the material's.
inline std::wstring cutoff_note(bool shader_view, castlemist::render::CutoffState state, float value, bool own) {
    using S = castlemist::render::CutoffState;
    if (!shader_view) return L"Shader view only";
    if (state == S::NoShaders) return L"No game shader to change";
    if (state == S::NoCutout) return L"Nothing here uses cutout";
    if (state == S::Fixed) return L"This cutout can't be moved";
    wchar_t b[32];
    swprintf(b, 32, own ? L"%.2f (own)" : L"%.2f", value);
    return b;
}

/// Why "Game 1:1" cannot show the model on show, in plain words; empty when it can.
/// @p has_mesh the model draws something, @p in_archive it is one file of the open archive
/// (that view reads the game's own bytes), @p load_error set_model's error once it tried.
inline std::wstring game_view_reason(bool has_mesh, bool in_archive, const std::string& load_error) {
    const auto has = [&](const char* s) { return load_error.find(s) != std::string::npos; };
    if (!has_mesh || has("no geosets")) return L"No Game 1:1: this file has no mesh to draw.";
    if (!in_archive) return L"No Game 1:1: this model is not one file of the open archive.";
    if (load_error.empty()) return {};
    if (has("no drawable geosets")) return L"No Game 1:1: none of this model's game shaders could be used.";
    if (has("uniform")) return L"No Game 1:1: this model is too big for this view.";
    if (has("bgfx")) return L"No Game 1:1: this view could not start on this PC.";
    return L"No Game 1:1: this model did not load there.";
}

inline LodControlState lod_control_state(bool gameView, bool sideBySide, bool rowUseful = true) {
    LodControlState st;
    st.sideBySide = !gameView && (rowUseful || sideBySide);
    st.combo = !gameView && !sideBySide;
    return st;
}
/// Where the audio row's controls go in a pane @p paneW wide (review R46b L3). Each x is
/// from the pane's left edge; a width of 0 hides the control. The full row is Play, Stop,
/// the sound selector (@p multi: more than one sound), the seek bar and the time readout.
/// When it does not fit, the time readout goes first, then the seek bar; then the selector
/// shrinks from 100 px to 60 px, then Stop goes, then the selector. Play always shows.
/// Nothing shown ends past paneW - 6 unless the pane is too narrow for Play alone.
struct AudioRowSlot {
    int x = 0;
    int w = 0;
    bool shown() const { return w > 0; }
};
struct AudioRowLayout {
    AudioRowSlot play, stop, combo, seek, time;
};
inline AudioRowLayout audio_row_layout(int paneW, bool multi, bool voices) {
    constexpr int kGap = 6, kButtonW = 70, kSeekMin = 80, kTimeW = 96, kComboMin = 100, kComboFloor = 60;
    const int want = voices ? 250 : 160;   // a voice row ("10 / 10  voice 281329 ...") is long
    const int right = paneW - kGap;        // where the last control must end
    const int after_play = kGap + kButtonW + kGap;
    bool stop = true, seek = true, time = true, combo = multi;
    int combo_min = kComboMin;
    // The right edge of the row with what is still kept, the selector at combo_min.
    auto end = [&]() {
        int e = after_play;
        if (stop) e += kButtonW + kGap;
        if (combo) e += combo_min + kGap;
        if (seek) e += kSeekMin + kGap;
        if (time) e += kTimeW + kGap;
        return e - kGap;
    };
    if (end() > right) time = false;
    if (end() > right) seek = false;
    if (combo && end() > right) combo_min = std::max(kComboFloor, right - (end() - combo_min));
    if (end() > right) stop = false;
    if (end() > right) combo = false;

    AudioRowLayout r;
    r.play = {kGap, kButtonW};
    int x = after_play;
    if (stop) {
        r.stop = {x, kButtonW};
        x += kButtonW + kGap;
    }
    if (combo) {
        const int room = right - x - (seek ? kGap + kSeekMin : 0) - (time ? kGap + kTimeW : 0);
        r.combo = {x, std::clamp(room, combo_min, std::max(combo_min, want))};
        x += r.combo.w + kGap;
    }
    if (seek) {
        r.seek = {x, std::max(kSeekMin, right - x - (time ? kGap + kTimeW : 0))};
        x += r.seek.w + kGap;
    }
    if (time) r.time = {x, kTimeW};
    return r;
}

/// One level of the side-by-side row, for lod_row_status.
struct LodRowLevel {
    std::wstring label;            ///< "LOD 0", "Far stand-in", ...
    int triangles = 0;             ///< Triangles it draws.
    bool sameAsPrevious = false;   ///< It draws exactly what the level before it does.
};

/// The status-bar line that names the side-by-side copies, left to right, with each
/// one's triangle count (the view itself has no text overlay). A level that draws what
/// the one before does says so. Fewer than two levels, or all the same: why the row
/// shows nothing new.
inline constexpr wchar_t kLodRowStatusPrefix[] = L"Side by side, left to right: ";

inline std::wstring lod_row_status(const std::vector<LodRowLevel>& levels) {
    if (levels.size() < 2) return L"Side by side needs a model with two LOD levels or more; this one has one.";
    bool allSame = true;
    for (size_t i = 1; i < levels.size(); ++i) allSame = allSame && levels[i].sameAsPrevious;
    if (allSame)
        return L"All " + std::to_wstring(levels.size()) +
               L" LOD levels of this model draw the same triangles: side by side would show identical copies.";
    std::wstring s = kLodRowStatusPrefix;
    for (size_t i = 0; i < levels.size(); ++i) {
        if (i) s += L"  |  ";
        s += levels[i].label;
        if (levels[i].sameAsPrevious)
            s += L" (same as " + levels[i - 1].label + L")";
        else
            s += L" (" + std::to_wstring(levels[i].triangles) + L" tris)";
    }
    return s;
}

/// The status-bar text after "Side by side" is switched @p on (or off) with @p current
/// showing: on, the row's summary (lod_row_status of @p levels); off, nothing in place of
/// that summary -- the copies it names are gone -- and any other text left as it is.
inline std::wstring lod_side_by_side_status(bool on, const std::wstring& current,
                                            const std::vector<LodRowLevel>& levels) {
    if (on) return lod_row_status(levels);
    return current.rfind(kLodRowStatusPrefix, 0) == 0 ? std::wstring() : current;
}

void show_loading(bool loading, uint32_t mft_index);
void zoom_by(float factor);
void rotate_90();
void fit_view();
void set_model_mode(castlemist::render::RenderMode mode);
void reset_model_view();
/// The main model view's home view (render::home_view) at its window's shape: after each model it loads.
void home_main_view();
/// Runs the model pane's ~60 fps repaint timer exactly while something on it moves:
/// playback, cloth, enabled effects, or a Shader-mode material scrolling its UVs.
/// Call after any of those changes (model load, mode switch, the toggles).
bool view_moves_by_itself();
/// @name The sounds of the clip on show (src/ui/model_sounds.cpp)
/// @{
void follow_model_sounds();           ///< plays what the playhead passed; does nothing while off
bool model_sounds_need_the_clock();   ///< a clip that only makes sounds: it must keep running
void stop_model_sounds();
/// @}
/// Starts or stops the repaints, one per screen refresh (frame_pacer.h), as view_moves_by_itself() says. Every paint of a 3D
/// surface asks again, so whatever changes the picture only has to repaint it once.
void sync_anim_timer();
void stop_anim_timer();
bool anim_timer_on();
/// Puts the animation scrub bar and its readout on the visible surface's playhead (at 0 when
/// @p reset), enabled only while a clip is selected. Leaves the thumb alone while it is dragged.
void update_anim_seek_ui(bool reset);
/// "Game 1:1" has just (re)loaded the current entry, which clears its clip: give it the
/// Direct3D 11 renderer's clip, then its playhead, then its playing state, in that order
/// (set_animation zeroes the time). Called by sync_bgfx_view after a successful load.
void carry_anim_to_bgfx();
/// Leaving "Game 1:1": the Direct3D 11 renderer takes its playhead (same clip) and playing
/// state, its clock re-anchored so the time it sat hidden does not jump the pose.
void carry_anim_from_bgfx();
void update_gizmo_readout();
void set_gizmo_mode_ui(castlemist::render::GizmoMode m);
int lod_target_submesh();
void refresh_lod_controls();
/// Enables the LOD combo and "Side by side" per lod_control_state for the surface and
/// toggle as they are now (layout_children, the toggle, refresh_lod_controls).
void update_lod_control_state();
/// Greys out "Game 1:1" with its reason (game_view_reason) for a model it cannot show, and goes
/// back to the display mode under it when that view is up. Run for each entry put on show.
void update_game_view_state();
/// Sets the cutoff slider to the value in use and greys it out where it does nothing.
void update_cutoff_state();
/// The light controls: each is on only in a view where it does something.
void update_light_state();
/// Gives both model views the light turn and height of their trackbars.
void apply_rig_turn();
/// Fills the Submesh combo for a freshly loaded model: each submesh by its label
/// (detail/submesh_names.h, decoded here once per load) and the renderer's label.
void populate_lod_controls();
/// Points the Submesh combo's tooltip at the selected item (CBN_SELCHANGE, populate).
void update_submesh_tooltip();
/// The loaded model's levels for lod_row_status.
std::vector<LodRowLevel> lod_row_levels();
/// Hover help for @p control (a child of the main window), from g_app->hwnd_tooltip.
void add_tooltip(HWND control, const wchar_t* text);
/// Replaces the hover help add_tooltip gave @p control (the tooltip copies @p text).
void set_tooltip_text(HWND control, const wchar_t* text);

// ---- audio_ui.cpp -- the audio transport and the strs table
ExtractedEntry& active_audio_entry();
int audio_selected_index();
size_t populate_strs_table(const std::vector<uint8_t>& bytes, long long base);
void update_audio_info(int sel);
/// Fill the sound selector for @p clips (empty when there is only one).
void fill_audio_combo(const std::vector<AudioClipCPU>& clips);
void update_audio_seek_ui(bool reset);
/// The seek bar settled on @p target seconds: a sound not yet loaded (nothing played
/// since its entry or sound was picked) is loaded first, then played from there.
bool audio_seek_to(double target);

// ---- video_ui.cpp -- the Bink transport, subtitles and cinematic clips
void update_video_ui(bool reset);
void layout_video_subtitle();
void present_video_frame();
// ---- device_lost.cpp
/// The graphics device of the picture or 3D view was taken away: a new one, with what is on show
/// put up again. Lost again within 30 seconds (the file itself may be the cause), or no new device:
/// one message, and nothing more until an entry opens.
void check_lost_views();
/// Before an entry shows: the views have a device again if there is one.
void wake_lost_views();
/// Notes a loss at @p last; true when the one before was less than 30 seconds ago.
bool lost_again(ULONGLONG& last);
void say_view_gone(HWND owner);
void stop_video_stream();
void stop_video();
void populate_video_tracks();
void populate_video_clips();
/// Looks for the open movie's subtitles in the background (again, when the index or the
/// string keys have changed); does nothing with no movie open.
void request_video_subtitles();
/// WM_APP_VIDEO_SUBS_DONE: takes the result, or drops it when another movie is open since.
void on_video_subtitles_done(LPARAM lparam);
struct VideoSubtitlesResult {
    uint64_t generation = 0;
    castlemist::extract::MovieSubtitles found;
};
std::wstring start_video(const ExtractedEntry& e);
std::wstring cinematic_info_text(const ExtractedEntry& e, const std::wstring& error);
std::wstring start_cinp_video(int index);
std::wstring video_info_text(const VideoMeta& v, const std::wstring& error);

// ---- content_browser.cpp -- the cntc types/entries/assets drill-down
void render_content_sub();
std::wstring content_asset_kind(uint32_t fid);
void load_content_asset_fid(uint32_t fid);
void populate_content_master();
void on_content_master_select(int idx);
const std::vector<uint32_t>& selected_entry_assets();
void on_content_child_select(int oi);
void on_content_asset_select();
std::wstring content_type_label(uint32_t type);
int CALLBACK content_lv_compare(LPARAM l1, LPARAM l2, LPARAM lpctx);
void content_sort_click(int list, HWND lv, int col);

// ---- preview.cpp -- turning an ExtractedEntry into the visible preview surface
void update_preview_texture();
void populate_struct_tree();
/// Empties the Structure tab and drops a read that is still running: the entry it
/// was for is no longer open.
void clear_struct_tree();
/// The main window is going: no more reads for the Structure tab, and a result still queued is freed.
void stop_struct_reads();
/// Before static teardown: true when neither an entry nor its structure is still being read.
bool finish_entry_reads(int ms);
struct StructRead;
/// Shows a finished read in the Structure tab, unless it is no longer the one asked for.
void apply_struct_read(std::unique_ptr<StructRead> read);
// Runs populate_struct_tree() only if the Structure tab is the one currently
// showing and its content is stale (g_app->struct_tree_dirty); a no-op
// otherwise, cheap enough to call from relayout()/TCN_SELCHANGE on every tab
// click without re-parsing anything for tabs the user isn't looking at.
void populate_struct_tree_if_visible();
void apply_extracted_entry(uint32_t mft_index, ExtractedEntry&& entry);
/// Shows a model a tool made in the main preview, under @p title and @p note ("NPC 1202, asuramale look 1 of 3").
void show_made_model(std::shared_ptr<ModelPreview> model, std::string title, std::string note);
/// Stops the classic pane's audio clip (snd::play) and its seek-bar timer, and lets
/// the decoded clip go (snd::unload): the entry it came from is being replaced. Moves
/// the player's playback generation on, so a viewer's clip asked for before is not
/// started when its decode comes back.
void stop_audio();
/// A row's selection starts: the shown entry's sound stops now, then EntryOpened goes
/// to the shell. Not when the shell drains that event: a loose file applied in
/// between would lose its own clip's details to it.
void announce_entry_opened(uint32_t mft_index);
void on_entry_selected(uint32_t mft_index);
/// Stops the preview extract in flight, if any (a newly opened archive): its worker drops
/// it at its next check and posts nothing.
void cancel_preview_extract();

// ---- file_ops.cpp -- open, export, load template/keys, search and filters
bool load_dat_path(HWND hwnd, const wchar_t* path);
/// load_dat_path's second half, for an archive already read (on a worker, by the setup
/// window): makes @p fresh the open archive and resets every view of the old one.
/// @p revision: its archive identity when the reader has worked it out already.
void install_loaded_dat(HWND hwnd, Gw2Dat&& fresh, const wchar_t* path, std::string revision = {});
/// The one binding transition for g_app->data_gw2 (review R20 #9): every path that puts
/// an archive there calls this right after. Binds its revision (index queries then answer
/// only from a complete index of it), retires a content map of another revision, closes
/// an open index that may not answer for it, and refreshes the Data status window.
/// @p revision: as install_loaded_dat().
void on_archive_installed(std::string revision = {});
/// How many archives on_archive_installed() has bound so far (UI thread): a job that
/// recorded it can tell whether the archive it started with is still the open one,
/// even when the same path was reopened or opened again after another.
uint64_t archive_generation();
void do_open_file(HWND hwnd);
void do_load_template(HWND hwnd);
/// do_load_template without its dialog: installs the template at @p path and refreshes
/// every view that reads it. False (with @p error, the previous template kept) when it
/// will not load.
bool load_template_path(const std::wstring& path, std::string& error);
void load_keys_from(const std::wstring& csv_path);
void do_load_keys(HWND hwnd);
void try_autoload_keys();
void do_export(HWND hwnd, bool export_compressed);
/// The texture on show as a PNG, encoded on a worker.
void do_export_png(HWND hwnd);
/// What a save dialog starts with for the entry on show: its name, or its file id when it
/// has none (a guess is no name), then @p extension (with its dot).
std::wstring suggested_save_name(const std::wstring& extension);
/// The extension for an entry's decompressed bytes: ".dds", ".png", ".jpg", ".webp", else ".bin".
std::wstring decompressed_extension(const std::vector<uint8_t>& data);
/// The status line's "Saved <path>".
void set_saved_status(const std::wstring& path);
/// GetSaveFileNameW, or the test's answer (set_save_picker).
bool ask_save_path(OPENFILENAMEW& ofn);
void do_export_gltf_model(HWND hwnd);
void do_export_gltf_model_atlas(HWND hwnd);
/// Forgets an atlas bake that waits for its bar to show (the app is closing).
/// Answers the save dialog of an entry's, a model's and a texture's export in its place (nullopt:
/// cancelled); empty, Windows asks. For tests.
using SavePicker = std::function<std::optional<std::wstring>()>;
void set_save_picker(SavePicker picker);
void do_export_world_map(HWND hwnd);
/// @brief The File menu's "Prop and weather sounds" choice for map exports (on unless turned off; kept per user).
bool map_export_sounds();
/// The API key windows' "Get the guild's emblem" (character/fetch.h); kept in HKCU as AskGuildEmblem.
bool ask_guild_emblem();
void set_ask_guild_emblem(bool on);
void set_map_export_sounds(bool on);
/// @brief The File menu's "3D Stars in Map Exports" choice (off unless turned on; kept per user).
bool map_export_stars_3d();
void set_map_export_stars_3d(bool on);
/// @brief The File menu's "Everything at Once in Map Exports" choice: off, an export holds what the Map Window shows of
///        that map, or a normal day. Off again in the next session.
bool map_export_everything();
void set_map_export_everything(bool on);
/// @brief The File menu's "Keep Far Copies in Model Exports" choice (off unless turned on; kept per user).
bool model_export_far_copies();
void set_model_export_far_copies(bool on);
/// Takes the far copies out of @p model, an export's own copy, unless that choice keeps them
/// (exportgltf/far_copies.h). Returns how many.
size_t leave_out_export_far_copies(ModelPreview& model);
/// Export to Unity project... on a map (unity_export.h): the world export into the project.
void do_export_unity_world(HWND hwnd);
void export_map_piece(HWND hwnd, uint32_t file, const std::array<float, 4>& piece, bool to_middle, bool unity);
/// What a model glTF export hands back with WM_APP_GLTF_EXPORT_DONE. Each export has its own: two can run at once.
struct GltfExportMsg {
    castlemist::exportgltf::GltfExportResult result;
    std::string humanoid_note;
    std::string note;   ///< what the bake could not do, or empty
    size_t far_copies = 0;   ///< how many the file leaves out
};
/// Writes @p model to @p glbPath on a thread, which ends @p job and posts a GltfExportMsg to @p hwnd.
/// @p far_copies: how many were taken out of it, for the message.
void start_gltf_export(HWND hwnd, std::shared_ptr<const ModelPreview> model, const std::string& glbPath, uint32_t fileId,
                       const std::string& note, const ExportJob& job, size_t far_copies = 0);
void on_gltf_export_done(HWND hwnd, LPARAM lparam);
void on_world_export_done(HWND hwnd, LPARAM lparam);
bool world_export_running();
/// Asks a running world export to stop (the app is closing; review I5).
void cancel_world_export();
/// Waits up to @p ms, or through the marker update for a Unity world. True when none runs.
bool wait_world_export(int ms);
void do_export_vrchat_model(HWND hwnd);
/// For a model with more than ripper::kManyClips animation clips, asks "all of them?"
/// (no = only the basic ones) and calls @p go with the answer, or not at all when the question
/// is closed; with fewer, calls @p go at once with the default (all). In the shell @p go runs later, from the message loop.
void ask_model_clips(HWND owner, const ModelPreview& model, std::function<void(castlemist::ripper::ClipPick)> go);
void on_vrchat_model_done(HWND hwnd, bool cancelled, LPARAM lparam);
void do_export_skybox_map(HWND hwnd);
void on_skybox_export_done(HWND hwnd, LPARAM lparam);
bool skybox_export_running();
/// Asks a running skybox export to stop (the app is closing; R24 M1).
void cancel_skybox_export();
/// Waits up to @p ms for the skybox export thread to finish and joins it;
/// true when none runs. When it is still running then, it is detached and
/// false returned: the caller ends the process without CRT teardown.
bool wait_skybox_export(int ms);
/// Modal preview of the bake's below-horizon fill; false when cancelled.
bool run_sky_ground_preview(HWND owner, const castlemist::exportgltf::sky::SkyInputs& in,
                            castlemist::exportgltf::sky::GroundOptions& ground);
/// The same preview in the browser shell's own popup: returns at once, and @p then
/// runs with (accepted, ground) once it is answered. @p in must outlive this call only.
void begin_sky_ground_preview(HWND owner, const castlemist::exportgltf::sky::SkyInputs& in,
                              std::function<void(bool, const castlemist::exportgltf::sky::GroundOptions&)> then);
void do_save_model_texture(HWND hwnd, uint32_t fileId);
std::string combo_sel(HWND combo);
/// Refilters the list from the search box and the Type / Container / Content / Era / Seen
/// combos. Selects no row and opens nothing (mft::set_filter): only a click loads an entry.
void apply_filters();
void do_open_loose_file(HWND hwnd);
bool open_loose_file_path(HWND hwnd, const wchar_t* path);
void do_build_index(HWND hwnd);
/// "Update the index": makes the open index (or the one refused for this archive) anew in its own
/// place, without a question. Without one, or where it cannot be written, the save window of
/// do_build_index comes, and says why. Does nothing while a build runs.
void do_update_index(HWND hwnd);
/// Closes the open index because its file is about to be replaced; what the lists hold of it stays.
void set_aside_open_index();
/// do_build_index without its dialogs: indexes @p dat_path into @p out_path on a worker.
/// @p open_when_done opens the new index without asking. @p update: it is the open index, in
/// its own place. False when a build already runs.
bool start_index_build(HWND hwnd, const std::wstring& dat_path, const std::wstring& out_path, bool open_when_done,
                       std::optional<std::string> expected_destination = std::nullopt, bool update = false);
/// Asks the running index build (or its deferred publication) to stop: it keeps what is
/// done; building again resumes. False when no worker runs to read the request (none,
/// or its end is being handled). Safe after the main window is gone.
bool cancel_index_build();
/// A build (or its deferred publication) runs, or its end has not been handled yet.
bool index_build_active();
/// index_build_active() and still cancellable: its worker runs. Past that, the build's
/// end is being handled (publication, the open) and a cancel is not read.
bool index_build_cancellable();
/// The last build's failure (outcome Failed / ReplacedUnverified / PendingPromotion), or
/// empty when it completed or was cancelled. Cleared when a build starts.
std::wstring index_build_failure();
/// Forgets that failure, so "Do everything" tries the build again.
void clear_index_build_failure();
bool load_index_path(HWND hwnd, const wchar_t* path);
void on_index_build_done(HWND hwnd, WPARAM job_id);
void reject_open_index();
void do_search();
void do_clear_search();
/// A map entry's preview text (world_summary on a private Gw2Dat); preview.cpp. Never throws.
std::wstring map_preview_text(const std::string& dat_path, uint32_t file_id);
void populate_struct_container_combo();  // preview.cpp -- lists this entry's own chunks (id + name), from the parsed tree
void on_struct_container_changed();       // preview.cpp -- combo selection -> jump the tree to that chunk

// ---- chat_link_dialog.cpp -- the &[base64] chat-link decoder popup
void cl_do_decode();
std::wstring cmap_cache_path();
uint32_t cl_content_id();
void cl_show_resolved();
void cl_open_fid(uint32_t fid);
void cl_resolve_asset();
void cl_search(bool by_file_id);
LRESULT CALLBACK ChatLinkWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
void open_chat_link_decoder(HWND owner);

// ---- npc_dialog.cpp -- the NPC catalogue window (Tools menu)
void open_npc_catalogue(HWND owner);
/// Tools > Armor sets (window_proc.cpp): the shell's window. It has no classic dialog.
void open_armor_sets(HWND owner);
/// Tools > Character Creation (window_proc.cpp): the shell's editor window, with a 3D
/// pane of its own.
bool open_character_editor(HWND owner);   // false: it said why it did not open
/// Debug (GW2_NPCTEST): shows NPC @p npcId's body (its model file, or its race
/// body dressed from its first look) in the viewer, from the cached catalogue.
/// False when it has none or the cache is missing.
bool open_npc_body(uint32_t npcId);

// ---- content_map_service.cpp -- the shared cntc content-map build
enum class CmapEnsure { Ready, Building, Started, NeedDat, NeedIndex, InUse };
/// ensure_content_map's first answer: Building wins over built() (a build's
/// finalize already reports built), then Ready; nullopt = go on to load/build.
std::optional<CmapEnsure> ensure_precheck(bool building, bool built);
/// Why a rebuild may not discard the current map (nullopt = it may): a build is
/// running, a reader (character fetch) is using it, or there is no dat / index
/// to build a new one from.
std::optional<CmapEnsure> rebuild_precheck(bool building, int readers, bool dat_loaded, bool index_loaded);
/// Background readers of the shared cmap (character fetches) hold this for as
/// long as they read it; rebuild_content_map refuses (InUse) meanwhile.
void acquire_content_map_reader();
void release_content_map_reader();
int content_map_readers();
/// Moves whenever the archive, the content map or the index's words are about to change:
/// what a search in slices points into (castlemist/ui/sliced.h). Any thread.
uint64_t names_epoch();
void next_names_epoch();
std::wstring cmap_cache_path();
/// Ready if built or the disk cache loads; Building/Started post WM_APP_CMAP_DONE
/// to `notify` when the background build finishes; NeedDat/NeedIndex: the caller
/// tells the user what to open first.
CmapEnsure ensure_content_map(HWND notify);
/// Drops the map and its disk cache, then ensure_content_map(notify) -- unless
/// rebuild_precheck() refuses, in which case nothing is touched.
CmapEnsure rebuild_content_map(HWND notify);
/// May the archive's content map be built without being asked? Only with the archive and its
/// own index open, and once per archive (@p tried: the one it was last started for), so a
/// build that fails is not started over and over.
bool renewal_due(bool dat_loaded, bool index_usable, const std::string& bound, const std::string& tried);
/// What the status bar says of that build: there is no map at @p map_file, or it is one of
/// another version of castlemist or of other game files.
const wchar_t* renewal_line(const std::wstring& map_file);
/// Starts that build in the background when the archive has no usable map, and says so in the
/// status bar. Called whenever an archive or an index was opened. While it runs: says so again.
void renew_content_map(HWND hwnd);
/// That build runs, for the archive that is open.
bool renewing_content_map();
/// WM_APP_CMAP_DONE: when that build ended, says so and shows the names.
void on_content_map_renewed(HWND hwnd);
bool content_map_building();
/// For a worker that loads the disk cache itself (load_names_ahead): from true until
/// end_content_map_load() the map counts as being built, so nobody else reads it. False: a
/// map is in memory or in use, and is left alone.
bool begin_content_map_load();
void end_content_map_load();
/// The start is over: tells the windows that still wait for a map, unless one is being built.
void release_content_map_waiters();
/// The build's thread has not ended yet (it outlasts content_map_building() by its
/// notifications): what app exit waits for.
bool content_map_worker_running();
/// The map is in memory for the bound archive (any map when none is bound). Review R20 #9.
bool content_map_current();
/// content_map_current(), or makes it so: retires a map of another revision when no
/// reader holds it, then loads the disk cache only if it was written for the bound
/// archive. False while a build runs, while a stale map is still read, or with no cache.
bool content_map_usable();
/// Drops a map of another revision unless a build or a reader still uses it.
void retire_stale_content_map();

// ---- content_names.cpp -- game names + chat links for what uses a file
/// The game name of a content object: the web API's when it is cached, else the one in the
/// game's own text. nullptr = neither, and the API was not asked yet; "" = none.
const std::string* cached_content_name(uint32_t type, uint32_t id);
/// The same, copied under the cache's lock (a fetch may replace a value while it is read).
std::optional<std::string> content_name_copy(uint32_t type, uint32_t id);
/// For each (type, dataId): whether its name (or "none") is cached. One lock.
std::vector<bool> content_names_cached(const std::vector<std::pair<uint32_t, uint32_t>>& keys);
/// Whether name_for_files() would show a name (or "...") for these fileIds, from
/// what is already in memory only: never loads the map, its cache or the name file,
/// and never fetches. For paint code.
bool real_name_peek(const std::vector<uint32_t>& file_ids);
/// Queue names not cached yet for a background fetch from the public GW2 API, unless
/// names_online() (shell_new_version.h) is off;
/// `notify` gets WM_APP_CONTENT_NAMES_DONE as they arrive.
void request_content_names(HWND notify, const std::vector<castlemist::cmap::ContentRef>& refs);
/// The info panel's "Game content" section for entry `mft_index` (or the
/// content object selected in the cntc browser), queueing any missing names.
std::wstring content_links_text(uint32_t mft_index);
/// content_browser.cpp: an entry's game name for the entries table's Name column,
/// and filling those cells in once names arrive.
std::wstring content_object_name(const ContentObject& o);
void refresh_content_names();
/// The main list's Name column (mft::NameProvider): the first game name among
/// the objects that use any of `file_ids`, "+N" when more use it.
bool name_for_files(const std::vector<uint32_t>& file_ids, bool fetch, std::wstring& out);
/// Download the name of every API-nameable content object in the background
/// (building the content map first if needed), so browsing never waits on the
/// API and the search box can find anything by name. `quiet`: report problems
/// in the status bar instead of a message box.
void download_all_names(HWND hwnd, bool quiet);
/// download_all_names' worker runs, or waits for the content map build to finish first.
bool names_download_active();
/// Why the last bulk name download stopped early; empty when it finished or none ran.
std::wstring names_download_failure();
/// Forgets that failure, so "Do everything" tries the download again.
void clear_names_download_failure();
/// App exit: asks the download's worker to stop after its current request.
void cancel_names_download();
/// The download's worker thread runs (any thread).
bool names_download_running();
/// Whether a finished download of the content map snapshotted from archive revision
/// @p source_rev may stamp the names as current: only while that revision is still the
/// bound one, and not for an unbound (empty) revision.
bool names_stamp_applies(const std::string& source_rev, const std::string& bound_rev);
void on_main_cmap_done(HWND hwnd);
void on_names_progress(size_t done, size_t total);
void on_names_bulk_done(bool ok, size_t total);
/// Base ids of every entry used by a content object whose cached name contains
/// `key` (name_query_key form), or whose Name cell shows a content folder that does. `named_total`: how many names are cached.
std::vector<uint32_t> base_ids_matching_name(const std::wstring& key, size_t* named_total);
/// The same in slices, into @p out. Only while names_epoch() stays as it was.
Sliced find_names(std::wstring key, std::vector<uint32_t>& out, size_t* named_total);
/// Every base id whose Name cell may show something now, sorted. No other one shows
/// anything (without starting work for it), so a pass over all names asks only for these:
/// most of an archive's 800,000 entries have none.
std::vector<uint32_t> base_ids_with_names();
/// The same in slices, into @p out. Only while names_epoch() stays as it was.
Sliced list_names(std::vector<uint32_t>& out);
/// Re-show the current entry's info panel (e.g. once names or the map arrive).
void refresh_entry_info();
/// refresh_entry_info() within about 200 ms, once for a burst of callers (game-name
/// batches): rebuilding the panel per batch cost the UI thread for every one.
void request_entry_info_refresh();
/// Loads the content map's disk cache and content_names.tsv for the archive just bound,
/// so the list's first paint does not (name_for_files would, inside LVN_GETDISPINFO).
void warm_name_caches();
/// The same, plus the content folders and the lookup by file, for the archive @p dat of
/// @p revision before it is installed. On a worker, between begin_ and end_content_map_load().
void load_names_ahead(Gw2Dat& dat, const std::string& revision);
/// The archive's own map names take the place of the API's in the name cache (in memory):
/// the names search, the info panel and the guesses then use them, and none is fetched.
void adopt_map_names(const castlemist::format::MapNames& names);

// ---- shell_map_names.cpp -- the maps' names, read from the archive (castlemist/ui/shell_map_names.h)
/// Another archive is bound: its names from map_names.tsv, or none.
void load_map_names_cache();
/// Reads them from the archive on a worker, once per archive, when they are not here.
void read_map_names();
/// WM_APP_MAP_NAMES_DONE.
void on_map_names_done();
/// App exit: asks the worker to stop after the current file.
void stop_map_names();
/// Whether names are on their way.
bool map_names_reading();
/// Starts a read if one is needed. The function it gives is for a worker thread: it waits
/// for that read and returns the names (never null; empty when they did not read).
/// @p quit ends the wait early (what is here then, maybe nothing).
std::function<std::shared_ptr<const castlemist::format::MapNames>()> map_names_waiter(std::function<bool()> quit = {});
/// The worker's thread runs (any thread).
bool map_names_worker_running();
/// The developers' name of the map file at @p base_id when the game has none for it, or null.
const std::wstring* map_codename_for_row(uint32_t base_id);
/// The info panel's section on the maps that use this map file, or "".
std::wstring map_names_text_for(uint32_t mft_index);

// ---- shell_map_pictures.cpp -- what the paged pictures are (castlemist/ui/shell_map_pictures.h)
/// Another archive is bound: its pictures from map_pictures.tsv, or none.
void load_map_pictures_cache();
/// WM_APP_MAP_PICTURES_DONE.
void on_map_pictures_done();
/// App exit: asks the worker to stop after the current file.
void stop_map_pictures();
bool map_pictures_worker_running();
/// As map_names_waiter().
std::function<std::shared_ptr<const castlemist::format::MapPictures>()> map_pictures_waiter(std::function<bool()> quit = {});
/// Whether @p entry was drawn before it was known to be a world map picture: draw it again.
bool map_picture_outdated(const ExtractedEntry& entry, const std::vector<uint32_t>& file_ids);
/// Asks for the pictures when @p entry may be one, or a page of one.
void ask_map_pictures_for(const ExtractedEntry& entry);
/// The info panel's section on a paged picture or a page of one, or "".
std::wstring map_pictures_text_for(uint32_t mft_index);

// ---- name_guesses.cpp -- guessed names for models the API cannot name (session only)
/// The main list's mft::GuessProvider: the guess for a row the index says is a model.
/// `fetch` queues the row for a background read when nothing is known yet. Never throws.
bool guess_for_row(uint32_t base_id, bool fetch, std::wstring& text);
// The words the open index holds for its models (detail/index_side.h): a row shows them at
// once, until its own guess is read.
/// The rows whose guess has those words and @p key in them, by base id: never a row with
/// a real name.
std::vector<uint32_t> base_ids_matching_guess(const std::wstring& key);
/// The same in slices, into @p out. Only while names_epoch() stays as it was.
Sliced find_guesses(std::wstring key, std::vector<uint32_t>& out);
/// Appends the base ids with a finished guess, or with words in the index.
void add_guessed_bases(std::vector<uint32_t>& out);
/// The main list's mft::GuessShownPeek, for custom draw: whether the Name cell of
/// this row shows a guess. Looks only at what is cached; starts and loads nothing.
bool guess_shown_peek(uint32_t base_id, const std::vector<uint32_t>& file_ids);
/// WM_APP_NAME_GUESSES_DONE: take the worker's results and redraw the list.
void on_name_guesses_done();
/// WM_APP_CONTENT_NAMES_DONE: guesses whose clues waited for names resolve again
/// (a batch at a time, on a timer).
void on_content_names_for_guesses();
/// The content map is ready: guesses whose clues waited for it resolve again.
void on_content_map_for_guesses();
/// Forget every guess (another archive: base_ids now mean other entries).
void reset_name_guesses();
/// Another index was opened or the open one let go: its clue tables (shared textures,
/// map props) may differ, so every guess is redone and the visible cells ask again.
void on_index_changed_for_guesses();
/// A struct template was installed: guesses made with the old one, failed ones
/// included, are forgotten and the visible Name cells ask again.
void on_struct_template_installed();
/// Stop the guess worker for good: nothing more is queued or posted, and its thread
/// has ended when this returns (WM_DESTROY, and again after the message loop).
void stop_name_guesses();
/// The info panel's "Name guess" section for the selected model entry, or "" when it
/// is not a model or has a real (or pending) game name.
std::wstring name_guess_text(uint32_t mft_index);
/// The extract worker's guess for archive row @p mft_index (ExtractResult::name_guess),
/// made with @p tpl. name_guess_text() takes it instead of guessing again on this
/// thread when it is for the row on show and @p tpl is still the current template.
void set_precomputed_name_guess(uint32_t mft_index, std::shared_ptr<const guess::GuessResult> result,
                                std::shared_ptr<const nlohmann::json> tpl);
std::wstring asset_path_text(uint32_t mft_index);
// ---- submesh_names.cpp
/// The info panel's "Submesh names" section for the model on show (each submesh's label
/// and file name, submesh_names_section), or "" when it is not a model or names no mesh.
/// Decoded once per model.
std::wstring submesh_names_text();

/// Opens a dat fileId in the main window as a click on its row would: brings the window
/// forward, clears the Type / Container / Content / Era / Seen filters (they could hide
/// it), searches the id as a file id, then selects, focuses and scrolls to its row and
/// loads its preview. The status bar says what happened (navigate_status): "Opening..." while the
/// preview loads, then navigate_preview_done's outcome. Shared by the Character Ripper's
/// "Open model", the chat-link dialog, the NPC dialog and the map window.
void navigate_to_file_id(uint32_t fid);
/// The preview extraction of @p generation finished (@p ok, else @p error): when it is the
/// one navigate_to_file_id started, the status bar says whether the entry opened.
void navigate_preview_done(uint64_t generation, bool ok, const std::string& error);
/// The preview started as @p from is being extracted again as @p to (settle_extract_result's
/// Requeue): a navigate_to_file_id waiting on @p from waits for @p to instead.
void navigate_preview_requeued(uint64_t from, uint64_t to);

/// What navigate_to_file_id could do with a fileId.
enum class NavigateResult {
    NoFileId,    ///< 0: nothing to open.
    NeedDat,     ///< No .dat is open, so there is no list to show it in.
    NotInDat,    ///< The open .dat has no entry for it.
    PastArchive, ///< The .dat maps it to a base id past its last MFT row: no entry to open.
    NotInList,   ///< It has an entry, but the filtered list does not show it.
    Opening,     ///< Its row is selected and its preview is loading.
    Opened,      ///< Its preview loaded (WM_APP_EXTRACT_DONE).
    Failed,      ///< Its preview could not be extracted (the error is given).
};

/// The status-bar line for @p r: the fileId and, once it was found, its base id; for Failed,
/// @p error.
inline std::wstring navigate_status(NavigateResult r, uint32_t fid, uint32_t baseId, const std::wstring& error = {}) {
    const std::wstring f = std::to_wstring(fid), b = std::to_wstring(baseId);
    switch (r) {
        case NavigateResult::NoFileId: return L"No file id to open.";
        case NavigateResult::NeedDat: return L"Open the Gw2.dat first (File > Open) to show file id " + f + L".";
        case NavigateResult::NotInDat: return L"File id " + f + L" is not in the open Gw2.dat.";
        case NavigateResult::PastArchive:
            return L"File id " + f + L" maps to base id " + b + L", past the end of the open Gw2.dat.";
        case NavigateResult::NotInList:
            return L"File id " + f + L" (base id " + b + L") is in the dat but not in the file list.";
        case NavigateResult::Opening: return L"Opening file id " + f + L" (base id " + b + L")...";
        case NavigateResult::Opened: return L"Opened file id " + f + L" (base id " + b + L").";
        case NavigateResult::Failed:
            return L"Could not open file id " + f + L" (base id " + b + L"): " + (error.empty() ? L"extraction failed" : error);
    }
    return {};
}

// ---- data_status_ui.cpp -- is every export input current? (badge + window)
/// What would make a row current again; the window's fix button runs it.
enum class DataFix {
    None, OpenDat, BuildIndex, UpdateIndex, LoadTemplate, BuildContentMap, RebuildContentMap,
    DownloadNames, ManageKeys, CheckKeys, LoadStringKeys
};
/// Which file a row is about, for code that reads the rows (the setup window).
/// CheckFailed: the check itself failed, and this lone row's detail says why.
enum class DataItem { Other, Dat, Index, NameGuessClues, Template, ContentMap, Names, CheckFailed };
struct DataRow {
    std::wstring name, role, path, detail;
    castlemist::db::Freshness state = castlemist::db::Freshness::Unknown;
    DataFix fix = DataFix::None;
    DataItem item = DataItem::Other;
};
struct DataBadge {
    int stale = 0, missing = 0, unknown = 0;
    std::wstring text;
};
/// The badge text for a set of rows ("Data: up to date", "Data: 2 stale", ...).
DataBadge data_badge(const std::vector<DataRow>& rows);
/// Ask for a re-check from any thread. `check_keys`: also ask the GW2 API
/// whether each saved key still works (network).
void request_data_status_refresh(bool check_keys = false);
void on_data_status_refresh(bool check_keys);
void on_data_status_done(LPARAM lparam);
void update_data_badge();
COLORREF data_badge_colour();
std::wstring data_status_summary();
std::wstring data_status_summary(const std::vector<DataRow>& rows);
/// One line naming every stale input, for dialogs that export; empty when none.
std::wstring data_status_export_warning(const std::vector<DataRow>& rows);
/// Record that `key` ("content_map", "content_names") was just built from the
/// dat with fingerprint `fp`. Any thread.
void stamp_data_file(const char* key, const castlemist::db::DatFingerprint& fp);
void open_data_status_dialog(HWND owner);
/// The rows of the last finished check (UI thread; empty before the first one).
const std::vector<DataRow>& data_status_rows();
/// Checks started / finished so far (UI thread). A check started after an event is the
/// first whose rows reflect it: wait until finished >= started-at-the-event + 1.
uint64_t data_status_checks_started();
uint64_t data_status_checks_finished();
/// archive_generation() when the last finished check took its snapshot: rows of an
/// archive that is no longer the open one are not about it.
uint64_t data_status_rows_archive_generation();
/// file_ops.cpp: the textkeys.csv in use, empty when none was loaded.
std::wstring loaded_string_keys_path();

// ---- character_dialog.cpp / character_keys_dialog.cpp -- Character Ripper
void open_character_dialog(HWND owner);
void open_character_keys_dialog(HWND owner, std::function<void()> on_changed);
/// KEY1: where the API keys are kept (character::default_key_paths: the
/// protected store, or the plain file when CASTLEMIST_PLAIN_KEYS=1).
castlemist::character::KeyPaths ui_key_paths();
/// KEY1, UI thread only: the first time keys are needed, move a plain
/// api_keys.json into the protected store and ask (a message box owned by
/// @p owner, at most once per session) whether to delete the plain file.
/// R12: false while the move has failed (the user was told why); it is tried
/// again on the next call, and callers then show no key editor or key list.
bool prepare_api_keys(HWND owner);
/// R12: true once the migration succeeded or was not needed this session.
bool api_keys_ready();
// look_dialog.cpp -- Character Ripper > Edit look...
void open_look_dialog(HWND owner, const castlemist::character::CharacterManifest& manifest);

// ---- dye_dialog.cpp -- the viewer's armor dye channels
/// Opens (or raises) the Dyes window for the current armor model.
void open_dye_dialog(HWND owner);
/// Tells an open Dyes window the model changed (channels, enabled state).
void dye_dialog_model_changed();

// ---- material_dialog.cpp -- the viewer's game-shader material editor
/// Opens (or raises) the Materials window for the current model.
void open_material_dialog(HWND owner);
/// Re-applies the current model's material edits to @p model's game materials
/// (rebuilt from scratch just before, e.g. by a dye pick); the caller then
/// refreshes the renderer. @p dyes: a mount's dye uniforms, re-set on any
/// material whose shaders an edit replaced (null when none).
void apply_material_edits(ModelPreview& model, const std::map<std::string, std::array<float, 4>>* dyes);
/// A model was just loaded into current_entry (dyes/atlas already applied, not
/// yet uploaded): keeps its authored materials, adds them to the session's
/// material library and applies any edits this session holds for it.
void material_edits_model_loaded(uint32_t mft_index, const std::map<std::string, std::array<float, 4>>* dyes);
/// Debug (GW2_MATTEST): edits the loaded model's materials through the
/// Materials window and writes screenshots + mattest.txt into @p dir.
void run_material_selftest(const std::string& dir, uint32_t donorModel);
/// Re-bakes the current armor model's atlas with g_app->armor_dyes, or sets a
/// shader-dyed model's (a mount's) dye uniforms from g_app->shader_dyes, and
/// shows it in every view without reloading the model. False when the model
/// has no dye channels.
bool rebake_armor_dyes();
/// Puts @p model, the file on show loaded with its set of materials @p material_set, in place of the one on
/// show: dyes and material edits go on again, and camera, clip and parts stay. False: no plain model is on show.
bool show_with_materials(std::shared_ptr<ModelPreview> model, uint64_t material_set);
/// WM_APP_SURFACES_DONE: puts them into the model on show, unless another one or another dye came since.
void on_surfaces_done(uint64_t id);
/// A copy of the model on show for an export, whole: surfaces still being made are finished first.
std::shared_ptr<ModelPreview> copy_shown_model();
/// The dye picks the current model uses: shader_dyes or armor_dyes.
std::array<castlemist::ripper::DyeChoice, 4>& current_dyes();
/// What the current model shows: those picks, and own_dyes where none was made.
std::array<castlemist::ripper::DyeChoice, 4> worn_dyes();
/// Gives the current model, when it is a homestead's door, the game's own dyes for it (own_dyes). True when it has some.
bool put_on_door_dyes();
std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& w);
/// In lower case, in every alphabet.
std::string lower_text(const std::string& s);

// ---- token_decoder_dialog.cpp -- token / filename-bytes decoder popup
LRESULT CALLBACK TokenDecoderWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
void open_token_decoder(HWND owner);

// ---- uv_map_dialog.cpp -- the UV map viewer popup
LRESULT CALLBACK UvMapWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
void open_uv_map_viewer(HWND owner);
void uv_map_notify_changed(); // no-op unless the popup is open

// ---- bake_select_dialog.cpp -- the atlas-bake material selection popup
struct BakeSelectResult {
    bool proceed = false;           ///< false = Cancel / closed -- abort the export entirely.
    std::set<uint32_t> selected;    ///< ModelMaterialCPU::index values to bake; the rest export plain.
    bool gameLight = false;         ///< Bake the light of the Game 1:1 view in, not the plain colour.
};
BakeSelectResult show_bake_select_dialog(HWND owner, const ModelPreview& model);
/// The same question in the browser shell's own popup: returns at once, and
/// @p then runs with the answer once it is given (castlemist/ui/shell_popups.h).
void begin_bake_select(HWND owner, const ModelPreview& model, std::function<void(BakeSelectResult)> then);

// ---- texture_gallery.cpp -- View > Texture Gallery
/// Opens (or raises) the gallery; needs the index and the dat. @p preset
/// "ui-candidates" starts on the window-art filter (GW2_GALLERY).
void open_texture_gallery(HWND owner, const char* preset = nullptr);
/// Not owned by the main window, so the main window closes it (WM_DESTROY).
/// @p to_come_back: another archive is being opened. texture_gallery_follow_archive() opens it again
/// with the same filters.
void close_texture_gallery(bool to_come_back = false);
/// Opens the gallery that closed for another archive, once an index of it is in use.
void texture_gallery_follow_archive();
/// What the paged pictures are came: world map pages are drawn again.
void texture_gallery_map_pictures();

// ---- particle_browser.cpp -- View > Particle Browser
/// Opens (or raises) the browser; needs the dat, its index and the struct template.
void open_particle_browser(HWND owner);
/// Not owned by the main window, so the main window closes it (WM_DESTROY).
void close_particle_browser();

// ---- setup_wizard.cpp -- Tools > Set up castlemist (decisions: detail/setup_wizard.h)
/// Opens (or raises) the setup window.
void open_setup_wizard(HWND owner);
/// Startup: opens the window once when nothing is set up yet (no Gw2.dat, index or
/// struct template) and the user has not ticked "Don't open this at startup".
void maybe_offer_setup_at_startup(HWND owner);
/// Startup: a Bink DLL chosen in the window becomes GW2_BINK_DLL for this process
/// (unless that is set already), so videos find it.
void apply_saved_bink_dll();
/// The main window's hooks: an index build's progress and its end; data status rows arrived.
void setup_wizard_index_progress(size_t done, size_t total);
void setup_wizard_data_status_changed();
/// Waits up to @p ms for the window's workers (opening a dat, generating the template)
/// to end; true when none runs.
bool setup_wizard_wait_workers(int ms);

// ---- ui_prefs.cpp -- per-user UI preferences (HKCU\Software\castlemist, as the theme)
std::optional<DWORD> read_ui_pref_dword(const wchar_t* name);
void write_ui_pref_dword(const wchar_t* name, DWORD value);
std::wstring read_ui_pref_string(const wchar_t* name);
void write_ui_pref_string(const wchar_t* name, const std::wstring& value);

// ---- asset_ages_ui.cpp -- release dating: the Era / First seen columns and filters
/// A complete index matched to the open archive is installed: record it in the
/// observation history and build every base's age on a background thread, then install
/// the list's age provider and enable the Era / Seen filters (WM_APP_ASSET_AGES_DONE).
/// Never blocks the UI thread; a failure only leaves the columns blank and says why.
void start_asset_ages(const std::wstring& index_path);
/// The open index went away or changed: drop the ages (blank columns) and cancel a job
/// still running for the old one. With @p why_unavailable null the Era / Seen filters are
/// hidden (no index); otherwise an index is open but cannot be dated, and they stay shown,
/// disabled, while the status bar and the info panel say @p why_unavailable. When an Era /
/// Seen filter was narrowing the list, the remaining filters are reapplied (apply_filters:
/// opens nothing) -- now, or with @p refilter_now false (finish_open_index, while the
/// other combos still hold the previous index's values) by the next start / reset.
void reset_asset_ages(const wchar_t* why_unavailable = nullptr, bool refilter_now = true);
/// WM_APP_ASSET_AGES_DONE: take the worker's result (lparam; wparam is its job's serial)
/// and install it if current.
void on_asset_ages_done(WPARAM serial, LPARAM lparam);
/// Publishing an index (file_ops.cpp), UI thread, before the publish worker starts: a
/// dating job reading the index is cancelled between its steps (and rerun after the
/// publish), and no job opens the index until release_asset_ages_hold().
void hold_asset_ages_for_publish();
/// Any thread (the publish worker, before it moves the new index into place): waits until
/// no dating job has the index open. False when @p cancel is set first or it timed out.
bool wait_asset_ages_off_index(const std::atomic<bool>* cancel);
/// Any thread, idempotent: the publish is over; dating may open the index again.
void release_asset_ages_hold();
/// WM_DESTROY: cancel a running job, wait for it briefly, and free a result never
/// dispatched. A job still in a step is left to finish_asset_ages_on_shutdown, so closing
/// the window does not wait for it; its later post fails and frees its result.
void stop_asset_ages();
/// After the message loop (application.cpp): join a job WM_DESTROY left running.
void finish_asset_ages_on_shutdown();
/// The Era / Seen filters as the combos stand; inactive when they are disabled.
/// Defined in asset_ages_ui.cpp (detail/asset_age_view.h has the type).
bool age_filter_active();
/// Narrows @p ids (base ids, in list order) by the Era / Seen filters; when
/// @p all_rows, @p ids is ignored and every row of the open archive is the candidate set.
std::vector<uint32_t> narrow_by_age_filter(const std::vector<uint32_t>& ids, bool all_rows);
/// The rows of @p query (called with a row limit; negative = all) narrowed by the Era /
/// Seen filters, at most @p cap: the cap applies after the age filter
/// (age::query_then_filter_by_age), so no match is lost to the query's limit.
std::vector<uint32_t> query_with_age_filter(const std::function<std::vector<uint32_t>(int limit)>& query, int cap);
/// The info panel's "Release dating" section for @p mft_index ("" with no index).
std::wstring asset_age_text(uint32_t mft_index);
/// Resets the Era / Seen combos to "all" (navigation clears every filter that could hide
/// its target).
void clear_age_filters();

// ---- index_ui.cpp -- opening a gw2index SQLite and wiring its filters
/// Reads the index just opened (castlemist::db) and puts it in place; the window stands
/// still meanwhile (start_open_index, detail/background_open.h, does not).
void finish_open_index(HWND hwnd, bool silent);
struct IndexSide;
/// Its second half: @p read is what read_index_side() read of the open index.
void apply_index(HWND hwnd, bool silent, IndexSide&& read);
/// The Gw2.dat the open index was built from, when no archive is open; empty when it is gone.
std::wstring dat_of_index(HWND hwnd, bool silent);
void do_open_index(HWND hwnd);
/// Exe-relative places the gw2index database may live, best first.
std::vector<std::wstring> index_db_candidates();
/// Opens the first of them that answers for the open archive, in the background in the
/// browser shell. @p then runs once one is in place, or none was.
void try_autoload_index(HWND hwnd, std::function<void()> then);

// ---- star_view.cpp -- the STAR star-field preview surface
/// Creates the star view (its toolbar and map) as a hidden child of @p parent.
HWND star_view_create(HWND parent);
/// Shows @p sf in the star view (copied); nullptr clears it.
void star_view_set_entry(const StarFieldPreview* sf);

// ---- window_proc.cpp -- the menu and the three window procedures
// application.cpp: the classic startup, in parts the browser shell shares (shell_bridge.cpp).
/// Theme, fonts, the Bink DLL, setup paths, common controls, OLE and the window classes.
void prepare_process(HINSTANCE instance);
/// The main window's Direct3D views, each once: they say so when they cannot be made.
void start_picture_view(HWND hwnd);
void start_model_view(HWND hwnd);
/// `castlemist.exe [<Gw2.dat>] [<baseId>]`. @p then runs once that archive is open, or none is.
void apply_command_line(HWND hwnd, std::function<void()> then);
/// The index autoload, the data-status check, the setup offer and the gallery and
/// particle hooks, once the window shows.
void startup_autoload(HWND hwnd, bool mapwin_hook);
/// After the message loop: joins the workers, then returns @p exit_code (or ends the
/// process when one cannot be joined).
int shutdown_tail(int exit_code);

HMENU build_menu();
/// What closing asks while an export runs; empty when none does.
std::wstring running_export_question();
LRESULT CALLBACK PreviewWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
LRESULT CALLBACK ModelWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
LRESULT CALLBACK BgfxWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
/// Hands the current entry to the "Game 1:1" surface, initialising bgfx on
/// first use. No-op unless the view is active and the entry is a model.
void sync_bgfx_view();
LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);

} // namespace castlemist::ui
