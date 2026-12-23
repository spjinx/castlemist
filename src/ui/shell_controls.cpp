/// @file
/// @brief The shell's viewer controls, driven through the classic ones, and the
///        info inspector's parser (castlemist/ui/shell_controls.h).

#include "castlemist/ui/shell_controls.h"

#include "detail/app_state.h"
#include "detail/thin_scroll.h"

#include <commctrl.h>

#include "castlemist/core/text.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace castlemist::ui::shell {
namespace {

using C = Control;

#define CM_CTL(field) [](const AppState& a) { return a.field; }

const std::vector<ClassicControl> kClassic = {
    // Model: display mode and view
    {CM_CTL(hwnd_mode_full), "Full", C::ModeFull, nullptr},
    {CM_CTL(hwnd_mode_plain), "Plain", C::ModePlain, nullptr},
    {CM_CTL(hwnd_mode_wire), "Wireframe", C::ModeWire, nullptr},
    {CM_CTL(hwnd_mode_shader), "Shader", C::ModeShader, nullptr},
    {CM_CTL(hwnd_mode_gw2bgfx), "Game 1:1", C::ModeGame, nullptr},
    {CM_CTL(hwnd_model_reset), "Reset", C::ViewReset, nullptr},
    {CM_CTL(hwnd_gizmo_grid), "Grid", C::Grid, nullptr},
    {CM_CTL(hwnd_skel_toggle), "Skeleton", C::Skeleton, nullptr},
    // Model: animation
    {CM_CTL(hwnd_anim_combo), "pose list (Bind pose (rest), clips)", C::AnimClip, nullptr},
    {CM_CTL(hwnd_anim_play), "Play", C::AnimPlay, nullptr},
    {CM_CTL(hwnd_anim_seek), "scrub bar", C::AnimSeek, nullptr},
    {CM_CTL(hwnd_anim_time), "time (0.00 / 0.00 s)", C::AnimTime, nullptr},
    // Model: submeshes and LOD
    {CM_CTL(hwnd_submesh_combo), "submesh list (All submeshes)", C::Submesh, nullptr},
    {CM_CTL(hwnd_lod_combo), "LOD list", C::Lod, nullptr},
    {CM_CTL(hwnd_lod_side), "Side by side", C::LodSideBySide, nullptr},
    {CM_CTL(hwnd_color_by), "colour-by list (Colour: shading, by submesh, material, UV island, normals)", C::ColorBy, nullptr},
    {CM_CTL(hwnd_alpha_cutoff), "alpha cutoff slider", C::AlphaCutoff, nullptr},
    {CM_CTL(hwnd_alpha_cutoff_reset), "Own cutoff", C::AlphaCutoffReset, nullptr},
    // Model: textures and materials
    {CM_CTL(hwnd_tex_fullres), "Full-res tex", C::TexFullRes, nullptr},
    {CM_CTL(hwnd_tex_reduced), "Reduced tex", C::TexReduced, nullptr},
    {CM_CTL(hwnd_uv_map_btn), "UV Map", C::UvMap, nullptr},
    {CM_CTL(hwnd_tex_panel), "Textures", C::TexturesPanel, nullptr},
    {CM_CTL(hwnd_materials), "Materials", C::Materials, nullptr},
    {CM_CTL(hwnd_effects_toggle), "Effects", C::Effects, nullptr},
    {CM_CTL(hwnd_cloth_toggle), "Cloth", C::Cloth, nullptr},
    {CM_CTL(hwnd_armor_dyes), "Dyes", C::ArmorDyes, nullptr},
    // Model: lighting and rig
    {CM_CTL(hwnd_light_toggle), "Light", C::LightPrepass, nullptr},
    {CM_CTL(hwnd_light_label), "Light (label)", C::None, "the light slider's caption; the shell labels its slider itself"},
    {CM_CTL(hwnd_light_slider), "light slider", C::LightIntensity, nullptr},
    {CM_CTL(hwnd_light_gw2rig), "GW2 rig", C::LightGw2Rig, nullptr},
    {CM_CTL(hwnd_light_follow), "Follow cam", C::LightFollow, nullptr},
    {CM_CTL(hwnd_light_angle), "headlight angle slider", C::LightAngle, nullptr},
    {CM_CTL(hwnd_rig_turn), "light turn slider", C::RigTurn, nullptr},
    {CM_CTL(hwnd_rig_height), "light height slider", C::RigHeight, nullptr},
    {CM_CTL(hwnd_rig_reset), "Game light", C::RigReset, nullptr},
    // Model: transform
    {CM_CTL(hwnd_gizmo_move), "Move", C::GizmoMove, nullptr},
    {CM_CTL(hwnd_gizmo_rotate), "Rotate", C::GizmoRotate, nullptr},
    {CM_CTL(hwnd_gizmo_scale), "Scale", C::GizmoScale, nullptr},
    {CM_CTL(hwnd_gizmo_reset), "Reset XF", C::TransformReset, nullptr},
    {CM_CTL(hwnd_gizmo_readout), "Move/Loc/Rot/Scale readout", C::TransformReadout, nullptr},
    // Image
    {CM_CTL(hwnd_zoom_in), "Zoom In", C::ImgZoomIn, nullptr},
    {CM_CTL(hwnd_zoom_out), "Zoom Out", C::ImgZoomOut, nullptr},
    {CM_CTL(hwnd_rotate), "Rotate", C::ImgRotate, nullptr},
    {CM_CTL(hwnd_fit), "Fit", C::ImgFit, nullptr},
    {CM_CTL(hwnd_alpha), "Alpha", C::ImgAlpha, nullptr},
    {CM_CTL(hwnd_channel[0]), "RGB", C::ImgRgb, nullptr},
    {CM_CTL(hwnd_channel[1]), "R", C::ImgR, nullptr},
    {CM_CTL(hwnd_channel[2]), "G", C::ImgG, nullptr},
    {CM_CTL(hwnd_channel[3]), "B", C::ImgB, nullptr},
    {CM_CTL(hwnd_channel[4]), "A", C::ImgA, nullptr},
    {CM_CTL(hwnd_pimg_full), "Full atlas", C::ImgFullAtlas, nullptr},
    // Audio
    {CM_CTL(hwnd_audio_play), "Play", C::AudioPlay, nullptr},
    {CM_CTL(hwnd_audio_stop), "Stop", C::AudioStop, nullptr},
    {CM_CTL(hwnd_audio_combo), "sound list", C::AudioSound, nullptr},
    {CM_CTL(hwnd_audio_seek), "seek bar", C::AudioSeek, nullptr},
    {CM_CTL(hwnd_audio_time), "time (m:ss / m:ss)", C::AudioTime, nullptr},
    // Video
    {CM_CTL(hwnd_video_play), "Play", C::VideoPlay, nullptr},
    {CM_CTL(hwnd_video_stop), "Stop", C::VideoStop, nullptr},
    {CM_CTL(hwnd_video_loop), "Loop", C::VideoLoop, nullptr},
    {CM_CTL(hwnd_video_mute), "Mute", C::VideoMute, nullptr},
    {CM_CTL(hwnd_video_subs), "Subs", C::VideoSubs, nullptr},
    {CM_CTL(hwnd_video_track), "audio track list", C::VideoTrack, nullptr},
    {CM_CTL(hwnd_video_clip), "clip list", C::VideoClip, nullptr},
    {CM_CTL(hwnd_video_seek), "seek bar", C::VideoSeek, nullptr},
    {CM_CTL(hwnd_video_volume), "volume", C::VideoVolume, nullptr},
    {CM_CTL(hwnd_video_time), "time", C::VideoTime, nullptr},
};

#undef CM_CTL

struct Meta {
    const char* label;
    ControlKind kind;
};
// In Control order.
const Meta kMeta[kControlCount] = {
    {"Full", ControlKind::Toggle},           {"Plain", ControlKind::Toggle},
    {"Wireframe", ControlKind::Toggle},      {"Shader", ControlKind::Toggle},
    {"Game 1:1", ControlKind::Toggle},       {"Reset view", ControlKind::Button},
    {"Grid", ControlKind::Toggle},           {"Skeleton", ControlKind::Toggle},
    {"Clip", ControlKind::Choice},           {"Play", ControlKind::Toggle},
    {"Playhead", ControlKind::Slider},       {"Time", ControlKind::Label},
    {"Submesh", ControlKind::Choice},        {"LOD", ControlKind::Choice},
    {"Side by side", ControlKind::Toggle},   {"Full-resolution textures", ControlKind::Toggle},
    {"Reduced textures", ControlKind::Toggle}, {"UV map", ControlKind::Button},
    {"Texture list", ControlKind::Toggle},   {"Materials", ControlKind::Button},
    {"Effects", ControlKind::Toggle},        {"Cloth", ControlKind::Toggle},
    {"Dyes", ControlKind::Button},           {"Light pre-pass", ControlKind::Toggle},
    {"Intensity", ControlKind::Slider},      {"Headlight angle", ControlKind::Slider},
    {"GW2 rig", ControlKind::Toggle},        {"Follow camera", ControlKind::Toggle},
    {"Move", ControlKind::Toggle},           {"Rotate", ControlKind::Toggle},
    {"Scale", ControlKind::Toggle},          {"Reset transform", ControlKind::Button},
    {"Transform", ControlKind::Label},       {"Zoom in", ControlKind::Button},
    {"Zoom out", ControlKind::Button},       {"Rotate", ControlKind::Button},
    {"Fit", ControlKind::Button},            {"Alpha", ControlKind::Toggle},
    {"RGB", ControlKind::Toggle},            {"R", ControlKind::Toggle},
    {"G", ControlKind::Toggle},              {"B", ControlKind::Toggle},
    {"A", ControlKind::Toggle},              {"Full atlas", ControlKind::Toggle},
    {"Play", ControlKind::Button},           {"Stop", ControlKind::Button},
    {"Sound", ControlKind::Choice},          {"Position", ControlKind::Slider},
    {"Time", ControlKind::Label},            {"Play", ControlKind::Button},
    {"Stop", ControlKind::Button},           {"Loop", ControlKind::Toggle},
    {"Mute", ControlKind::Toggle},           {"Subtitles", ControlKind::Toggle},
    {"Audio track", ControlKind::Choice},    {"Clip", ControlKind::Choice},
    {"Position", ControlKind::Slider},       {"Volume", ControlKind::Slider},
    {"Time", ControlKind::Label},            {"Colour by", ControlKind::Choice},
    {"Alpha cutoff", ControlKind::Slider},   {"Own value", ControlKind::Button},
    {"Light turn", ControlKind::Slider},     {"Light height", ControlKind::Slider},
    {"Reset light", ControlKind::Button},
};

HWND window_of(Control c) {
    if (!g_app) return nullptr;
    for (const ClassicControl& k : kClassic)
        if (k.shell == c) return k.get(*g_app);
    return nullptr;
}

std::wstring text_of(HWND h) {
    const int n = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(std::max(0, n)) + 1, L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), n + 1)));
    return s;
}

bool is_mode(Control c) { return c == C::ModeFull || c == C::ModePlain || c == C::ModeWire || c == C::ModeShader; }

/// The Direct3D 11 view's own; Game 1:1 draws neither.
bool off_in_game_view(Control c) { return g_app->bgfx_view_active && (c == C::Grid || c == C::Skeleton); }

void notify_parent(HWND h, WORD code) {
    SendMessageW(GetParent(h), WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), code), reinterpret_cast<LPARAM>(h));
}

} // namespace

const std::vector<ClassicControl>& classic_controls() { return kClassic; }

const char* control_label(Control c) {
    const int i = static_cast<int>(c);
    return i >= 0 && i < kControlCount ? kMeta[i].label : "";
}

ControlKind control_kind(Control c) {
    const int i = static_cast<int>(c);
    return i >= 0 && i < kControlCount ? kMeta[i].kind : ControlKind::Label;
}

ControlState control_state(Control c, bool with_items) {
    ControlState s;
    const HWND h = window_of(c);
    if (!h) return s;
    s.applies = (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
    s.enabled = IsWindowEnabled(h) != FALSE;
    switch (control_kind(c)) {
    case ControlKind::Toggle:
        if (is_mode(c)) {
            namespace r = castlemist::render;
            const r::RenderMode m = c == C::ModeFull ? r::RenderMode::Full
                                    : c == C::ModePlain ? r::RenderMode::Plain
                                    : c == C::ModeWire  ? r::RenderMode::Wireframe
                                                        : r::RenderMode::GameShader;
            s.checked = !g_app->bgfx_view_active && g_app->model_mode == m;
        } else {
            s.checked = SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED;
            if (c == C::ModeGame) s.text = g_app->game_view_note;   // why it is greyed out
        }
        if (off_in_game_view(c)) s.checked = s.enabled = false;   // the classic check stays, for the way back
        if (c == C::VideoSubs) s.text = g_app->video_subs.view().note;  // why it is greyed out
        break;
    case ControlKind::Choice: {
        auto item_at = [h](int i) {
            const int len = static_cast<int>(SendMessageW(h, CB_GETLBTEXTLEN, i, 0));
            if (len <= 0) return std::wstring();
            std::wstring item(static_cast<size_t>(len) + 1, L'\0');
            const int got = static_cast<int>(SendMessageW(h, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(item.data())));
            item.resize(static_cast<size_t>(std::max(0, got)));
            return item;
        };
        const int n = static_cast<int>(SendMessageW(h, CB_GETCOUNT, 0, 0));
        s.max = n;
        if (with_items)
            for (int i = 0; i < n; ++i) s.items.push_back(item_at(i));
        s.value = static_cast<int>(SendMessageW(h, CB_GETCURSEL, 0, 0));
        if (s.value >= 0 && s.value < n) s.text = item_at(s.value);
        break;
    }
    case ControlKind::Slider:
        s.value = static_cast<int>(SendMessageW(h, TBM_GETPOS, 0, 0));
        s.max = static_cast<int>(SendMessageW(h, TBM_GETRANGEMAX, 0, 0));
        if (c == C::RigTurn || c == C::RigHeight) s.text = std::to_wstring(s.value - s.max / 2) + L"\u00b0";
        if (c == C::AlphaCutoff) {
            namespace r = castlemist::render;
            s.text = cutoff_note(!g_app->bgfx_view_active && g_app->model_mode == r::RenderMode::GameShader,
                                 r::alpha_cutoff_state(), static_cast<float>(s.value) / 100.0f, r::alpha_cutoff() < 0.0f);
        }
        break;
    case ControlKind::Label:
    case ControlKind::Button:
        s.text = text_of(h);
        break;
    }
    return s;
}

void control_click(Control c) {
    const HWND h = window_of(c);
    if (!h || !IsWindowEnabled(h) || off_in_game_view(c)) return;
    // The display modes are a choice of one: a click on the one that is on changes nothing.
    if ((is_mode(c) || c == C::ModeGame) && control_state(c, false).checked) return;
    const LONG style = GetWindowLongW(h, GWL_STYLE) & BS_TYPEMASK;
    if (style == BS_AUTOCHECKBOX) {
        SendMessageW(h, BM_SETCHECK, SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED ? BST_UNCHECKED : BST_CHECKED, 0);
    } else if (style == BS_AUTORADIOBUTTON) {
        // As a click on a radio button: it is checked and the rest of its group (the
        // channel buttons, the only radio group here) cleared.
        for (HWND g : g_app->hwnd_channel)
            if (g) SendMessageW(g, BM_SETCHECK, g == h ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    notify_parent(h, BN_CLICKED);
}

void control_set(Control c, int value, bool final) {
    const HWND h = window_of(c);
    if (!h || !IsWindowEnabled(h)) return;
    if (control_kind(c) == ControlKind::Choice) {
        SendMessageW(h, CB_SETCURSEL, static_cast<WPARAM>(value), 0);
        notify_parent(h, CBN_SELCHANGE);
    } else if (control_kind(c) == ControlKind::Slider) {
        SendMessageW(h, TBM_SETPOS, TRUE, value);
        const WORD code = final ? TB_ENDTRACK : TB_THUMBTRACK;
        SendMessageW(GetParent(h), WM_HSCROLL, MAKEWPARAM(code, final ? 0 : value), reinterpret_cast<LPARAM>(h));
    }
}

void set_bare(bool on) {
    if (!g_app || g_app->bare == on) return;
    g_app->bare = on;
    // The sunken 3D edge of the viewer surfaces belongs to the classic layout; the
    // shell frames them itself.
    for (HWND h : {g_app->hwnd_preview, g_app->hwnd_text_preview, g_app->hwnd_hex_before, g_app->hwnd_hex_after}) {
        if (!h) continue;
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        SetWindowLongPtrW(h, GWL_EXSTYLE, on ? (ex & ~static_cast<LONG_PTR>(WS_EX_CLIENTEDGE)) : (ex | WS_EX_CLIENTEDGE));
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    // The same for the lists, the tree and the texture strip, whose scroll bars the shell
    // also draws itself: a thin cover over each native one (detail/thin_scroll.h).
    for (HWND h : {g_app->hwnd_struct_tree, g_app->hwnd_strs_list, g_app->hwnd_content_list, g_app->hwnd_content_child,
                   g_app->hwnd_content_asset_list, g_app->hwnd_tex_info}) {
        if (!h) continue;
        const LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        SetWindowLongPtrW(h, GWL_EXSTYLE, on ? (ex & ~static_cast<LONG_PTR>(WS_EX_CLIENTEDGE)) : (ex | WS_EX_CLIENTEDGE));
        SetWindowPos(h, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
    for (HWND h : {g_app->hwnd_text_preview, g_app->hwnd_hex_before, g_app->hwnd_hex_after, g_app->hwnd_struct_tree,
                   g_app->hwnd_strs_list, g_app->hwnd_content_list, g_app->hwnd_content_child,
                   g_app->hwnd_content_asset_list, g_app->hwnd_tex_info}) {
        if (on) attach_thin_scroll(h);
        else detach_thin_scroll(h);
    }
    relayout();
}

bool bare() { return g_app && g_app->bare; }

std::wstring info_text() { return g_app && g_app->hwnd_info ? text_of(g_app->hwnd_info) : std::wstring(); }

std::wstring preview_text() {
    return g_app && g_app->hwnd_text_preview ? text_of(g_app->hwnd_text_preview) : std::wstring();
}

std::vector<ColorLegendRow> color_legend() {
    std::vector<ColorLegendRow> out;
    // The Game 1:1 surface draws with its own renderer: the colours listed are not on it.
    if (g_app && g_app->bgfx_view_active) return out;
    for (const castlemist::render::ColorByRow& c : castlemist::render::color_by_legend(castlemist::render::kColorByLegendRows)) {
        ColorLegendRow r;
        r.r = c.r;
        r.g = c.g;
        r.b = c.b;
        r.swatch = c.swatch;   // false for "N more" and for "colouring unavailable"
        r.text = castlemist::core::utf8_label(c.name, 160, L"");
        out.push_back(std::move(r));
    }
    return out;
}

uint64_t color_legend_generation() {
    // Constant while the mode is off (color_by_generation), so the shell's poll then costs nothing.
    return castlemist::render::color_by_generation() * 2 + (g_app && g_app->bgfx_view_active ? 1 : 0);
}

// ------------------------------------------------------------ inspector --

namespace {

std::wstring trim(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a])) ++a;
    while (b > a && std::iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

/// "=== Title ===" or "--- Title ---": the title, or empty.
std::wstring heading_of(const std::wstring& line) {
    for (const wchar_t* mark : {L"===", L"---"}) {
        const std::wstring m = mark;
        if (line.size() > 2 * m.size() && line.compare(0, m.size(), m) == 0 &&
            line.compare(line.size() - m.size(), m.size(), m) == 0) {
            std::wstring t = trim(line.substr(m.size(), line.size() - 2 * m.size()));
            if (!t.empty()) return t;
        }
    }
    return {};
}

std::wstring section_name(const std::wstring& t) {
    if (t == L"Selected Entry") return L"Entry";
    if (t.rfind(L"Index", 0) == 0) return L"Index";
    return t;
}

} // namespace

std::vector<InfoSection> parse_info(const std::wstring& text) {
    std::vector<InfoSection> out;
    auto current = [&]() -> InfoSection& {
        if (out.empty()) out.push_back({L"Details", {}});
        return out.back();
    };
    size_t at = 0;
    while (at <= text.size()) {
        size_t nl = text.find(L'\n', at);
        if (nl == std::wstring::npos) nl = text.size();
        std::wstring line = text.substr(at, nl - at);
        at = nl + 1;
        if (!line.empty() && line.back() == L'\r') line.pop_back();
        const std::wstring t = trim(line);
        if (t.empty()) continue;
        if (const std::wstring h = heading_of(t); !h.empty()) {
            out.push_back({section_name(h), {}});
            continue;
        }
        // "Key: value", where the key is a short phrase (no more than six words and
        // no digits run on from a table row); anything else is a line of its own.
        const size_t colon = t.find(L": ");
        const size_t end_colon = (t.size() > 1 && t.back() == L':') ? t.size() - 1 : std::wstring::npos;
        const size_t cut = colon != std::wstring::npos ? colon : end_colon;
        bool keyed = false;
        if (cut != std::wstring::npos && cut > 0 && cut <= 48) {
            const std::wstring key = t.substr(0, cut);
            const auto words = std::count(key.begin(), key.end(), L' ') + 1;
            keyed = words <= 6 && key.find(L'=') == std::wstring::npos;
        }
        if (keyed) {
            InfoRow row{trim(t.substr(0, cut)), trim(t.substr(std::min(t.size(), cut + 1))), 0};
            // The two rows append_model_info writes for a model's sound scripts.
            if (row.key == L"Sound script" || row.key == L"Also uses the shared script")
                if (const size_t f = row.value.find(L"file "); f != std::wstring::npos)
                    row.file = static_cast<uint32_t>(std::wcstoul(row.value.c_str() + f + 5, nullptr, 10));
            current().rows.push_back(std::move(row));
        }
        else current().rows.push_back({L"", t, 0});
    }
    out.erase(std::remove_if(out.begin(), out.end(), [](const InfoSection& s) { return s.rows.empty(); }), out.end());
    return out;
}

std::vector<StatTile> map_tiles(const std::wstring& preview) {
    std::vector<StatTile> out;
    const size_t mark = preview.find(L"world_summary:");
    if (mark == std::wstring::npos) return out;
    const size_t open = preview.find(L'{', mark);
    const size_t close = preview.rfind(L'}');
    if (open == std::wstring::npos || close == std::wstring::npos || close < open) return out;
    std::string utf8;
    for (wchar_t c : preview.substr(open, close - open + 1)) {
        if (c == L'\r') continue;
        utf8 += c < 0x80 ? static_cast<char>(c) : '?';  // the summary is ASCII: numbers and keys
    }
    const nlohmann::json j = nlohmann::json::parse(utf8, nullptr, false);
    if (!j.is_object()) return out;
    auto num = [](const nlohmann::json& v) -> std::wstring {
        if (v.is_number_integer() || v.is_number_unsigned()) return std::to_wstring(v.get<long long>());
        if (v.is_boolean()) return v.get<bool>() ? L"yes" : L"no";
        return L"-";
    };
    auto at = [&](std::initializer_list<const char*> path) -> const nlohmann::json* {
        const nlohmann::json* v = &j;
        for (const char* k : path) {
            if (!v->is_object() || !v->contains(k)) return nullptr;
            v = &(*v)[k];
        }
        return v;
    };
    auto add = [&](const wchar_t* label, std::initializer_list<const char*> path) {
        if (const nlohmann::json* v = at(path)) out.push_back({label, num(*v)});
    };
    add(L"Models", {"models"});
    add(L"Props", {"props"});
    add(L"Animated props", {"animatedProps"});
    if (const nlohmann::json* c = at({"terrain", "chunks"}); c && c->is_array() && c->size() == 2)
        out.push_back({L"Terrain chunks", num((*c)[0]) + L" × " + num((*c)[1])});
    add(L"Collision meshes", {"collision", "meshes"});
    add(L"Water surfaces", {"water", "surfaces"});
    add(L"Rivers", {"water", "rivers"});
    add(L"Decals", {"extras", "decals"});
    add(L"Points of interest", {"extras", "interestPoints"});
    add(L"Areas", {"extras", "areas"});
    add(L"Sky modes", {"sky", "modes"});
    if (const nlohmann::json* w = at({"warnings"}); w && w->is_array()) out.push_back({L"Warnings", std::to_wstring(w->size())});
    return out;
}

} // namespace castlemist::ui::shell
