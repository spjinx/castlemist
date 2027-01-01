/// @file
/// @brief The browser shell's door into the classic application
///        (castlemist/ui/shell_bridge.h): the embedded classic window, the mirror
///        of its status line, progress bar and data badge, and the queries the
///        shell's list and header make.

#include "castlemist/core/problem_report.h"
#include "castlemist/ui/shell_bridge.h"

#include "detail/app_state.h"
#include "detail/background_open.h"
#include "detail/content_links.h"
#include "detail/index_build.h"
#include "detail/map_window.h"
#include "detail/shell_pane_theme.h"

#include <commctrl.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <cwchar>

#include "castlemist/core/env.h"
#include "castlemist/core/text.h"
#include "castlemist/extract/pimg_paged.h"
#include "castlemist/render/device_maker.h"
#include "castlemist/ui/mft_listview.h"
#include "castlemist/ui/shell_anim.h"
#include "castlemist/ui/shell_anim_docs.h"
#include "castlemist/ui/shell_audio.h"
#include "castlemist/ui/shell_cinematic.h"
#include "castlemist/ui/shell_composite.h"
#include "castlemist/ui/shell_material.h"
#include "castlemist/ui/shell_commands.h"
#include "castlemist/ui/shell_image.h"
#include "castlemist/ui/shell_content_tree.h"
#include "castlemist/ui/shell_model_collision.h"
#include "castlemist/ui/shell_portal.h"
#include "castlemist/ui/shell_tables.h"
#include "castlemist/ui/shell_font.h"
#include "castlemist/ui/shell_web.h"
#include "castlemist/ui/theme.h"

namespace castlemist::ui::shell {
namespace {

EventSink g_sink;
HWND g_core = nullptr;
HWND g_shell = nullptr;
HMENU g_core_menu = nullptr;
RECT g_core_at{};
bool g_core_placed = false;

constexpr UINT_PTR kMirrorId = 0x5348;  // 'SH'

uint32_t rgb_of(COLORREF c) {
    return (static_cast<uint32_t>(GetRValue(c)) << 16) | (static_cast<uint32_t>(GetGValue(c)) << 8) | GetBValue(c);
}

// The classic status line, progress bar and data badge stay where every call site
// writes to them (zero-sized in embedded mode); these subclasses repeat what they are
// told to the shell, so no call site changes.
LRESULT CALLBACK mirror_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR which) {
    const LRESULT r = DefSubclassProc(h, msg, wp, lp);
    if (msg == WM_SETTEXT && (which == 0 || which == 2)) {
        Event e{which == 0 ? EventKind::StatusText : EventKind::DataBadge};
        e.text = lp ? reinterpret_cast<const wchar_t*>(lp) : L"";
        if (which == 0) report::status(e.text);
        notify(e);
    } else if (which == 1 && (msg == WM_SHOWWINDOW || msg == PBM_SETPOS || msg == PBM_SETRANGE32 || msg == PBM_SETRANGE)) {
        Event e{EventKind::Busy};
        e.busy = msg == WM_SHOWWINDOW ? wp != FALSE : (GetWindowLongW(h, GWL_STYLE) & WS_VISIBLE) != 0;
        if (!(GetWindowLongW(h, GWL_STYLE) & PBS_MARQUEE)) {
            PBRANGE range{};
            DefSubclassProc(h, PBM_GETRANGE, TRUE, reinterpret_cast<LPARAM>(&range));
            const LRESULT pos = DefSubclassProc(h, PBM_GETPOS, 0, 0);
            if (range.iHigh > range.iLow)
                e.progress = static_cast<float>(pos - range.iLow) / static_cast<float>(range.iHigh - range.iLow);
        }
        notify(e);
    }
    return r;
}

void install_mirrors() {
    if (!g_app) return;
    if (g_app->hwnd_status_label) SetWindowSubclass(g_app->hwnd_status_label, mirror_proc, kMirrorId, 0);
    if (g_app->hwnd_progress) SetWindowSubclass(g_app->hwnd_progress, mirror_proc, kMirrorId, 1);
    if (g_app->hwnd_data_badge) SetWindowSubclass(g_app->hwnd_data_badge, mirror_proc, kMirrorId, 2);

    castlemist::mft::set_redraw_observer([](HWND list, const std::vector<uint32_t>* ids) {
        if (!g_app || list != g_app->hwnd_list) return;
        Event e{EventKind::NamesChanged};
        if (ids) e.base_ids = *ids;
        else e.all = true;
        notify(e);
    });
    castlemist::mft::set_filter_observer([](HWND list, const std::vector<uint32_t>& ids) {
        if (!g_app || list != g_app->hwnd_list) return;
        Event e{EventKind::FilterResult};
        e.base_ids = ids;
        std::sort(e.base_ids.begin(), e.base_ids.end());
        notify(e);
    });
}

HWND filter_combo(int which) {
    if (!g_app) return nullptr;
    return which == 0 ? g_app->hwnd_filter_content : which == 1 ? g_app->hwnd_filter_era : g_app->hwnd_filter_seen;
}

bool command_line_has(const wchar_t* flag) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool found = false;
    for (int i = 1; argv && i < argc && !found; ++i) found = _wcsicmp(argv[i], flag) == 0;
    if (argv) LocalFree(argv);
    return found;
}

constexpr wchar_t kClassicPref[] = L"ClassicShellNextTime";

} // namespace

// ------------------------------------------------------------------ events --

void set_event_sink(EventSink sink) { g_sink = std::move(sink); }

namespace {
std::atomic<uint64_t> g_archive_gen{0};
} // namespace

uint64_t archive_generation() { return g_archive_gen.load(); }
void next_archive_generation() { ++g_archive_gen; }

void notify(const Event& e) {
    if (!g_sink) return;
    Event stamped = e;
    stamped.archive_gen = g_archive_gen.load();
    g_sink(stamped);
}

// ------------------------------------------------------- start and finish --

bool headless_hook_requested() {
    for (const char* hook : {"GW2_SCENE", "GW2_AUDIOTEST", "GW2_PARSETEST", "GW2_VIDEOTEST", "GW2_PIMGTEST",
                             "GW2_AUTOLOAD", "GW2_NPCTEST", "GW2_MAPWIN", "GW2_GALLERY", "GW2_PARTICLES"})
        if (castlemist::core::env::is_set(hook)) return true;
    return false;
}

bool classic_requested() {
    if (command_line_has(L"--classic")) return true;
    if (castlemist::core::env::text("CASTLEMIST_SHELL") == "classic") return true;
    return classic_next_time();
}

bool classic_next_time() { return read_ui_pref_dword(kClassicPref).value_or(0) != 0; }
void set_classic_next_time(bool on) { write_ui_pref_dword(kClassicPref, on ? 1 : 0); }

HWND start_core(HINSTANCE instance, HWND shell_window) {
    prepare_process(instance);
    g_shell = shell_window;
    // The classic menu bar is built first, as the classic startup builds it before its
    // window: WM_CREATE already greys the export items in it.
    g_core_menu = build_menu();
    g_start_embedded = true;
    RECT rc{};
    GetClientRect(shell_window, &rc);
    g_core = CreateWindowExW(0, kMainClassName, L"castlemist", WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0,
                             std::max<LONG>(1, rc.right / 2), std::max<LONG>(1, rc.bottom), shell_window, nullptr,
                             instance, nullptr);
    g_start_embedded = false;
    if (!g_core) return nullptr;

    // The last menu is Help: the classic window's items, and the shell's own around them.
    const HMENU help = GetSubMenu(g_core_menu, GetMenuItemCount(g_core_menu) - 1);
    while (DeleteMenu(help, 0, MF_BYPOSITION)) {}
    for (const Command& c : commands()) {
        if (std::string_view(c.menu) != "Help") continue;
        if (std::string_view(c.id) == "tools.setup" || std::string_view(c.id) == "shell.classic-next" ||
            std::string_view(c.id) == "shell.about")
            AppendMenuW(help, MF_SEPARATOR, 0, nullptr);
        std::wstring title = utf8_to_wide(c.title);
        if (*c.shortcut) title += L"\t" + utf8_to_wide(c.shortcut);
        const auto id = std::string_view(c.id) == "shell.problem-report" ? kProblemReportMenuId
                        : c.legacy_id                                       ? c.legacy_id
                                                                            : c.shell_id;
        AppendMenuW(help, MF_STRING, id, title.c_str());
    }
    check_menu_item(find_command("shell.classic-next")->shell_id, classic_next_time());
    const Command* const bar = find_command("shell.hotbar");
    AppendMenuW(GetSubMenu(g_core_menu, 1), MF_STRING, bar->shell_id, utf8_to_wide(bar->title).c_str());

    sync_theme_menu();
    install_mirrors();
    refresh_theme(g_core);
    theme_embedded_pane(g_core);
    return g_core;
}

void prepare_ahead() {
    castlemist::render::prepare_device();
    castlemist::render::prepare_shaders();
}

bool prepared() { return castlemist::render::device_prepared(); }

bool start_core_view() {
    static int made = 0;
    if (!g_core || !g_app || made == 2) return false;
    ++made == 1 ? start_picture_view(g_core) : start_model_view(g_core);
    return true;
}

void finish_startup(std::function<void()> then) {
    if (!g_core) return;
    apply_command_line(g_core, [then = std::move(then)] {
        startup_autoload(g_core, /*mapwin_hook=*/false);
        then();
    });
}

bool index_build_running() { return castlemist::ui::index_job_running(); }
IndexBuildState index_build_state() { return castlemist::ui::index_build_state(); }
void stop_index_build() { castlemist::ui::cancel_index_build(); }

void request_close() {
    if (g_core && IsWindow(g_core)) PostMessageW(g_core, WM_CLOSE, 0, 0);
}

int shutdown_core() {
    g_sink = nullptr;
    castlemist::mft::set_redraw_observer({});
    castlemist::mft::set_filter_observer({});
    g_core = nullptr;
    return shutdown_tail(0);
}

namespace {
std::wstring text_of(HWND h) {
    if (!h) return {};
    std::wstring s(static_cast<size_t>(GetWindowTextLengthW(h)) + 1, L'\0');
    s.resize(static_cast<size_t>(GetWindowTextW(h, s.data(), static_cast<int>(s.size()))));
    return s;
}
} // namespace

std::wstring status_text() { return g_app ? text_of(g_app->hwnd_status_label) : std::wstring(); }
std::wstring data_badge_text() { return g_app ? text_of(g_app->hwnd_data_badge) : std::wstring(); }
bool busy() { return g_app && g_app->hwnd_progress && (GetWindowLongW(g_app->hwnd_progress, GWL_STYLE) & WS_VISIBLE); }

HWND core_window() { return g_core; }
HMENU core_menu() { return g_core_menu; }

void apply_titlebar(HWND top) { apply_titlebar_theme(top); }

// ----------------------------------------------------------------- layout --

void place_core(const RECT& r) {
    if (!g_core) return;
    const bool same = g_core_placed && EqualRect(&r, &g_core_at);
    if (same && IsWindowVisible(g_core)) return;
    g_core_at = r;
    g_core_placed = true;
    SetWindowPos(g_core, nullptr, r.left, r.top, std::max<LONG>(1, r.right - r.left),
                 std::max<LONG>(1, r.bottom - r.top), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void hide_core() {
    if (g_core && IsWindowVisible(g_core)) ShowWindow(g_core, SW_HIDE);
}

void set_preview_tab(PreviewTab tab) {
    if (!g_app || !g_app->hwnd_tab) return;
    MiddleTab m = MiddleTab::Preview;
    switch (tab) {
    case PreviewTab::Preview: m = MiddleTab::Preview; break;
    case PreviewTab::Structure: m = MiddleTab::Structure; break;
    case PreviewTab::Hex: m = MiddleTab::Decompressed; break;
    case PreviewTab::Raw: m = MiddleTab::Compressed; break;
    }
    if (TabCtrl_GetCurSel(g_app->hwnd_tab) == static_cast<int>(m)) return;
    TabCtrl_SetCurSel(g_app->hwnd_tab, static_cast<int>(m));
    relayout();
}

PreviewTab preview_tab() {
    if (!g_app || !g_app->hwnd_tab) return PreviewTab::Preview;
    switch (static_cast<MiddleTab>(TabCtrl_GetCurSel(g_app->hwnd_tab))) {
    case MiddleTab::Compressed: return PreviewTab::Raw;
    case MiddleTab::Decompressed: return PreviewTab::Hex;
    case MiddleTab::Structure: return PreviewTab::Structure;
    case MiddleTab::Preview: break;
    }
    return PreviewTab::Preview;
}

// ------------------------------------------------------------------ data --

bool archive_loaded() { return g_app && g_app->dat_loaded; }

std::wstring archive_path() {
    if (!archive_loaded()) return {};
    return utf8_to_wide(g_app->data_gw2.file_info.file_path);
}

bool open_archive(const std::wstring& path) { return g_app && g_core && load_dat_path(g_core, path.c_str()); }

std::vector<uint32_t> archive_base_ids(bool sorted) {
    std::vector<uint32_t> out;
    if (!archive_loaded()) return out;
    out.reserve(g_app->data_gw2.mft_base_id_data_list.size());
    for (const auto& e : g_app->data_gw2.mft_base_id_data_list) out.push_back(e.base_id);
    if (!sorted) return out;
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

std::vector<uint32_t> file_ids_of_base(uint32_t base_id) {
    if (!archive_loaded()) return {};
    return get_by_file_id(g_app->data_gw2, base_id);
}

uint32_t base_of_file_id(uint32_t file_id) {
    if (!archive_loaded() || file_id == 0) return 0;
    return get_by_base_id(g_app->data_gw2, file_id);
}

bool index_open() { return g_app && g_app->index_loaded; }

uint64_t readable_index() {
    return index_open() || index_opening() ? castlemist::db::connection_state().connection : 0;
}

std::wstring index_path() { return index_open() ? castlemist::db::path() : std::wstring(); }
std::string template_path() { return castlemist::tpl::source_path(); }
bool index_is_file(const std::wstring& path) { return index_open() && castlemist::db::is_open_file(path); }

bool begin_external_index_build() {
    if (g_app) settle_background_reads();
    if (!index_open() || index_build_active()) return false;
    // As Castlemist's own publish does (file_ops.cpp, start_index_publish): a dating
    // job holds the index open on its own connections, so it is cancelled and kept off.
    hold_asset_ages_for_publish();
    hold_index(true);
    reject_open_index();
    return true;
}

bool end_external_index_build(const std::wstring& path) {
    release_asset_ages_hold();
    hold_index(false);
    if (!g_app || !g_core) return true;
    if (path.empty()) {
        open_index_of_archive(g_core);
        return true;
    }
    std::string error;
    if (!castlemist::db::open(path.c_str(), error)) {
        SetWindowTextW(g_app->hwnd_status_label, (L"The index could not be opened again: " + utf8_to_wide(error)).c_str());
        return false;
    }
    start_open_index(g_core, /*silent=*/true, [] { open_index_of_archive(g_core); });   // another archive may be open now
    return true;
}

bool open_loose_file(const std::wstring& path) { return g_app && g_core && open_loose_file_path(g_core, path.c_str()); }

std::wstring loose_file_path() { return g_app ? g_app->loose_path : std::wstring(); }

MadePreview made_preview() { return g_app ? MadePreview{g_app->made_title, g_app->made_note} : MadePreview{}; }

RowName row_name(uint32_t base_id, bool fetch) {
    RowName out;
    if (!g_app || !g_app->hwnd_list) return out;
    std::wstring text, path;
    const auto tier = castlemist::mft::row_name_of(g_app->hwnd_list, base_id, fetch, text, &path);
    out.text = wide_to_utf8(text);
    out.guess = tier == castlemist::mft::RowNameTier::Guess;
    out.pending = tier == castlemist::mft::RowNameTier::Pending;
    out.folder = tier == castlemist::mft::RowNameTier::Folder;
    if (tier == castlemist::mft::RowNameTier::AssetPath || out.folder) out.path = wide_to_utf8(path);
    return out;
}

std::vector<uint32_t> named_bases() { return base_ids_with_names(); }
Sliced list_named_bases(std::vector<uint32_t>& out) { return list_names(out); }
uint64_t names_epoch() { return castlemist::ui::names_epoch(); }
bool renewing_content_map() { return castlemist::ui::renewing_content_map(); }

std::string viewer_name(const RowName& n) { return n.folder ? std::string() : n.text; }

std::string viewer_name_of_file(uint32_t file_id) {
    const uint32_t base = base_of_file_id(file_id);
    return base ? viewer_name(row_name(base, false)) : std::string();
}

std::vector<uint32_t> name_search(const std::string& text) {
    if (!g_app || !g_app->dat_loaded) return {};
    const std::wstring w = utf8_to_wide(text);
    if (!is_name_query(w)) return {};
    size_t cached = 0;
    std::vector<uint32_t> ids = base_ids_matching_name(name_query_key(w), &cached);
    std::sort(ids.begin(), ids.end());
    return ids;
}

std::vector<uint32_t> name_search_guesses(const std::string& text) {
    if (!g_app || !g_app->dat_loaded) return {};
    const std::wstring w = utf8_to_wide(text);
    return is_name_query(w) ? base_ids_matching_guess(name_query_key(w)) : std::vector<uint32_t>();
}

Sliced search_names(std::string text, std::vector<uint32_t>& names, std::vector<uint32_t>& guesses) {
    if (!g_app || !g_app->dat_loaded) co_return;
    const std::wstring w = utf8_to_wide(text);
    if (!is_name_query(w)) co_return;
    size_t cached = 0;
    co_await find_names(name_query_key(w), names, &cached);
    std::sort(names.begin(), names.end());
    co_await find_guesses(name_query_key(w), guesses);
}

FilterChoices filter_choices(int which) {
    FilterChoices out;
    HWND combo = filter_combo(which);
    if (!combo) return out;
    out.available = (GetWindowLongW(combo, GWL_STYLE) & WS_VISIBLE) != 0;
    const int n = static_cast<int>(SendMessageW(combo, CB_GETCOUNT, 0, 0));
    for (int i = 0; i < n; ++i) {
        const int len = static_cast<int>(SendMessageW(combo, CB_GETLBTEXTLEN, i, 0));
        std::wstring item(static_cast<size_t>(std::max(0, len)) + 1, L'\0');
        SendMessageW(combo, CB_GETLBTEXT, i, reinterpret_cast<LPARAM>(item.data()));
        item.resize(static_cast<size_t>(std::max(0, len)));
        out.items.push_back(wide_to_utf8(item));
    }
    out.current = std::max(0, static_cast<int>(SendMessageW(combo, CB_GETCURSEL, 0, 0)));
    return out;
}

std::string filter_chip_value(const std::string& label, const std::string& item) {
    const std::string prefix = label + ": ";
    return item.starts_with(prefix) ? item.substr(prefix.size()) : item;
}

void set_filter_choice(int which, int index) {
    HWND combo = filter_combo(which);
    if (!combo || !g_app) return;
    SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(std::max(0, index)), 0);
    // The classic search box is not the shell's: its own search is in memory. Empty it,
    // so apply_filters filters by the three combos alone.
    if (g_app->hwnd_search_edit) SetWindowTextW(g_app->hwnd_search_edit, L"");
    apply_filters();
}

bool filters_active() {
    if (!g_app) return false;
    const LRESULT content = g_app->hwnd_filter_content ? SendMessageW(g_app->hwnd_filter_content, CB_GETCURSEL, 0, 0) : 0;
    return content > 0 || age_filter_active();
}

// ------------------------------------------------------------- selection --

void open_entry(uint32_t mft_index) {
    if (!g_app || !g_app->dat_loaded) return;
    on_entry_selected(mft_index);
}

bool has_current_entry() { return g_app && (g_app->has_loaded_entry || g_app->preview_request.in_flight); }
uint32_t current_entry_index() { return g_app ? g_app->current_mft_index : 0; }
ShownEntry shown_entry() {
    if (!g_app) return {archive_generation(), 0, nullptr};
    return {archive_generation(), g_app->current_mft_index, g_app->current_entry().model};
}

EntryFacts current_facts() {
    EntryFacts f;
    if (!g_app) return f;
    const ExtractedEntry& e = g_app->current_entry();
    f.loaded = g_app->has_loaded_entry;
    f.loading = g_app->preview_request.in_flight;
    f.kind = e.kind;
    f.has_model = e.model != nullptr;
    f.star_ok = e.star_field.field.ok();
    f.video_open = castlemist::vid::is_open();
    f.pimg_atlas = e.is_pimg_atlas;
    f.has_clips = !e.audio_clips.empty();
    f.game_view = g_app->bgfx_view_active;
    f.anim = anim_entry_kind();
    f.image_cpu = e.kind == PreviewKind::Image && image_entry_decodable();
    f.text_view = e.kind == PreviewKind::Text;
    f.audio_doc = audio_doc_kind();
    f.anim_doc = anim_doc_kind();
    f.portal = portal_entry_kind();
    f.content_xml = content_xml_view();
    f.content_tree = content_tree_view();
    f.cinematic_doc = cinematic_doc() ? (cinematic_has_movie() ? 2 : 1) : 0;
    f.composite_doc = composite_doc_open();
    f.model_collision_doc = model_collision_doc_kind();
    f.web_doc = static_cast<int>(web_doc_kind());
    f.font_doc = static_cast<int>(font_doc_kind());
    f.material_doc = material_doc_kind();
    f.table_doc = table_doc_kind();
    return f;
}

EntryHeader current_header() {
    EntryHeader h;
    if (!g_app || !g_app->has_loaded_entry) return h;
    const ExtractedEntry& e = g_app->current_entry();
    char buf[160] = "";
    switch (e.kind) {
    case PreviewKind::Image:
        if (e.pimg_paged)  // the preview pixels are a small stand-in: the whole map's size
            std::snprintf(buf, sizeof buf, "%lld x %lld", static_cast<long long>(e.pimg_paged->width()),
                          static_cast<long long>(e.pimg_paged->height()));
        else
            std::snprintf(buf, sizeof buf, "%u x %u", e.preview_width, e.preview_height);
        h.summary = buf;
        h.kind_label = e.preview_format_label;
        break;
    case PreviewKind::Model:
        if (e.model) {
            std::snprintf(buf, sizeof buf, "%zu mesh%s", e.model->meshes.size(), e.model->meshes.size() == 1 ? "" : "es");
            h.summary = buf;
        }
        break;
    case PreviewKind::Audio:
        std::snprintf(buf, sizeof buf, "%zu clip%s", e.audio_clips.size(), e.audio_clips.size() == 1 ? "" : "s");
        h.summary = buf;
        break;
    default:
        break;
    }
    return h;
}

// --------------------------------------------------------------- commands --

bool run_legacy_command(UINT_PTR id) {
    if (!g_core || !IsWindow(g_core)) return false;
    return PostMessageW(g_core, WM_COMMAND, MAKEWPARAM(static_cast<WORD>(id), 0), 0) != FALSE;
}

std::string command_title_now(std::string_view id, std::string_view title) {
    std::string out(title);
    bool on = false;
    if (id == "export.map-sounds") on = map_export_sounds();
    else if (id == "export.stars-3d") on = map_export_stars_3d();
    else if (id == "export.map-everything") on = map_export_everything();
    else if (id == "export.far-copies") on = model_export_far_copies();
    else return out;
    static constexpr std::string_view kBoth = "(on / off)";
    const size_t at = out.find(kBoth);
    if (at != std::string::npos) out.replace(at, kBoth.size(), on ? "(now on)" : "(now off)");
    return out;
}

bool open_map_window_for_current() {
    if (!g_app || !g_app->has_loaded_entry || g_app->current_entry().kind != PreviewKind::Map) return false;
    const std::vector<uint32_t> fids = get_by_file_id(g_app->data_gw2, g_app->current_mft_index + 1);
    if (fids.empty()) return false;
    open_map_window(g_core, fids.front());
    return true;
}

bool base_exists(uint32_t base_id) {
    return archive_loaded() && base_id >= 1 && base_id - 1 < g_app->data_gw2.mft_data_list.size();
}

bool save_model_view(const std::string& bmp_path, RECT& screen_rect) {
    if (!g_app || !g_app->hwnd_model || !IsWindowVisible(g_app->hwnd_model)) return false;
    DeleteFileA(bmp_path.c_str());
    castlemist::render::save_screenshot(bmp_path.c_str());
    if (GetFileAttributesA(bmp_path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    GetWindowRect(g_app->hwnd_model, &screen_rect);
    return true;
}

HWND model_view_window() {
    if (!g_app || !g_app->hwnd_model || !IsWindowVisible(g_app->hwnd_model)) return nullptr;
    return g_app->hwnd_model;
}

bool save_map_view(const std::string& bmp_path, RECT& screen_rect) {
    return save_map_window_view(bmp_path.c_str(), &screen_rect);
}

UINT_PTR track_menu(HMENU menu, int x, int y) {
    if (!menu || !g_core) return 0;
    // The same popup menus the classic menu bar showed, so their checks and greyed items
    // (sync_theme_menu, set_export_enabled) are as before. Owned by the shell's top-level
    // window, which dismisses them like any menu; MainWndProc never handled
    // WM_INITMENUPOPUP. TPM_RETURNCMD: the shell routes the pick (shell_commands.h).
    const BOOL picked = TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, x, y,
                                         g_shell ? g_shell : g_core, nullptr);
    return static_cast<UINT_PTR>(picked);
}

void check_menu_item(UINT_PTR id, bool on) {
    if (g_core_menu) CheckMenuItem(g_core_menu, static_cast<UINT>(id), MF_BYCOMMAND | (on ? MF_CHECKED : MF_UNCHECKED));
}

// ----------------------------------------------------------------- theme --

Palette palette() {
    return Palette{rgb_of(kColBg),     rgb_of(kColPanel),  rgb_of(kColBand),  rgb_of(kColText),  rgb_of(kColSubtle),
                   rgb_of(kColAccent), rgb_of(kColCard),   rgb_of(kColBorder), rgb_of(kColHover), g_theme_is_dark};
}

} // namespace castlemist::ui::shell
