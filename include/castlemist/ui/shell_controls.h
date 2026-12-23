/// @file
/// @brief The viewer controls the browser shell draws in place of the classic ones,
///        and the info inspector's data.
/// @ingroup ui
///
/// In the shell the embedded classic window is *bare* (set_bare): its viewer
/// toolbars and its info pane get no room, and only the viewer surface (the model's
/// or the image's D3D11 view, the text pane, ...) fills the preview. Every classic
/// viewer control still exists, zero-sized, and keeps the show/hide logic it always
/// had, so whether it applies to the entry on show is read off it. The shell draws
/// one control of its own for each (Control) and drives the classic control
/// exactly as a click would: a push-like check box toggles its check and its parent
/// gets BN_CLICKED, a combo box gets CB_SETCURSEL and CBN_SELCHANGE, a track bar
/// gets TBM_SETPOS and WM_HSCROLL. So every function behaves as in the classic
/// window, by construction.
///
/// classic_controls() lists every control of the classic viewer toolbars with the
/// shell control that stands for it; the bare layout hides exactly these, and
/// tests/test_ui_shell.cpp checks that each one maps to a shell control.

#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ui {
struct AppState;
}

namespace castlemist::ui::shell {

/// The shell's viewer controls. The order is the shell's: src/shell/ui/viewer.slint
/// (global Ctl) numbers them the same way, and shell_app.cpp checks it at start.
enum class Control : int {
    // Model: display mode and view
    ModeFull, ModePlain, ModeWire, ModeShader, ModeGame, ViewReset, Grid, Skeleton,
    // Model: animation strip
    AnimClip, AnimPlay, AnimSeek, AnimTime,
    // Model: submeshes and LOD
    Submesh, Lod, LodSideBySide,
    // Model: textures and materials
    TexFullRes, TexReduced, UvMap, TexturesPanel, Materials, Effects, Cloth, ArmorDyes,
    // Model: lighting
    LightPrepass, LightIntensity, LightAngle,
    // Model: rig
    LightGw2Rig, LightFollow,
    // Model: transform
    GizmoMove, GizmoRotate, GizmoScale, TransformReset, TransformReadout,
    // Image
    ImgZoomIn, ImgZoomOut, ImgRotate, ImgFit, ImgAlpha, ImgRgb, ImgR, ImgG, ImgB, ImgA, ImgFullAtlas,
    // Audio
    AudioPlay, AudioStop, AudioSound, AudioSeek, AudioTime,
    // Video
    VideoPlay, VideoStop, VideoLoop, VideoMute, VideoSubs, VideoTrack, VideoClip, VideoSeek, VideoVolume, VideoTime,
    // Model: the colour-by debug view (appended, so no other control's number moves)
    ColorBy,
    // Model: the Shader view's alpha cutoff (appended likewise)
    AlphaCutoff, AlphaCutoffReset,
    // Model: the turn of the game's light, Game 1:1 and Shader (appended likewise)
    RigTurn, RigHeight, RigReset,
    Count,
    None = -1  ///< classic_controls(): a decoration with no function of its own
};
inline constexpr int kControlCount = static_cast<int>(Control::Count);

enum class ControlKind : int { Button, Toggle, Choice, Slider, Label };

/// One control of the classic viewer toolbars.
struct ClassicControl {
    HWND (*get)(const AppState&);  ///< the control's window
    const char* classic;           ///< what the classic window labels it ("Full-res tex", "pose list")
    Control shell;                 ///< the shell control that stands for it, or None
    const char* why_none;          ///< for None: why it needs no control of its own
};

/// Every control of the classic model, image, audio and video toolbars (and the
/// model's transform readout). The map-scene controls (GW2_SCENE, a headless
/// hook that always opens the classic window) are not in the shell's path.
const std::vector<ClassicControl>& classic_controls();

/// The shell's name for @p c ("Full", "Clip", "Light intensity").
const char* control_label(Control c);
ControlKind control_kind(Control c);

/// What the shell shows for one control, read off the classic control.
struct ControlState {
    bool applies = false;   ///< the classic layout shows it for the entry on show
    bool enabled = false;
    bool checked = false;   ///< toggles; the display-mode buttons: the current mode
    int value = 0;          ///< choice: the selected index (-1: none); slider: the position
    int max = 0;            ///< slider: the top of its range
    /// Labels; choice: the selected item; the subtitles switch: why it is off; a greyed-out
    /// Game 1:1: why; the cutoff slider: its value, or why it is greyed out; the light turn and height: degrees.
    std::wstring text;
    std::vector<std::wstring> items;  ///< choice: every item (with_items only)
};
/// @p with_items: a choice's every item too (a menu opens); otherwise only the
/// selected one, which is cheap enough to read every few frames.
ControlState control_state(Control c, bool with_items = false);
/// Buttons and toggles: what one click on the classic control does.
void control_click(Control c);
/// Choices: picks item @p value. Sliders: moves to @p value; @p final is false
/// while the thumb is dragged and true when it is let go.
void control_set(Control c, int value, bool final);

/// The classic window with no toolbars and no info pane (shell); off restores
/// the embedded layout of phase 1.
void set_bare(bool on);
bool bare();

/// The classic info pane's text, as it shows it now.
std::wstring info_text();
/// The classic text surface's text (a map's world summary, a text entry, ...).
std::wstring preview_text();

/// One row of the model view's colour-by legend (render::color_by_legend).
struct ColorLegendRow {
    uint8_t r = 0, g = 0, b = 0;
    bool swatch = true;   ///< false for the closing "N more" line, or "colouring unavailable"
    std::wstring text;    ///< "mesh 0 (mat1, 2080 tris)", "material 1 - meshes 0, 2", "island 4 - mesh 1, 96 tris"
};
/// The colour-by legend for what the model view draws now, every copy of the LOD row
/// included (render::color_by_legend: at most 64 rows and a "N more" line); empty while
/// it shows shading, and on the Game 1:1 surface.
std::vector<ColorLegendRow> color_legend();
/// Changes whenever color_legend() may have (a mode, model, LOD level or LOD row change,
/// or the Game 1:1 surface coming or going).
uint64_t color_legend_generation();

/// The info inspector: the info pane's text in sections of key/value rows.
struct InfoRow {
    std::wstring key;    ///< empty for a line that is not "key: value"
    std::wstring value;
    uint32_t file = 0;   ///< a sound script's file id the row can open ("Sound script: file 29155, ..."); 0 none
};
struct InfoSection {
    std::wstring title;  ///< "Archive", "Entry", "Index", or the format's own ("Model", "Texture metadata")
    std::vector<InfoRow> rows;
};
/// Splits @p text at its "=== Title ===" and "--- Title ---" headings, and each
/// line at its first ": " when what comes before reads as a key. "Selected Entry"
/// becomes "Entry" and "Index (...)" becomes "Index". Empty sections are dropped.
std::vector<InfoSection> parse_info(const std::wstring& text);

/// A map entry's figures for the shell's map card, read off the world_summary
/// JSON in its preview text (preview_text): models, props, terrain chunks, water,
/// and so on. Empty when the text holds no summary (no template loaded, ...).
struct StatTile {
    std::wstring label;
    std::wstring value;
};
std::vector<StatTile> map_tiles(const std::wstring& preview);

} // namespace castlemist::ui::shell
