/// @file
/// @brief The popups the browser shell draws itself (src/shell/ui/popups.slint):
///        Texture Gallery, Materials, Dyes, UV map, the atlas bake's material
///        selection, the skybox export preview and the token decoder.
/// @ingroup ui
///
/// Each classic popup keeps its code and its state. In the shell its window is
/// still created but never shown: it is the *model*. The shell's own window reads
/// the model's controls (text, check, selection, slider position) and sends each
/// click back to the control it stands for, exactly as the viewer chrome does
/// (castlemist/ui/shell_controls.h). What a classic popup paints itself (the
/// gallery's thumbnails, the dye swatches, the UV plot, the sky preview) is offered
/// here as plain data. The Materials window is Dear ImGui and has no controls to
/// read, so its model is a view-model over the same session (MaterialsView).
///
/// The two modal popups (bake select, sky preview) ran a message loop of their
/// own. A nested loop stops Slint's timers, so in the shell what followed them is
/// a continuation that runs when the popup is answered.
///
/// With no host registered (the classic window, or a build without the shell)
/// nothing here changes anything: every popup is the window it always was.
///
/// Every function runs on the UI thread.

#pragma once

#include <windows.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace castlemist::ui::shell {

enum class Popup : int { TokenDecoder, BakeSelect, SkyPreview, UvMap, Dyes, Gallery, Materials, Count };
inline constexpr int kPopupCount = static_cast<int>(Popup::Count);
/// "token-decoder", "bake-select", ...: for logs and the screenshot tour.
const char* popup_name(Popup p);

// ------------------------------------------------------------------- host --

/// What the shell registers to draw the popups. Both are called from classic code
/// (a window procedure): the shell acts on them from its own loop.
struct PopupHost {
    std::function<void(Popup)> present;    ///< show the popup's window, or raise it
    std::function<void(Popup)> dismissed;  ///< its model is gone: hide the window
    /// A message of the application that asks nothing (MessageBoxW with only OK):
    /// @p type is MessageBoxW's, for the icon.
    std::function<void(const std::wstring& text, const std::wstring& caption, unsigned type)> notice;
    /// A yes/no question (popup_ask): the notice's window with @p yes and @p no for its
    /// buttons; @p answer gets true for yes, false for no. A close calls @p closed when it is
    /// set, else @p answer with false. Unset: a message box.
    std::function<void(const std::wstring& text, const std::wstring& caption, const std::wstring& yes,
                       const std::wstring& no, std::function<void(bool)> answer, std::function<void()> closed)>
        ask;
};
/// One host; an empty one (no present) clears it.
void set_popup_host(PopupHost host);
bool popup_hosted();
/// True while @p p is open in the shell (its model exists).
bool popup_open(Popup p);
/// The classic window that is @p p's model, or null (Materials has none).
HWND popup_model(Popup p);
/// The model's title ("Skybox below the horizon - preview: Day").
std::wstring popup_caption(Popup p);
/// The shell's window for @p p: what a folder or file picker opened from it belongs to.
void set_popup_window(Popup p, HWND window);
/// Closes @p p as its title bar's close button does (bake select: Cancel).
void popup_close(Popup p);

// ------------------------------------------------- the models' controls --

/// A control of a model, by key: its dialog id when it has one, else -n for the
/// n-th child without an id (the labels), in the order the classic code creates them.
struct PopupControlState {
    bool exists = false;
    bool shown = false;
    bool enabled = false;
    bool checked = false;             ///< check boxes and radio buttons
    int value = 0;                    ///< combo: the selected index; track bar: the position
    int max = 0;                      ///< combo: the item count; track bar: the top of its range
    std::wstring text;                ///< the caption, an edit's text, a combo's selected item
    std::vector<std::wstring> items;  ///< combo: every item (with_items only)
};
PopupControlState popup_control(Popup p, int key, bool with_items = false);
/// A click: a check box toggles, a radio button checks its group, and the model
/// gets BN_CLICKED.
void popup_click(Popup p, int key);
/// Types @p text into an edit (the model gets EN_CHANGE, as from the keyboard).
void popup_set_text(Popup p, int key, const std::wstring& text);
/// Picks item @p index of a combo box (CBN_SELCHANGE follows).
void popup_set_choice(Popup p, int key, int index);
/// Moves a track bar to @p value (WM_HSCROLL follows).
void popup_set_slider(Popup p, int key, int value);

/// One control of a classic popup and the element of popups.slint that stands for it.
struct PopupControl {
    int key;
    const char* classic;   ///< its caption in the classic window, or what it is
    const char* element;   ///< the element's name in src/shell/ui/*.slint, or null
    const char* why_none;  ///< for null: why it needs no element of its own
};
/// Every control of @p p's classic window. tests/test_ui_shell_popups.cpp creates
/// each window hidden and checks its children against this, both ways.
const std::vector<PopupControl>& popup_controls(Popup p);

/// The keys (the classic files check them against their own ids).
namespace td_ctl {
inline constexpr int kShaderLabel = -1, kShaderIn = 2120, kShaderDecode = 2121, kShaderEncode = 2122;
inline constexpr int kBoneLabel = -2, kBoneIn = 2123, kBoneEncode = 2124;
inline constexpr int kFidLabel = -3, kFidIn = 2125, kFidDecode = 2126;
inline constexpr int kLogLabel = -4, kOutput = 2127, kClose = 2128;
} // namespace td_ctl
namespace bs_ctl {
inline constexpr int kNote = -1, kList = 2139, kAll = 2140, kNone = 2141, kOk = 2142, kCancel = 2143;
inline constexpr int kLightLabel = -2, kLightNone = 2144, kLightGame = 2145;
} // namespace bs_ctl
namespace sp_ctl {
inline constexpr int kNote = -1, kBlack = 2400, kWhite = 2401, kSkirt = 2402;
inline constexpr int kFadeLabel = -2, kFade = 2403, kExport = 2404, kCancel = 2405;
} // namespace sp_ctl
namespace uv_ctl {
inline constexpr int kTitle = -1, kClose = 2138;
} // namespace uv_ctl
namespace dy_ctl {
/// Channel i (0..3): its caption is -(2i+1), its dye's name -(2i+2).
inline constexpr int kSwatch0 = 2400, kMat0 = 2410, kFindLabel = -9, kSearch = 2420, kGrid = 2421, kReset = 2422;
inline constexpr int kStatus = -10;
} // namespace dy_ctl
namespace tg_ctl {
inline constexpr int kKindsLabel = -1, kKind0 = 2500, kSideLabel = -2, kMin = 2504, kToLabel = -3, kMax = 2505;
inline constexpr int kIcons = 2506, kAlpha = 2507, kIdsLabel = -4, kSearch = 2508, kSize = 2509;
inline constexpr int kExport = 2510, kCopy = 2511, kGrid = 2512, kStatus = -5;
} // namespace tg_ctl

// ---------------------------------------- what the classic popups paint --

/// An RGBA8 picture, rows top-down.
struct PopupImage {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
};

// Bake select: the checked list.
struct BakeRow {
    std::wstring material, submeshes, textures;
    bool checked = false;
};
std::vector<BakeRow> bake_rows();
void bake_set_checked(int row, bool on);

// Sky preview: the composed equirect with its horizon line; the stamp changes
// with every recompose.
PopupImage sky_preview_image();
uint64_t sky_preview_stamp();

// UV map: the plot at @p width x @p height pixels; the stamp changes when the
// model or the submesh on show does.
PopupImage uv_map_image(int width, int height);
uint64_t uv_map_stamp();

// Dyes.
struct DyeChannel {
    bool has = false;      ///< the piece on screen has this channel
    bool picked = false;   ///< the channel a grid click dyes
    bool swatch = false;   ///< rgb is its colour (else: no dye to show)
    uint32_t rgb = 0;      ///< 0xRRGGBB
};
struct DyeCell {
    uint32_t id = 0;
    uint32_t rgb = 0;
    bool current = false;  ///< the picked channel's dye
};
struct DyeState {
    std::array<DyeChannel, 4> channels;
    std::vector<DyeCell> cells;   ///< the dyes the search leaves, in grid order
    std::wstring empty_note;      ///< what the grid says when it has no cell
    int columns = 24;
};
DyeState dye_state();
/// Changes whenever the grid or a swatch would repaint.
uint64_t dye_stamp();
/// A click on cell @p i dyes the picked channel; the pointer over it names the dye.
void dye_cell_click(int i);
void dye_cell_hover(int i);

// Texture Gallery: the filtered list, by position.
struct GalleryCell {
    uint32_t base_id = 0;
    std::wstring size;     ///< "512x256", empty until the header is read
    std::wstring format;   ///< "DXT5", "BC7 (partial)"
    bool selected = false;
    bool anchor = false;   ///< where Shift extends from
    int thumb = 0;         ///< 0 not decoded yet, 1 ready, 2 over 256 MiB, 3 damaged, 4 no preview
    int width = 0, height = 0;
    const uint8_t* bgra = nullptr;  ///< thumb 1: its pixels, valid until the next gallery call
};
size_t gallery_count();
GalleryCell gallery_cell(size_t pos);
/// Changes when the list does (a filter, headers arriving).
uint64_t gallery_list_stamp();
/// Changes when a thumbnail arrives or the selection changes.
uint64_t gallery_cell_stamp();
/// The cells on show: their thumbnails are decoded first, then a page either side.
void gallery_want(size_t first, size_t count);
void gallery_click(size_t pos, bool ctrl, bool shift);
enum class GalleryKey { SelectAll, CopyIds, Export, ClearSelection };
void gallery_key(GalleryKey k);
/// What the grid says while it is empty.
std::wstring gallery_empty_note();
/// The position of the first entry at or after the one at @p pos before the last
/// list change (the view stays on its entries when the list changes).
size_t gallery_kept_position(uint32_t base_id);

} // namespace castlemist::ui::shell
