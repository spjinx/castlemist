/// @file
/// @brief The shell's command table and routing (castlemist/ui/shell_commands.h).

#include "castlemist/ui/shell_commands.h"

#include "castlemist/ui/shell_windows.h"

#include "detail/app_state.h"

#include <algorithm>
#include <cctype>

namespace castlemist::ui::shell {
namespace {

constexpr UINT_PTR S(int n) { return kShellCommandBase + static_cast<UINT_PTR>(n); }

// Titles are plain (no '&'): the classic menu keeps its own letter keys, and the palette
// lists these. The windows are not here but in shell_windows.cpp.
const std::vector<Command>& before_windows() {
    static const std::vector<Command> t = {
        // File (the classic File menu, in its order)
        {"file.open", "Open .dat...", "File", ID_FILE_OPEN, 0, "Ctrl+O"},
        {"file.open-index", "Open Index DB...", "File", ID_FILE_OPEN_INDEX, 0, ""},
        {"file.open-loose", "Open File (outside a .dat)...", "File", ID_FILE_OPEN_LOOSE, 0, ""},
        {"file.update-index", "Update the Index", "File", ID_FILE_UPDATE_INDEX, 0, ""},
        {"file.build-index", "Build Index DB from .dat...", "File", ID_FILE_BUILD_INDEX, 0, ""},
        {"file.load-template", "Load Struct JSON (gw2_packfile.json)...", "File", ID_FILE_LOAD_TEMPLATE, 0, ""},
        {"file.load-keys", "Load String Keys (textkeys.csv)...", "File", ID_FILE_LOAD_KEYS, 0, ""},
        {"export.png", "Export Picture as PNG...", "File", ID_FILE_EXPORT_PNG, 0, ""},
        {"export.compressed", "Export Compressed (Before)...", "File", ID_FILE_EXPORT_COMPRESSED, 0, ""},
        {"export.decompressed", "Export Decompressed (After)...", "File", ID_FILE_EXPORT_DECOMPRESSED, 0, ""},
        {"export.gltf", "Export glTF (Model)...", "File", ID_FILE_EXPORT_GLTF_MODEL, 0, ""},
        {"export.gltf-atlas", "Export glTF (Model, Baked UV Atlas)...", "File", ID_FILE_EXPORT_GLTF_MODEL_ATLAS, 0, ""},
        {"export.vrchat", "Export for VRChat (Model)...", "File", ID_FILE_EXPORT_VRCHAT_MODEL, 0, ""},
        {"export.print3d", "Export for 3D Printing (.stl)...", "File", ID_FILE_EXPORT_PRINT3D, 0, ""},
        {"export.simple-obj", "Export Simple OBJ (for RefOBJ)...", "File", ID_FILE_EXPORT_SIMPLE_OBJ, 0, ""},
        {"export.world", "Export World (Map)...", "File", ID_FILE_EXPORT_WORLD_MAP, 0, ""},
        {"export.skybox", "Export Skybox (Map)...", "File", ID_FILE_EXPORT_SKYBOX_MAP, 0, ""},
        {"export.map-sounds", "Prop and Weather Sounds in Map Exports (on / off)", "File", ID_FILE_EXPORT_MAP_SOUNDS, 0, ""},
        {"export.stars-3d", "3D Stars in Map Exports, for Unity (on / off)", "File", ID_FILE_EXPORT_STARS_3D, 0, ""},
        {"export.map-everything", "Everything at Once in Map Exports, not a Normal Day (on / off)", "File", ID_FILE_EXPORT_MAP_ALL, 0, ""},
        {"export.far-copies", "Keep Far Copies in Model Exports (on / off)", "File", ID_FILE_EXPORT_FAR_COPIES, 0, ""},
        {"export.unity", "Export to Unity Project...", "File", ID_FILE_EXPORT_UNITY, 0, ""},
        {"file.unity-project", "Choose Unity Project...", "File", ID_FILE_UNITY_PROJECT, 0, ""},
        {"file.exit", "Exit", "File", ID_FILE_EXIT, 0, ""},
        // View
        {"view.theme-dark", "Theme: Dark", "View", ID_VIEW_THEME_DARK, 0, ""},
        {"view.theme-light", "Theme: Light", "View", ID_VIEW_THEME_LIGHT, 0, ""},
        {"view.theme-custom", "Theme: Custom", "View", ID_VIEW_THEME_CUSTOM, 0, ""},
        {"view.theme-accent", "Theme: Choose Accent Color...", "View", ID_VIEW_THEME_ACCENT, 0, ""},
        {"shell.hotbar", "Show the hotbar", "View", 0, S(23), ""},
        {"view.tab-preview", "Show the Preview tab", "", 0, S(10), "Ctrl+1"},
        {"view.tab-structure", "Show the Structure tab", "", 0, S(11), "Ctrl+2"},
        {"view.tab-hex", "Show the Hex (decompressed) tab", "", 0, S(12), "Ctrl+3"},
        {"view.tab-raw", "Show the Raw (compressed) tab", "", 0, S(13), "Ctrl+4"},
        {"go.back", "Go back", "", 0, S(14), "Alt+Left"},
        {"go.forward", "Go forward", "", 0, S(15), "Alt+Right"},
        {"go.search", "Search names and ids", "", 0, S(16), "Ctrl+F"},
        {"go.star", "Add the selected file to Favorites, or take it out", "", 0, S(180), "Ctrl+D"},
        {"go.open-in-map-window", "Open the selected map in the Map Window", "", 0, S(17), ""},
        {"view.anim-graph", "Show the animation graph and 3D view (anic file)", "", 0, S(40), ""},
        {"view.anim-sequences", "Show the animation sequence cards (anic file)", "", 0, S(41), ""},
        {"view.content-xml", "Show the content database as XML", "", 0, S(43), ""},
        {"view.content-browser", "Show the content database as types and objects", "", 0, S(44), ""},
        {"view.content-tree", "Object tree: every content object in its folder", "", 0, S(170), ""},
        {"go.content-object", "Show the content objects that use this file", "", 0, S(171), ""},
        {"shell.save-content-xml", "Save the content database as XML...", "", 0, S(45), ""},
        {"view.cinematic-movie", "Play the cinematic's movie", "", 0, S(160), ""},
        {"view.cinematic-timeline", "Show the cinematic's timeline", "", 0, S(161), ""},
    };
    return t;
}

// Help is the shell's own menu: these, then its windows, then help_end().
const std::vector<Command>& help_start() {
    static const std::vector<Command> t = {
        {"shell.windows", "All windows", "Help", 0, S(22), "", "start page"},
        {"shell.palette", "Command palette...", "Help", 0, S(1), "Ctrl+K"},
        {"shell.command-bar", "Run a command (> in the search bar)", "Help", 0, S(18), "Ctrl+Shift+P"},
        {"shell.cli-reference", "Command-line reference", "Help", 0, S(19), ""},
        {"shell.output", "Command output", "Help", 0, S(20), ""},
        {"shell.shortcuts", "Keyboard shortcuts", "Help", 0, S(2), ""},
        {"shell.tour", "Short tour of Castlemist", "Help", 0, S(1170), ""},
    };
    return t;
}

const std::vector<Command>& help_end() {
    static const std::vector<Command> t = {
        {"shell.classic-next", "Use the classic window next time", "Help", 0, S(3), ""},
        {"shell.problem-report", "Problem report...", "Help", 0, S(21), ""},
        {"shell.about", "About Castlemist", "Help", 0, S(4), "F1"},
    };
    return t;
}

// All of them, in menu order.
const std::vector<Command>& table() {
    static const std::vector<Command> t = [] {
        std::vector<Command> all = before_windows();
        const auto add = [&](const std::vector<Command>& more) { all.insert(all.end(), more.begin(), more.end()); };
        for (const Subject s : subjects()) {
            if (s == Subject::Help) add(help_start());
            for (const WindowRow& w : windows())
                if (w.subject == s) all.push_back({w.id, w.name, subject_name(s), w.legacy_id, w.shell_id, w.shortcut, w.was, w.line});
        }
        add(help_end());
        return all;
    }();
    return t;
}

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& ch : out) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return out;
}

std::vector<std::string> words(std::string_view s) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == ' ' || ch == '\t') {
            if (!cur.empty()) out.push_back(lower(cur)), cur.clear();
        } else {
            cur += ch;
        }
    }
    if (!cur.empty()) out.push_back(lower(cur));
    return out;
}

} // namespace

const std::vector<Command>& commands() { return table(); }

const Command* find_command(std::string_view id) {
    for (const Command& c : table())
        if (id == c.id) return &c;
    return nullptr;
}

const Command* command_for_menu_id(UINT_PTR menu_id) {
    if (menu_id == 0) return nullptr;
    if (menu_id == kProblemReportMenuId) return find_command("shell.problem-report");
    for (const Command& c : table())
        if (c.legacy_id == menu_id || c.shell_id == menu_id) return &c;
    // The status bar's data badge is the Data status command by another id.
    if (menu_id == ID_DATA_BADGE) return find_command("tools.data-status");
    return nullptr;
}

std::vector<UINT_PTR> menu_command_ids(HMENU menu) {
    std::vector<UINT_PTR> out;
    if (!menu) return out;
    const int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; ++i) {
        MENUITEMINFOW mi{};
        mi.cbSize = sizeof mi;
        mi.fMask = MIIM_FTYPE | MIIM_ID | MIIM_SUBMENU;
        if (!GetMenuItemInfoW(menu, static_cast<UINT>(i), TRUE, &mi)) continue;
        if (mi.hSubMenu) {
            const auto sub = menu_command_ids(mi.hSubMenu);
            out.insert(out.end(), sub.begin(), sub.end());
        } else if (!(mi.fType & MFT_SEPARATOR) && mi.wID != 0) {
            out.push_back(mi.wID);
        }
    }
    return out;
}

bool route_command(std::string_view id, const CommandRouter& router) {
    const Command* c = find_command(id);
    if (!c) return false;
    if (c->legacy_id) return router.legacy && router.legacy(c->legacy_id);
    return router.shell && router.shell(c->id);
}

bool route_menu_id(UINT_PTR menu_id, const CommandRouter& router) {
    const Command* c = command_for_menu_id(menu_id);
    return c && route_command(c->id, router);
}

std::vector<const Command*> filter_commands(std::string_view query) {
    const std::vector<std::string> q = words(query);
    std::vector<std::pair<int, const Command*>> hits;
    int order = 0;
    for (const Command& c : table()) {
        ++order;
        const std::string title = lower(c.title);
        const std::string hay = title + " " + lower(c.id) + " " + lower(c.menu) + " " + lower(c.also) + " " + lower(c.line);
        bool all = true;
        for (const std::string& w : q)
            if (hay.find(w) == std::string::npos) {
                all = false;
                break;
            }
        if (!all) continue;
        int rank = 2;
        if (!q.empty()) {
            if (title.rfind(q.front(), 0) == 0) rank = 0;
            else if (title.find(" " + q.front()) != std::string::npos) rank = 1;
        }
        hits.push_back({rank * 1000 + order, &c});
    }
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<const Command*> out;
    out.reserve(hits.size());
    for (const auto& h : hits) out.push_back(h.second);
    return out;
}

const Command* command_for_chord(const KeyChord& chord) {
    std::string want;
    if (chord.ctrl) want += "ctrl+";
    if (chord.shift) want += "shift+";
    if (chord.alt) want += "alt+";
    want += lower(chord.key);
    for (const Command& c : table())
        if (*c.shortcut && lower(c.shortcut) == want) return &c;
    return nullptr;
}

} // namespace castlemist::ui::shell
