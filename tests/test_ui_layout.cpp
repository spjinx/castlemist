/// @file
/// @brief Tests for the Win32 shell's non-visual invariants.
///
/// Most of the ui layer needs a real window, so it is exercised by the headless
/// `GW2_*` hooks (see docs/testing.md) rather than from here. What *can* be
/// checked without a window is the part that has silently broken before: the
/// control-id table. Ids are assigned by hand across several ranges, and a
/// duplicate does not fail to compile -- it makes two controls answer to the
/// same WM_COMMAND, so one of them quietly stops working.

#include "test_framework.h"

#include "detail/app_state.h"

#include <algorithm>
#include <map>
#include <string>
#include <vector>

using namespace castlemist::ui;

namespace {

struct Id {
    const char* name;
    UINT_PTR value;
};

/// Every control and command id the window uses.
const Id kIds[] = {
    {"ID_TOOLS_ARMOR_SETS", ID_TOOLS_ARMOR_SETS},
    {"ID_TOOLS_WHATS_NEW", ID_TOOLS_WHATS_NEW},
    {"ID_TOOLS_FIND_PROP", ID_TOOLS_FIND_PROP},
    {"ID_TOOLS_MANIFESTS", ID_TOOLS_MANIFESTS},
    {"ID_TOOLS_MUSIC", ID_TOOLS_MUSIC},
    {"ID_TOOLS_POSE", ID_TOOLS_POSE},
    {"ID_TOOLS_UNUSED_FILES", ID_TOOLS_UNUSED_FILES},
    {"ID_TOOLS_PICTURE_SEARCH", ID_TOOLS_PICTURE_SEARCH},
    {"ID_TOOLS_EXE_SHADERS", ID_TOOLS_EXE_SHADERS},
    {"ID_TOOLS_SPOKEN_LINES", ID_TOOLS_SPOKEN_LINES},
    {"ID_TOOLS_CHAT_LINKS", ID_TOOLS_CHAT_LINKS},
    {"ID_TOOLS_ACHIEVEMENTS", ID_TOOLS_ACHIEVEMENTS},
    {"ID_TOOLS_GEM_STORE", ID_TOOLS_GEM_STORE},
    {"ID_TOOLS_COMPARE", ID_TOOLS_COMPARE},
    {"ID_TOOLS_MOUNTS", ID_TOOLS_MOUNTS},
    {"ID_TOOLS_MUSEUM", ID_TOOLS_MUSEUM},
    {"ID_TOOLS_ONE_PAGE", ID_TOOLS_ONE_PAGE},
    {"ID_TOOLS_EMOTES", ID_TOOLS_EMOTES},
    {"ID_TOOLS_BUILDS", ID_TOOLS_BUILDS},
    {"ID_TOOLS_WORLD_MAP", ID_TOOLS_WORLD_MAP},
    {"ID_TOOLS_COLLECTIBLES", ID_TOOLS_COLLECTIBLES},
    {"ID_TOOLS_BOOKS", ID_TOOLS_BOOKS},
    {"ID_TOOLS_TALKS", ID_TOOLS_TALKS},
    {"ID_TOOLS_GUILD_EMBLEM", ID_TOOLS_GUILD_EMBLEM},
    {"ID_TOOLS_SKILL_PREVIEW", ID_TOOLS_SKILL_PREVIEW},
    {"ID_TOOLS_TRANSFORMATIONS", ID_TOOLS_TRANSFORMATIONS},
    {"ID_TOOLS_ADDONS", ID_TOOLS_ADDONS},
    {"ID_TOOLS_RECIPES", ID_TOOLS_RECIPES},
    {"ID_TOOLS_STORIES", ID_TOOLS_STORIES},
    {"ID_TOOLS_FAVORITES", ID_TOOLS_FAVORITES},
    {"ID_TOOLS_CHARACTER_EDITOR", ID_TOOLS_CHARACTER_EDITOR},
    {"ID_FILE_OPEN", ID_FILE_OPEN},
    {"ID_FILE_EXPORT_COMPRESSED", ID_FILE_EXPORT_COMPRESSED},
    {"ID_FILE_EXPORT_DECOMPRESSED", ID_FILE_EXPORT_DECOMPRESSED},
    {"ID_FILE_EXIT", ID_FILE_EXIT},
    {"ID_FILE_LOAD_TEMPLATE", ID_FILE_LOAD_TEMPLATE},
    {"ID_FILE_LOAD_KEYS", ID_FILE_LOAD_KEYS},
    {"ID_FILE_OPEN_INDEX", ID_FILE_OPEN_INDEX},
    {"ID_FILE_EXPORT_GLTF_MODEL", ID_FILE_EXPORT_GLTF_MODEL},
    {"ID_FILE_EXPORT_WORLD_MAP", ID_FILE_EXPORT_WORLD_MAP},
    {"ID_FILE_EXPORT_GLTF_MODEL_ATLAS", ID_FILE_EXPORT_GLTF_MODEL_ATLAS},
    {"ID_TOOLS_DECODE_LINK", ID_TOOLS_DECODE_LINK},

    {"ID_LISTVIEW", ID_LISTVIEW},
    {"ID_HEX_BEFORE", ID_HEX_BEFORE},
    {"ID_HEX_AFTER", ID_HEX_AFTER},
    {"ID_INFO_PANEL", ID_INFO_PANEL},
    {"ID_TAB", ID_TAB},
    {"ID_SPLIT_LIST_MIDDLE", ID_SPLIT_LIST_MIDDLE},
    {"ID_SPLIT_MIDDLE_INFO", ID_SPLIT_MIDDLE_INFO},
    {"ID_SPLIT_CONTENT", ID_SPLIT_CONTENT},
    {"ID_SPLIT_CONTENT_H", ID_SPLIT_CONTENT_H},
    {"ID_SEARCH_EDIT", ID_SEARCH_EDIT},
    {"ID_SEARCH_FILEID_CHECK", ID_SEARCH_FILEID_CHECK},
    {"ID_SEARCH_BUTTON", ID_SEARCH_BUTTON},
    {"ID_CLEAR_BUTTON", ID_CLEAR_BUTTON},
    {"ID_FILTER_TYPE", ID_FILTER_TYPE},
    {"ID_FILTER_CONTAINER", ID_FILTER_CONTAINER},

    {"ID_ZOOM_IN", ID_ZOOM_IN},
    {"ID_ZOOM_OUT", ID_ZOOM_OUT},
    {"ID_ROTATE", ID_ROTATE},
    {"ID_FIT", ID_FIT},
    {"ID_MODE_FULL", ID_MODE_FULL},
    {"ID_MODE_PLAIN", ID_MODE_PLAIN},
    {"ID_MODE_WIRE", ID_MODE_WIRE},
    {"ID_MODEL_RESET", ID_MODEL_RESET},
    {"ID_MODE_SKEL", ID_MODE_SKEL},
    {"ID_MODE_SHADER", ID_MODE_SHADER},
    {"ID_ANIM_COMBO", ID_ANIM_COMBO},
    {"ID_ANIM_PLAY", ID_ANIM_PLAY},
    {"ID_LAYER_PROP", ID_LAYER_PROP},
    {"ID_LAYER_ZONE", ID_LAYER_ZONE},
    {"ID_LAYER_COLL", ID_LAYER_COLL},
    {"ID_TEX_FULLRES", ID_TEX_FULLRES},

    {"ID_AUDIO_PLAY", ID_AUDIO_PLAY},
    {"ID_AUDIO_STOP", ID_AUDIO_STOP},
    {"ID_AUDIO_COMBO", ID_AUDIO_COMBO},
    {"ID_AUDIO_SEEK", ID_AUDIO_SEEK},

    {"ID_CONTENT_LIST", ID_CONTENT_LIST},
    {"ID_CONTENT_CHILD", ID_CONTENT_CHILD},
    {"ID_CONTENT_ASSET_LIST", ID_CONTENT_ASSET_LIST},

    {"ID_LIGHT_PREPASS", ID_LIGHT_PREPASS},
    {"ID_ALPHA_TOGGLE", ID_ALPHA_TOGGLE},
    {"ID_SUBMESH_COMBO", ID_SUBMESH_COMBO},
    {"ID_LOD_COMBO", ID_LOD_COMBO},
    {"ID_LOD_SIDE_BY_SIDE", ID_LOD_SIDE_BY_SIDE},
    {"ID_TEX_REDUCED", ID_TEX_REDUCED},
    {"ID_EFFECTS_TOGGLE", ID_EFFECTS_TOGGLE},
    {"ID_LIGHT_SLIDER", ID_LIGHT_SLIDER},
    {"ID_LIGHT_ANGLE", ID_LIGHT_ANGLE},
    {"ID_LIGHT_FOLLOW", ID_LIGHT_FOLLOW},

    {"ID_GIZMO_MOVE", ID_GIZMO_MOVE},
    {"ID_GIZMO_ROTATE", ID_GIZMO_ROTATE},
    {"ID_GIZMO_SCALE", ID_GIZMO_SCALE},
    {"ID_GIZMO_GRID", ID_GIZMO_GRID},
    {"ID_GIZMO_RESET", ID_GIZMO_RESET},
    {"ID_MAP_PREVIEW", ID_MAP_PREVIEW},
    {"ID_CLOTH_TOGGLE", ID_CLOTH_TOGGLE},
    {"ID_STRS_LIST", ID_STRS_LIST},

    {"ID_VIDEO_PLAY", ID_VIDEO_PLAY},
    {"ID_VIDEO_STOP", ID_VIDEO_STOP},
    {"ID_VIDEO_LOOP", ID_VIDEO_LOOP},
    {"ID_VIDEO_MUTE", ID_VIDEO_MUTE},
    {"ID_VIDEO_SEEK", ID_VIDEO_SEEK},
    {"ID_VIDEO_VOLUME", ID_VIDEO_VOLUME},
    {"ID_VIDEO_TRACK", ID_VIDEO_TRACK},
    {"ID_VIDEO_SUBS", ID_VIDEO_SUBS},
    {"ID_VIDEO_CLIP", ID_VIDEO_CLIP},

    {"ID_CL_INPUT", ID_CL_INPUT},
    {"ID_CL_DECODE", ID_CL_DECODE},
    {"ID_CL_OUTPUT", ID_CL_OUTPUT},
    {"ID_CL_SEARCH_BASE", ID_CL_SEARCH_BASE},
    {"ID_CL_SEARCH_FILE", ID_CL_SEARCH_FILE},
    {"ID_CL_CLOSE", ID_CL_CLOSE},
    {"ID_CL_RESOLVE", ID_CL_RESOLVE},
    {"ID_CL_OPEN_ICON", ID_CL_OPEN_ICON},
    {"ID_CL_OPEN_MODEL", ID_CL_OPEN_MODEL},

    {"ID_STATUS_LABEL", ID_STATUS_LABEL},
    {"ID_TOOLS_DATA_STATUS", ID_TOOLS_DATA_STATUS},
    {"ID_DATA_BADGE", ID_DATA_BADGE},
    {"ID_DS_LIST", ID_DS_LIST},
    {"ID_DS_FIX", ID_DS_FIX},
    {"ID_DS_KEYS", ID_DS_KEYS},
    {"ID_DS_REFRESH", ID_DS_REFRESH},
    {"ID_DS_CLOSE", ID_DS_CLOSE},
    {"ID_PROGRESS", ID_PROGRESS},

    {"ID_TOOLS_MAP_WINDOW", ID_TOOLS_MAP_WINDOW},
    {"ID_MW_WALK", ID_MW_WALK},
    {"ID_MW_FLY", ID_MW_FLY},
    {"ID_MW_TERRAIN", ID_MW_TERRAIN},
    {"ID_MW_PROPS", ID_MW_PROPS},
    {"ID_MW_COLLISION", ID_MW_COLLISION},
    {"ID_MW_WATER", ID_MW_WATER},
    {"ID_MW_RESET", ID_MW_RESET},
    {"ID_MW_WARNINGS", ID_MW_WARNINGS},
    {"ID_MW_SURFACE", ID_MW_SURFACE},
    {"ID_MW_STATUS", ID_MW_STATUS},
    {"ID_MW_WARN_EDIT", ID_MW_WARN_EDIT},
    {"ID_MW_MATERIALS", ID_MW_MATERIALS},
    {"ID_MW_MOTION", ID_MW_MOTION},
    {"ID_MW_WIND", ID_MW_WIND},
    {"ID_MW_FOLIAGE", ID_MW_FOLIAGE},
    {"ID_MW_FOLIAGE_COLLIDERS", ID_MW_FOLIAGE_COLLIDERS},
    {"ID_MW_FOLIAGE_ALL", ID_MW_FOLIAGE_ALL},
    {"ID_TOOLS_HOMESTEAD", ID_TOOLS_HOMESTEAD},
    {"ID_MW_HOMESTEAD", ID_MW_HOMESTEAD},
    {"ID_MW_HOMESTEAD_OPEN", ID_MW_HOMESTEAD_OPEN},
    {"ID_MW_HOMESTEAD_FRAME", ID_MW_HOMESTEAD_FRAME},
    {"ID_MW_HOMESTEAD_OFF", ID_MW_HOMESTEAD_OFF},
    {"ID_MW_HOMESTEAD_TEXT", ID_MW_HOMESTEAD_TEXT},
};

} // namespace

CM_TEST(control_ids, are_unique) {
    std::map<UINT_PTR, std::string> seen;
    for (const Id& id : kIds) {
        auto it = seen.find(id.value);
        if (it != seen.end()) {
            ::castlemist::test::fail(__FILE__, __LINE__,
                            std::string("id ") + std::to_string(id.value) + " is used by both " +
                                it->second + " and " + id.name);
        }
        seen[id.value] = id.name;
    }
    CHECK_EQ(seen.size(), sizeof(kIds) / sizeof(kIds[0]));
}

// File > Export World (Map)... took over Export glTF (Map)'s id (1017): it
// must be the only command answering to it, among the menu commands and the
// export ids that live outside the 1000-range.
CM_TEST(ui, export_world_menu_id_unique) {
    CHECK_EQ(ID_FILE_EXPORT_WORLD_MAP, static_cast<UINT_PTR>(1017));
    size_t hits = 0;
    for (const Id& id : kIds)
        if (id.value == ID_FILE_EXPORT_WORLD_MAP) ++hits;
    const UINT_PTR others[] = {ID_FILE_EXPORT_PRINT3D, ID_FILE_OPEN_LOOSE, ID_FILE_BUILD_INDEX, ID_FILE_UPDATE_INDEX, ID_VIEW_THEME_DARK, ID_VIEW_THEME_LIGHT,
                               ID_VIEW_THEME_CUSTOM, ID_VIEW_THEME_ACCENT, ID_TOOLS_CHARACTER,
                               ID_TOOLS_DOWNLOAD_NAMES, ID_TOOLS_DECODE_TOKEN, ID_TOOLS_DATA_STATUS,
                               ID_TOOLS_MAP_WINDOW, ID_FILE_EXPORT_VRCHAT_MODEL, ID_FILE_EXPORT_SKYBOX_MAP,
                               ID_FILE_EXPORT_SIMPLE_OBJ};
    for (UINT_PTR v : others)
        if (v == ID_FILE_EXPORT_WORLD_MAP) ++hits;
    for (const Id& id : kIds) CHECK_NE(id.value, ID_FILE_EXPORT_PRINT3D);
    CHECK_EQ(hits, static_cast<size_t>(1));
}

// Menu commands and child-control ids share one WM_COMMAND stream, so the two
// ranges must not overlap.
CM_TEST(control_ids, menu_and_control_ranges_do_not_overlap) {
    for (const Id& id : kIds) {
        bool is_menu = std::string(id.name).rfind("ID_FILE_", 0) == 0 ||
                       std::string(id.name).rfind("ID_TOOLS_", 0) == 0;
        if (is_menu) {
            CHECK(id.value >= 1000 && id.value < 2000);
        } else {
            CHECK(id.value >= 2000);
        }
    }
}

CM_TEST(timers, have_distinct_ids) {
    CHECK_NE(TIMER_AUDIO, TIMER_VIDEO);
}

// The two WM_APP messages carry different payload contracts; sharing a value
// would hand a ContentMap pointer to the extract-result handler.
CM_TEST(app_messages, are_distinct_and_above_wm_app) {
    CHECK(WM_APP_EXTRACT_DONE >= WM_APP);
    CHECK(WM_APP_CMAP_DONE >= WM_APP);
    CHECK_NE(WM_APP_EXTRACT_DONE, WM_APP_CMAP_DONE);
    const UINT mapwin[] = {WM_APP_MAPWIN_WORLD, WM_APP_MAPWIN_MODELS, WM_APP_MAPWIN_COLLISION};
    for (UINT m : mapwin) {
        CHECK(m > WM_APP_DATA_STATUS_DONE);   // above every message the main window uses
        CHECK(m != WM_APP + 10 && m != WM_APP + 12);   // look_dialog's own
    }
    CHECK_NE(WM_APP_MAPWIN_WORLD, WM_APP_MAPWIN_MODELS);
    CHECK_NE(WM_APP_MAPWIN_MODELS, WM_APP_MAPWIN_COLLISION);
    CHECK_NE(WM_APP_MAPWIN_WORLD, WM_APP_MAPWIN_COLLISION);
}

CM_TEST(layout_metrics, are_positive_and_self_consistent) {
    CHECK(kSplitterThickness > 0);
    CHECK(kMinPaneSize > kSplitterThickness);
    CHECK(kSearchBarHeight > 0);
    CHECK(kTabHeight > 0);
    CHECK(kToolbarHeight > 0);
    CHECK(kStatusBarHeight > 0);
    CHECK(kAudioSeekMax > 0);
    CHECK(kVideoSeekMax > 0);
}

// R45b L1: "Full atlas" stays inside the preview pane. A 1000 px window's default panes leave
// the preview 590 px wide (22% list, 18% info, two splitters), where the button used to start at
// x = 592, past the pane's edge, over the splitter and the info panel: it starts a second row.
CM_TEST(layout, full_atlas_button_wraps_on_a_narrow_preview) {
    const int client_w = 1000;
    const int list_w = static_cast<int>(client_w * 0.22), info_w = static_cast<int>(client_w * 0.18);
    const int pane_w = client_w - list_w - info_w - 2 * kSplitterThickness;
    CHECK_EQ(pane_w, 590);
    const ToolbarPlace narrow = full_atlas_button_place(pane_w);
    CHECK_EQ(narrow.row, 1);
    CHECK_EQ(narrow.x, kToolbarGap);
    CHECK(narrow.x + kFullAtlasButtonW <= pane_w);
    // Wide enough, it follows the channel buttons on the first row, inside the pane.
    const ToolbarPlace wide = full_atlas_button_place(900);
    CHECK_EQ(wide.row, 0);
    CHECK_EQ(wide.x, 592);
    // The edge: the button and its right-hand gap just fit, or wrap one pixel narrower.
    const int fits = 592 + kFullAtlasButtonW + kToolbarGap;
    CHECK_EQ(full_atlas_button_place(fits).row, 0);
    CHECK_EQ(full_atlas_button_place(fits - 1).row, 1);
    for (int w = 100; w <= 2000; ++w) {
        const ToolbarPlace at = full_atlas_button_place(w);
        CHECK(at.x + kFullAtlasButtonW <= w);
    }
    // A row's first control never wraps (it would wrap forever); anything after it does.
    CHECK_FALSE(toolbar_wraps(6, 500, 6, 100));
    CHECK(toolbar_wraps(7, 94, 6, 100));
    CHECK_FALSE(toolbar_wraps(7, 93, 6, 100));
}

// The whole still-image toolbar wraps by group: Zoom in .. Alpha (Alpha off = RGB, on =
// checkerboard composite), the RGB/R/G/B/A channel group (A = the alpha mask) and Full
// atlas. At any pane width no control passes the pane's right edge (unless the pane is
// narrower than that control alone, at the start of its row) and no two overlap.
CM_TEST(layout, image_toolbar_never_overlaps_at_any_width) {
    struct Box {
        int x, row, w;
    };
    for (const bool atlas : {false, true}) {
        // Wide: one row, where the controls always were.
        const ImageToolbarLayout wide = image_toolbar_layout(1200, atlas);
        CHECK_EQ(wide.rows, 1);
        for (int b = 0; b < 5; ++b) CHECK_EQ(wide.buttons[b].x, kToolbarGap + (kToolbarButtonW + kToolbarGap) * b);
        CHECK_EQ(wide.channels.x, kToolbarGap + (kToolbarButtonW + kToolbarGap) * 5 + kToolbarGap);
        if (atlas) CHECK_EQ(wide.full_atlas.x, 592);
        int last_rows = 0;
        for (int w = 60; w <= 2000; ++w) {
            const ImageToolbarLayout l = image_toolbar_layout(w, atlas);
            std::vector<Box> boxes;
            for (const ToolbarPlace& b : l.buttons) boxes.push_back({b.x, b.row, kToolbarButtonW});
            boxes.push_back({l.channels.x, l.channels.row, kChannelGroupW});
            if (atlas) boxes.push_back({l.full_atlas.x, l.full_atlas.row, kFullAtlasButtonW});
            int max_row = 0;
            for (size_t i = 0; i < boxes.size(); ++i) {
                const Box& a = boxes[i];
                max_row = std::max(max_row, a.row);
                CHECK(a.x >= kToolbarGap);
                if (a.x + a.w > w - kToolbarGap && a.x != kToolbarGap)
                    ::castlemist::test::fail(__FILE__, __LINE__, "control past the edge at width " + std::to_string(w));
                for (size_t j = i + 1; j < boxes.size(); ++j) {
                    const Box& b = boxes[j];
                    // Later controls come later: on a later row, or further right on the same one.
                    if (!(b.row > a.row || (b.row == a.row && b.x >= a.x + a.w + kToolbarGap)))
                        ::castlemist::test::fail(__FILE__, __LINE__, "controls overlap at width " + std::to_string(w));
                }
            }
            CHECK_EQ(l.rows, max_row + 1);
            if (w > 60) CHECK(l.rows <= last_rows);  // a wider pane never needs more rows
            last_rows = l.rows;
        }
        // The default 1000 px window's 590 px pane keeps one row without the atlas button.
        CHECK_EQ(image_toolbar_layout(590, false).rows, 1);
        CHECK_EQ(image_toolbar_layout(590, true).rows, 2);
    }
}

CM_TEST(theme, brushes_are_cached_per_colour) {
    HBRUSH a = theme_brush(kColBg);
    HBRUSH b = theme_brush(kColBg);
    HBRUSH c = theme_brush(kColPanel);
    CHECK(a != nullptr);
    CHECK(a == b);   // the cache must not leak a new brush per repaint
    CHECK(a != c);
}

CM_TEST(content_types, unknown_types_get_a_readable_placeholder) {
    CHECK_EQ(content_type_label(35), std::wstring(L"Item"));
    CHECK(content_type_label(9999).find(L"9999") != std::wstring::npos);
}

// The model LOD controls are off where they would change nothing on screen: both on the
// Game 1:1 surface, the LOD combo while "Side by side" draws every level.
CM_TEST(ui, lod_controls_only_where_they_act) {
    const LodControlState d3d = lod_control_state(false, false);
    CHECK(d3d.combo);
    CHECK(d3d.sideBySide);
    const LodControlState row = lod_control_state(false, true);
    CHECK_FALSE(row.combo);
    CHECK(row.sideBySide);   // so the row can be switched off again
    for (bool side : {false, true}) {
        const LodControlState game = lod_control_state(true, side);
        CHECK_FALSE(game.combo);
        CHECK_FALSE(game.sideBySide);
    }
    // A model whose row would show nothing new (one level, or all levels the same) greys the
    // button out -- unless the row is up, so it can still be switched off.
    CHECK_FALSE(lod_control_state(false, false, false).sideBySide);
    CHECK(lod_control_state(false, false, false).combo);
    CHECK(lod_control_state(false, true, false).sideBySide);
    CHECK_FALSE(lod_control_state(true, true, false).sideBySide);
}

// Game 1:1 says why it is greyed out, and says nothing where it works.
CM_TEST(ui, game_view_says_why_it_is_off) {
    CHECK(game_view_reason(true, true, "").empty());
    CHECK(game_view_reason(false, true, "").find(L"no mesh") != std::wstring::npos);
    CHECK(game_view_reason(true, false, "").find(L"not one file") != std::wstring::npos);
    // set_model's own words are turned into plain ones.
    CHECK(game_view_reason(true, true, "no drawable geosets (all 1 skipped)").find(L"game shaders") != std::wstring::npos);
    CHECK(game_view_reason(true, true, "out of uniform handles at geoset 2").find(L"too big") != std::wstring::npos);
    CHECK(game_view_reason(true, true, "something new").find(L"did not load") != std::wstring::npos);
}

// The cutoff slider's note: the value, whose it is, or a short reason for being greyed out.
CM_TEST(ui, cutoff_slider_says_its_value_or_why_it_is_off) {
    using S = castlemist::render::CutoffState;
    CHECK(cutoff_note(true, S::Ok, 0.25f, true) == L"0.25 (own)");
    CHECK(cutoff_note(true, S::Ok, 0.6f, false) == L"0.60");
    CHECK(cutoff_note(false, S::Ok, 0.25f, true) == L"Shader view only");
    CHECK(cutoff_note(true, S::NoCutout, 0.25f, true) == L"Nothing here uses cutout");
    CHECK(cutoff_note(true, S::Fixed, 0.25f, true) == L"This cutout can't be moved");
    CHECK(cutoff_note(true, S::NoShaders, 0.25f, true) == L"No game shader to change");
}

// The status line that names the side-by-side copies: left to right with their triangles, a
// repeated level named as such, and why a row shows nothing new.
CM_TEST(ui, lod_row_status_names_the_copies) {
    const std::wstring row = lod_row_status({{L"LOD 0", 412000, false}, {L"LOD 1", 397546, false},
                                             {L"LOD 2", 397546, true}, {L"Far stand-in", 812, false}});
    CHECK(row.find(L"left to right") != std::wstring::npos);
    const size_t a = row.find(L"LOD 0 (412000 tris)"), b = row.find(L"LOD 1 (397546 tris)"),
                 c = row.find(L"LOD 2 (same as LOD 1)"), d = row.find(L"Far stand-in (812 tris)");
    CHECK(a != std::wstring::npos);
    CHECK(b != std::wstring::npos);
    CHECK(c != std::wstring::npos);
    CHECK(d != std::wstring::npos);
    CHECK(a < b);
    CHECK(b < c);
    CHECK(c < d);
    const std::wstring same = lod_row_status({{L"LOD 0", 10, false}, {L"LOD 1", 10, true}, {L"LOD 2", 10, true}});
    CHECK(same.find(L"All 3 LOD levels") != std::wstring::npos);
    CHECK(same.find(L"identical") != std::wstring::npos);
    CHECK(lod_row_status({{L"LOD 0", 10, false}}).find(L"two LOD levels or more") != std::wstring::npos);
    CHECK(lod_row_status({}).find(L"two LOD levels or more") != std::wstring::npos);
}

// Switching side by side off clears its row summary from the status bar -- the copies it names
// are gone -- but leaves any other text there alone.
CM_TEST(ui, side_by_side_off_clears_its_status) {
    const std::vector<LodRowLevel> levels = {{L"LOD 0", 12, false}, {L"LOD 1", 6, false}};
    const std::wstring row = lod_side_by_side_status(true, L"Ready", levels);
    CHECK(row == lod_row_status(levels));
    CHECK(lod_side_by_side_status(false, row, levels).empty());
    CHECK(lod_side_by_side_status(false, L"Opened file id 5 (base id 6).", levels) == L"Opened file id 5 (base id 6).");
    // The summary of another model's row (the levels have changed since) is still its text.
    CHECK(lod_side_by_side_status(false, row, {{L"LOD 0", 3, false}, {L"LOD 1", 1, false}}).empty());
    // The why-not text of a model whose levels are all the same is not the row's.
    const std::wstring same = lod_row_status({{L"LOD 0", 3, false}, {L"LOD 1", 3, true}});
    CHECK(lod_side_by_side_status(false, same, levels) == same);
}

// Review R46b L3: below the width the whole audio row needs, the secondary controls go (time,
// then seek, then Stop, then the selector) instead of running past the pane. At a956e3e a
// 400 px pane put the time readout's right edge at 446 px.
CM_TEST(ui, audio_row_fits_the_pane) {
    for (bool multi : {false, true}) {
        for (bool voices : {false, true}) {
            if (voices && !multi) continue;
            AudioRowLayout prev = audio_row_layout(1600, multi, voices);
            for (int w = 1600; w >= kMinPaneSize; --w) {
                const AudioRowLayout r = audio_row_layout(w, multi, voices);
                const AudioRowSlot slots[] = {r.play, r.stop, r.combo, r.seek, r.time};
                CHECK(r.play.shown());
                int edge = 0;
                for (const AudioRowSlot& s : slots) {
                    if (!s.shown()) continue;
                    CHECK(s.x >= edge + 6);   // in order, 6 px apart, none overlapping
                    edge = s.x + s.w;
                }
                if (w >= 6 + 70 + 6) CHECK(edge <= w - 6);
                if (!multi) CHECK_FALSE(r.combo.shown());
                if (r.combo.shown()) CHECK(r.combo.w >= 60);
                if (r.seek.shown()) CHECK(r.seek.w >= 80);
                // Narrowing never brings a control back.
                const AudioRowSlot was[] = {prev.stop, prev.combo, prev.seek, prev.time};
                const AudioRowSlot now[] = {r.stop, r.combo, r.seek, r.time};
                for (int i = 0; i < 4; ++i) CHECK(was[i].shown() || !now[i].shown());
                // The drop order: time, then seek, then Stop, then the selector.
                if (r.seek.shown()) CHECK(r.stop.shown() && r.combo.shown() == multi);
                if (r.time.shown()) CHECK(r.seek.shown());
                if (r.stop.shown() && multi) CHECK(r.combo.shown());
                prev = r;
            }
        }
    }
    // The review's widths: 550 px keeps the whole row; 400 px drops the time readout; a
    // content-mode pane of 254 px keeps Play, Stop and the selector.
    const AudioRowLayout w550 = audio_row_layout(550, true, true);
    CHECK(w550.time.shown());
    CHECK_EQ(w550.time.x + w550.time.w, 544);
    const AudioRowLayout w400 = audio_row_layout(400, true, true);
    CHECK_FALSE(w400.time.shown());
    CHECK(w400.seek.shown());
    CHECK(w400.seek.x + w400.seek.w <= 394);
    const AudioRowLayout w254 = audio_row_layout(254, true, true);
    CHECK(w254.stop.shown());
    CHECK(w254.combo.shown());
    CHECK_FALSE(w254.seek.shown());
    // Wide: the selector takes what it wants and the seek bar the rest.
    const AudioRowLayout wide = audio_row_layout(1000, true, true);
    CHECK_EQ(wide.combo.w, 250);
    CHECK_EQ(wide.time.x + wide.time.w, 994);
    CHECK_EQ(audio_row_layout(1000, false, false).combo.w, 0);
}

// layout_children places every child through move_child_if_changed: a relayout that changes
// nothing (a selection of the same entry type, a splitter step that rounds to the same pixel)
// moves, and so repaints, nothing (UI2 audit F6). A combo box's height is its open list's, so
// only its position and width are compared.
CM_TEST(layout, children_already_in_place_are_not_moved) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"cm_test_layout_place";
    RegisterClassW(&wc);   // fails harmlessly when already registered
    HWND parent = CreateWindowExW(0, wc.lpszClassName, L"", WS_POPUP | WS_CLIPCHILDREN, 100, 100, 600, 400, nullptr,
                                  nullptr, wc.hInstance, nullptr);
    if (parent == nullptr) SKIP_NO_DEVICE("no window");
    HWND label = CreateWindowExW(0, L"STATIC", L"", WS_CHILD, 0, 0, 0, 0, parent, nullptr, wc.hInstance, nullptr);
    HWND combo = CreateWindowExW(0, WC_COMBOBOXW, L"", WS_CHILD | CBS_DROPDOWNLIST, 0, 0, 0, 0, parent, nullptr,
                                 wc.hInstance, nullptr);
    CHECK(label != nullptr);
    CHECK(combo != nullptr);
    CHECK(move_child_if_changed(label, 10, 20, 120, 22));
    CHECK_FALSE(move_child_if_changed(label, 10, 20, 120, 22));
    CHECK(move_child_if_changed(label, 11, 20, 120, 22));
    CHECK(move_child_if_changed(label, 11, 20, 120, 23));
    RECT r;
    GetWindowRect(label, &r);
    MapWindowPoints(HWND_DESKTOP, parent, reinterpret_cast<POINT*>(&r), 2);
    CHECK_EQ(r.left, 11L);
    CHECK_EQ(r.top, 20L);
    CHECK_EQ(r.right - r.left, 120L);
    CHECK_EQ(r.bottom - r.top, 23L);
    CHECK(move_child_if_changed(combo, 6, 60, 150, 200));
    CHECK_FALSE(move_child_if_changed(combo, 6, 60, 150, 200));   // its window is not 200 high
    CHECK(move_child_if_changed(combo, 6, 60, 151, 200));
    CHECK_FALSE(move_child_if_changed(nullptr, 0, 0, 1, 1));
    DestroyWindow(parent);
}
