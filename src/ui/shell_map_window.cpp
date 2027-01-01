/// @file
/// @brief The Map window's controls as the browser shell drives them
///        (castlemist/ui/shell_map_window.h).

#include "castlemist/ui/shell_map_window.h"

#include "castlemist/render/world_view.h"

#include "detail/app_state.h"
#include "detail/homestead_open.h"
#include "detail/map_window.h"
#include "detail/map_window_body.h"
#include "detail/map_window_travel.h"

#include <algorithm>
#include <cwctype>

namespace castlemist::ui::shell {
namespace {

using C = MapControl;

const std::vector<ClassicMapControl> kClassic = {
    {static_cast<unsigned>(ID_MW_WALK), "Walk", C::Walk, nullptr},
    {static_cast<unsigned>(ID_MW_FLY), "Fly", C::Fly, nullptr},
    {static_cast<unsigned>(ID_MW_GAME_VIEW), "Game view", C::GameView, nullptr},
    {static_cast<unsigned>(ID_MW_TRAVEL), "On foot, or the mount (menu)", C::Travel, nullptr},
    {static_cast<unsigned>(ID_MW_WHO), "Who walks (menu)", C::Who, nullptr},
    {static_cast<unsigned>(ID_MW_TERRAIN), "Terrain", C::Terrain, nullptr},
    {static_cast<unsigned>(ID_MW_PROPS), "Props", C::Props, nullptr},
    {static_cast<unsigned>(ID_MW_COLLISION), "Collision", C::Collision, nullptr},
    {static_cast<unsigned>(ID_MW_WATER), "Water", C::Water, nullptr},
    {static_cast<unsigned>(ID_MW_FOLIAGE), "Foliage: Off / Colliders / All (split button)", C::Foliage, nullptr},
    {static_cast<unsigned>(ID_MW_FOLIAGE_COLLIDERS), "Foliage menu: Colliders", C::FoliageColliders, nullptr},
    {static_cast<unsigned>(ID_MW_FOLIAGE_ALL), "Foliage menu: All", C::FoliageAll, nullptr},
    {static_cast<unsigned>(ID_MW_EFFECTS), "Effects", C::Effects, nullptr},
    {static_cast<unsigned>(ID_MW_SOUNDS), "Sounds", C::Sounds, nullptr},
    {static_cast<unsigned>(ID_MW_ECHO), "Echo", C::Echo, nullptr},
    {static_cast<unsigned>(ID_MW_WALLS), "Walls", C::Walls, nullptr},
    {static_cast<unsigned>(ID_MW_MATERIALS), "Materials", C::ShadeMaterials, nullptr},
    {static_cast<unsigned>(ID_MW_SHADER), "Shader", C::ShadeShader, nullptr},
    {static_cast<unsigned>(ID_MW_INGAME), "In-game", C::ShadeInGame, nullptr},
    {static_cast<unsigned>(ID_MW_FOG), "Fog", C::Fog, nullptr},
    {static_cast<unsigned>(ID_MW_FILTER), "Filter", C::Filter, nullptr},
    {static_cast<unsigned>(ID_MW_PICTURE), "Picture: High / Medium / Low", C::Picture, nullptr},
    {static_cast<unsigned>(ID_MW_MOTION), "Motion", C::Motion, nullptr},
    {static_cast<unsigned>(ID_MW_WIND), "Wind", C::Wind, nullptr},
    {static_cast<unsigned>(ID_MW_SKY), "Sky: Day / Dusk / Night / Off", C::Sky, nullptr},
    {static_cast<unsigned>(ID_MW_SKY_APPROX), "Approx sky", C::SkyApprox, nullptr},
    {static_cast<unsigned>(ID_MW_EVENT), "Event weather", C::EventWeather, nullptr},
    {static_cast<unsigned>(ID_MW_RESET), "Reset", C::ResetView, nullptr},
    {static_cast<unsigned>(ID_MW_WARNINGS), "Warnings", C::Warnings, nullptr},
    {static_cast<unsigned>(ID_MW_WARN_EDIT), "warnings pane", C::WarningsText, nullptr},
    {static_cast<unsigned>(ID_MW_STATUS), "status line", C::Status, nullptr},
    {static_cast<unsigned>(ID_MW_HOMESTEAD), "Decorations", C::Homestead, nullptr},
    {static_cast<unsigned>(ID_MW_HOMESTEAD_OPEN), "Open layout...", C::HomesteadOpen, nullptr},
    {static_cast<unsigned>(ID_MW_HOMESTEAD_FRAME), "Frame layout", C::HomesteadFrame, nullptr},
    {static_cast<unsigned>(ID_MW_HOMESTEAD_OFF), "Take layout away", C::HomesteadOff, nullptr},
    {static_cast<unsigned>(ID_MW_HOMESTEAD_TEXT), "what a layout came to (part of the status line)", C::HomesteadText, nullptr},
    {static_cast<unsigned>(ID_MW_MARKERS), "Markers", C::Markers, nullptr},
    {static_cast<unsigned>(ID_MW_SHADOWS), "Shadows", C::Shadows, nullptr},
    {static_cast<unsigned>(ID_MW_MARKER_KINDS), "Marker kinds... (menu)", C::None,
     "the shell shows the menu's kinds as a row of switches, and its chat link as a button (shell_map_markers.h)"},
    {static_cast<unsigned>(ID_MW_FOLLOW), "Follow me", C::Follow, nullptr},
    {static_cast<unsigned>(ID_MW_FOLLOW_HOW), "Follow how... (menu)", C::None,
     "the shell shows the menu's choices as a row of buttons (shell_map_live.h)"},
    {static_cast<unsigned>(ID_MW_STATES), "On the map... (menu)", C::None,
     "the shell shows the menu's choices as a list beside the view (shell_map_states.h)"},
    {0u, "keys line (WASD move, Q/E down/up, ...)", C::Help, nullptr},
    {static_cast<unsigned>(ID_MW_SURFACE), "world view", C::None,
     "the Direct3D 11 view itself: it stays a native child, placed over the shell's viewport"},
};

const std::vector<DerivedMapControl> kDerived = {
    {C::ShadeGeometry, "the classic window has no Geometry button: Geometry is Materials, Shader and In-game all off"},
};

struct Meta {
    const char* label;
    MapControlKind kind;
};
// In MapControl order.
const Meta kMeta[kMapControlCount] = {
    {"Walk", MapControlKind::Toggle},        {"Fly", MapControlKind::Toggle},
    {"Frame map", MapControlKind::Button},   {"Geometry", MapControlKind::Toggle},
    {"Materials", MapControlKind::Toggle},   {"Shader", MapControlKind::Toggle},
    {"In-game", MapControlKind::Toggle},     {"Fog", MapControlKind::Toggle},
    {"Motion", MapControlKind::Toggle},      {"Sky", MapControlKind::Button},
    {"Approximate sky", MapControlKind::Toggle}, {"Terrain", MapControlKind::Toggle},
    {"Props", MapControlKind::Toggle},       {"Collision", MapControlKind::Toggle},
    {"Water", MapControlKind::Toggle},       {"Foliage", MapControlKind::Toggle},
    {"Colliders", MapControlKind::Toggle},   {"All", MapControlKind::Toggle},
    {"Effects", MapControlKind::Toggle},     {"Sounds", MapControlKind::Toggle},
    {"Warnings", MapControlKind::Toggle},    {"Warnings", MapControlKind::Label},
    {"Status", MapControlKind::Label},       {"Keys", MapControlKind::Label},
    {"Decorations", MapControlKind::Toggle},   {"Open layout\u2026", MapControlKind::Button},
    {"Frame layout", MapControlKind::Button}, {"Take layout away", MapControlKind::Button},
    {"Decoration layout", MapControlKind::Label}, {"Markers", MapControlKind::Toggle},
    {"Filter", MapControlKind::Toggle},      {"Event weather", MapControlKind::Toggle},
    {"Shadows", MapControlKind::Toggle},
    {"Follow me", MapControlKind::Toggle}, {"Echo", MapControlKind::Toggle},
    {"Game view", MapControlKind::Toggle}, {"Travel", MapControlKind::Button},
    {"Wind", MapControlKind::Toggle},
    {"Walls", MapControlKind::Toggle},
    {"Picture", MapControlKind::Button},
    {"Who walks", MapControlKind::Button},
};

MapHost g_host;

std::wstring text_of(HWND h) {
    if (!h) return {};
    const int n = GetWindowTextLengthW(h);
    std::wstring s(static_cast<size_t>(std::max(0, n)) + 1, L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), n + 1)));
    return s;
}

bool checked(HWND h) { return h && SendMessageW(h, BM_GETCHECK, 0, 0) == BST_CHECKED; }

/// The classic control behind @p c (the Foliage menu items and Geometry have none).
HWND window_of(const MapWinParts& p, MapControl c) {
    switch (c) {
    case C::Walk: return p.walk;
    case C::Fly: return p.fly;
    case C::GameView: return p.gameView;
    case C::Travel: return p.travel;
    case C::ResetView: return p.reset;
    case C::ShadeMaterials: return p.materials;
    case C::ShadeShader: return p.shader;
    case C::ShadeInGame: return p.inGame;
    case C::Fog: return p.fog;
    case C::Filter: return p.filter;
    case C::Picture: return p.picture;
    case C::Motion: return p.motion;
    case C::Wind: return p.wind;
    case C::Who: return p.who;
    case C::Sky: return p.sky;
    case C::SkyApprox: return p.skyApprox;
    case C::EventWeather: return p.eventWeather;
    case C::Terrain: return p.terrain;
    case C::Props: return p.props;
    case C::Collision: return p.collision;
    case C::Water: return p.water;
    case C::Foliage: return p.foliage;
    case C::Effects: return p.effects;
    case C::Sounds: return p.sounds;
    case C::Echo: return p.echo;
    case C::Walls: return p.walls;
    case C::Warnings: return p.warnings;
    case C::WarningsText: return p.warnEdit;
    case C::Status: return p.status;
    case C::Help: return p.help;
    case C::Homestead: return p.homestead;
    case C::HomesteadOpen: return p.homesteadOpen;
    case C::HomesteadFrame: return p.homesteadFrame;
    case C::HomesteadOff: return p.homesteadOff;
    case C::HomesteadText: return p.homesteadText;
    case C::Markers: return p.markers;
    case C::Shadows: return p.shadows;
    case C::Follow: return p.follow;
    default: return nullptr;
    }
}

/// One click on a classic button, as the user's: an auto check box flips, an auto
/// radio button takes its pair's check, and the window gets the button's BN_CLICKED.
void click(const MapWinParts& p, HWND h) {
    if (!h || !IsWindowEnabled(h)) return;
    const LONG style = GetWindowLongW(h, GWL_STYLE) & BS_TYPEMASK;
    if (style == BS_AUTOCHECKBOX) {
        SendMessageW(h, BM_SETCHECK, checked(h) ? BST_UNCHECKED : BST_CHECKED, 0);
    } else if (style == BS_AUTORADIOBUTTON) {
        for (HWND g : {p.walk, p.fly})
            if (g) SendMessageW(g, BM_SETCHECK, g == h ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    SendMessageW(p.wnd, WM_COMMAND, MAKEWPARAM(GetDlgCtrlID(h), BN_CLICKED), reinterpret_cast<LPARAM>(h));
}

std::wstring trimmed(const std::wstring& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::iswspace(s[a])) ++a;
    while (b > a && std::iswspace(s[b - 1])) --b;
    return s.substr(a, b - a);
}

} // namespace

// ------------------------------------------------------------------ host --

void set_map_host(MapHost host) {
    g_host = std::move(host);
    MapWinHostHooks& h = mapwin_host_hooks();
    h.open = g_host.open;
    h.prompt = g_host.prompt;
    h.closed = g_host.closed;
    h.prop_picked = g_host.prop_picked;
    h.prop_step = g_host.prop_step;
    h.find_place = g_host.find_place;
}

void map_open(uint32_t file_id) { open_map_window(g_app ? g_app->hwnd_main : nullptr, file_id); }

bool map_camera(uint32_t& file_id, float pos[3], float ahead[3]) { return mapwin_camera(file_id, pos, ahead); }

void map_open_at(uint32_t file_id, const float pos[3], float radius, bool settle) {
    if (mapwin_look_at(file_id, pos, radius, settle)) {
        map_focus_view();
        return;
    }
    open_map_window_at(g_app ? g_app->hwnd_main : nullptr, file_id);
}

void map_open_at_prop(uint32_t file_id, uint32_t model_file, uint32_t prop, const float pos[3]) {
    if (mapwin_show_place(file_id, model_file, prop, pos)) {
        map_focus_view();
        return;
    }
    open_map_window_at(g_app ? g_app->hwnd_main : nullptr, file_id);
}

bool map_open_hosted(HWND host, uint32_t file_id) { return open_map_window_hosted(host, file_id); }

void map_prepare() { castlemist::render::WorldView::prepare_offscreen(); }

void map_close() { close_map_window(); }

bool map_is_open() {
    MapWinParts p;
    return mapwin_parts(p);
}

uint32_t map_file_id() {
    MapWinParts p;
    return mapwin_parts(p) ? p.mapFileId : 0;
}

void map_place(const RECT& r) {
    MapWinParts p;
    if (!mapwin_parts(p) || !p.bare) return;
    const int w = std::max<LONG>(1, r.right - r.left), h = std::max<LONG>(1, r.bottom - r.top);
    RECT now{};
    GetWindowRect(p.wnd, &now);
    MapWindowPoints(nullptr, GetParent(p.wnd), reinterpret_cast<POINT*>(&now), 2);
    const bool shown = IsWindowVisible(p.wnd) != FALSE;
    // Only when something changed: a same-size move would resize the swap chain for nothing.
    if (shown && now.left == r.left && now.top == r.top && now.right - now.left == w && now.bottom - now.top == h) return;
    SetWindowPos(p.wnd, HWND_TOP, r.left, r.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void map_hide() {
    MapWinParts p;
    if (mapwin_parts(p) && p.bare && IsWindowVisible(p.wnd)) ShowWindow(p.wnd, SW_HIDE);
}

void map_open_layout(const std::wstring& path) { open_homestead_layout(path); }

void map_accept_drops(HWND host) { accept_file_drops(host, open_dropped_layout); }

bool map_frame_props() { return mapwin_frame_props(); }

void map_focus_view() {
    MapWinParts p;
    if (mapwin_parts(p) && p.surface && IsWindowVisible(p.wnd)) SetFocus(p.surface);
}

std::optional<uint32_t> parse_map_file_id(const std::wstring& text) {
    const std::wstring t = trimmed(text);
    if (t.empty() || t.size() > 10) return std::nullopt;
    unsigned long long v = 0;
    for (wchar_t ch : t) {
        if (ch < L'0' || ch > L'9') return std::nullopt;
        v = v * 10 + static_cast<unsigned>(ch - L'0');
    }
    if (v == 0 || v > 0xFFFFFFFFull) return std::nullopt;
    return static_cast<uint32_t>(v);
}

// -------------------------------------------------------------- controls --

const std::vector<ClassicMapControl>& classic_map_controls() { return kClassic; }

const std::vector<ClassicMapPromptControl>& classic_map_prompt_controls() {
    // map_window_prompt.cpp, ask_file_id: a label, a number-only edit box, Open (the
    // default button: Enter) and Cancel (Esc, and the title bar's close button).
    static const std::vector<ClassicMapPromptControl> k = {
        {0, "Map fileId (e.g. 192711 Queensdale, 191000 Lion's Arch):", MapPromptPart::Hint, ""},
        {0, "the fileId edit box (digits only, the selected map's id selected in it)", MapPromptPart::Input, ""},
        {IDOK, "Open", MapPromptPart::Open, "Enter"},
        {IDCANCEL, "Cancel", MapPromptPart::Cancel, "Esc"},
    };
    return k;
}
const std::vector<DerivedMapControl>& derived_map_controls() { return kDerived; }

const char* map_control_label(MapControl c) {
    const int i = static_cast<int>(c);
    return i >= 0 && i < kMapControlCount ? kMeta[i].label : "";
}

MapControlKind map_control_kind(MapControl c) {
    const int i = static_cast<int>(c);
    return i >= 0 && i < kMapControlCount ? kMeta[i].kind : MapControlKind::Label;
}

MapControl map_shading_of(bool materials, bool shader, bool in_game) {
    return in_game ? C::ShadeInGame : shader ? C::ShadeShader : materials ? C::ShadeMaterials : C::ShadeGeometry;
}

std::vector<MapControl> map_shading_clicks(bool materials, bool shader, bool in_game, MapControl target) {
    std::vector<MapControl> out;
    if (target != C::ShadeGeometry && target != C::ShadeMaterials && target != C::ShadeShader && target != C::ShadeInGame)
        return out;
    if (map_shading_of(materials, shader, in_game) == target) return out;
    // The classic rule the clicks go through: Shader and In-game are alternatives
    // (checking one clears the other); Materials is independent of both.
    if (target == C::ShadeInGame) {
        out.push_back(C::ShadeInGame);  // on; clears Shader
        return out;
    }
    if (target == C::ShadeShader) {
        // On, which clears In-game. Both checked (the classic window never leaves them
        // so): In-game off is what uncovers Shader.
        out.push_back(shader ? C::ShadeInGame : C::ShadeShader);
        return out;
    }
    if (in_game) out.push_back(C::ShadeInGame);  // off
    if (shader) out.push_back(C::ShadeShader);   // off
    if (materials != (target == C::ShadeMaterials)) out.push_back(C::ShadeMaterials);
    return out;
}

MapControlState map_control_state(MapControl c) {
    MapControlState s;
    MapWinParts p;
    if (!mapwin_parts(p)) return s;
    switch (c) {
    case C::ShadeGeometry:
    case C::ShadeMaterials:
    case C::ShadeShader:
    case C::ShadeInGame:
        s.enabled = true;
        s.checked = map_shading_of(checked(p.materials), checked(p.shader), checked(p.inGame)) == c;
        return s;
    case C::FoliageColliders:
        s.enabled = true;
        s.checked = !p.foliageAll;
        return s;
    case C::FoliageAll:
        s.enabled = p.foliageAllAllowed;
        s.checked = p.foliageAll;
        return s;
    case C::Foliage:
        s.enabled = true;
        s.checked = p.foliageOn;
        s.text = text_of(p.foliage);
        return s;
    default:
        break;
    }
    const HWND h = window_of(p, c);
    if (!h) return s;
    s.enabled = IsWindowEnabled(h) != FALSE;
    if (c == C::Effects) s.tip = p.effectsTip;
    if (c == C::Sounds) s.tip = p.soundsTip;
    if (c == C::Markers) s.tip = p.markersTip;
    if (c == C::EventWeather) s.tip = p.eventWeatherTip;
    if (c == C::Shadows) s.tip = p.shadowsTip;
    if (c == C::Echo) s.tip = p.echoTip;
    if (c == C::Walls) s.tip = p.wallsTip;
    if (map_control_kind(c) == MapControlKind::Toggle) s.checked = checked(h);
    else s.text = text_of(h);
    return s;
}

void map_control_click(MapControl c) {
    MapWinParts p;
    if (!mapwin_parts(p)) return;
    switch (c) {
    case C::ShadeGeometry:
    case C::ShadeMaterials:
    case C::ShadeShader:
    case C::ShadeInGame:
        for (MapControl step : map_shading_clicks(checked(p.materials), checked(p.shader), checked(p.inGame), c))
            click(p, window_of(p, step));
        return;
    case C::FoliageColliders:
        // The Foliage button's menu: its choice arrives as a WM_COMMAND of the window.
        SendMessageW(p.wnd, WM_COMMAND, MAKEWPARAM(ID_MW_FOLIAGE_COLLIDERS, 0), 0);
        return;
    case C::FoliageAll:
        if (p.foliageAllAllowed) SendMessageW(p.wnd, WM_COMMAND, MAKEWPARAM(ID_MW_FOLIAGE_ALL, 0), 0);
        return;
    case C::WarningsText:
    case C::Status:
    case C::Help:
    case C::HomesteadText:
        return;
    default:
        click(p, window_of(p, c));
    }
}

MapTravel map_travel() {
    MapTravel t;
    MapWinTravelView v;
    if (!mapwin_travel(v) || !v.walking) return t;
    t.walking = true;
    for (int k = 0; k < castlemist::world::kRides; ++k) {
        const auto ride = static_cast<castlemist::world::Ride>(k);
        t.choices.push_back({wide_to_utf8(ride_label(ride) + L"\t" + ride_key_name(ride)), ride == v.now.ride, !v.kit || v.kit->has(ride)});
    }
    t.choices.push_back({wide_to_utf8(kShakeLabel), v.shake, !v.kit || v.kit->has(castlemist::world::Ride::Turtle)});
    std::copy(v.now.bar, v.now.bar + 2, t.energy);
    return t;
}

void map_travel_pick(int choice) {
    if (choice >= 0 && choice < castlemist::world::kRides) mapwin_ride(static_cast<castlemist::world::Ride>(choice));
    MapWinTravelView v;
    if (choice == castlemist::world::kRides && mapwin_travel(v)) mapwin_shake(!v.shake);
}

namespace {
std::vector<castlemist::ui::WhoChoice> g_who;   ///< what map_who() gave
}

std::vector<MapTravelChoice> map_who() {
    g_who = mapwin_who_choices();
    std::vector<MapTravelChoice> out;
    for (const auto& c : g_who) out.push_back({wide_to_utf8(c.text), c.on, c.can});
    return out;
}

void map_who_pick(int choice) {
    if (choice >= 0 && static_cast<size_t>(choice) < g_who.size() && g_who[static_cast<size_t>(choice)].can) mapwin_choose_who(g_who[static_cast<size_t>(choice)].who);
}

// ---------------------------------------------------------------- status --

std::vector<std::wstring> split_map_status(const std::wstring& line) {
    std::vector<std::wstring> out;
    static const std::wstring sep = L"  |  ";
    size_t at = 0;
    for (;;) {
        const size_t next = line.find(sep, at);
        const std::wstring part = trimmed(line.substr(at, next == std::wstring::npos ? std::wstring::npos : next - at));
        if (!part.empty()) out.push_back(part);
        if (next == std::wstring::npos) break;
        at = next + sep.size();
    }
    return out;
}

int count_map_warnings(const std::wstring& text) {
    int n = 0;
    size_t at = 0;
    while (at <= text.size()) {
        const size_t end = text.find(L'\n', at);
        const std::wstring line = trimmed(text.substr(at, end == std::wstring::npos ? std::wstring::npos : end - at));
        if (!line.empty() && line != L"(no warnings)" && line != L"(loading...)") ++n;
        if (end == std::wstring::npos) break;
        at = end + 1;
    }
    return n;
}

float map_load_progress(bool world_loaded, size_t models_done, size_t models_total, bool models_finished) {
    if (!world_loaded) return -1.0f;
    if (models_finished || models_total == 0) return 1.0f;
    return std::clamp(static_cast<float>(models_done) / static_cast<float>(models_total), 0.0f, 1.0f);
}

MapStatus map_status() {
    MapStatus s;
    MapWinParts p;
    if (!mapwin_parts(p)) return s;
    s.open = true;
    s.file_id = p.mapFileId;
    s.line = text_of(p.status);
    s.parts = split_map_status(s.line);
    for (wchar_t ch : text_of(p.warnEdit))
        if (ch != L'\r') s.warnings += ch;
    // A failed load puts its reason in the pane; it is the error, not a warning list.
    s.failed = p.failed;
    s.warning_count = p.failed ? 0 : count_map_warnings(s.warnings);
    s.stage = p.stage;
    s.loading = !p.failed && !(p.worldLoaded && p.modelsFinished && p.collisionDone);
    s.progress = map_load_progress(p.worldLoaded, p.modelsDone, p.modelsTotal, p.modelsFinished);
    s.walking = p.walking;
    return s;
}

} // namespace castlemist::ui::shell
