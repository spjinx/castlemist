/// @file
/// @brief Tools > Set up castlemist: a guided first-run setup. Four steps -- the game
///        folder and its Gw2.dat, the struct template, the index, the content map and
///        game names -- each showing where it stands and runnable on its own, plus
///        "Do everything", which runs the ones still needed in order.
///
/// The decisions (each step's state, what to run next, where the game is, where a
/// generated file goes) are pure functions in detail/setup_wizard.h. This file
/// gathers their inputs on the UI thread and runs the steps through what the app
/// already has: the Data status checks judge freshness, File > Build Index DB's
/// worker builds the index (start_index_build), the content-map service and the
/// bulk name download do step 4. Only two pieces of work are this window's own,
/// each on a worker thread: reading a Gw2.dat's file table, and generating the
/// struct template (castlemist::format::generate_struct_template_file).
///
/// Workers post their results to the window (R10): a result still queued when it
/// closes is freed by the close's drain, and a worker that finishes after it posts
/// to nothing and frees its own result. Each opening of the window is a generation;
/// a worker posts only while the generation it started in is open (checked under the
/// lock the close takes), so a job of a closed window never reaches the next one --
/// which shows it as still finishing until it ends. Closing cancels the template
/// generator; an index build keeps going in the main window's status bar, as it would
/// if it had been started from the File menu.
///
/// "Do everything" is pinned to the archive open when it started (archive_generation()):
/// another Gw2.dat opened meanwhile (File > Open) stops it, and its Stop cancels only
/// the jobs it started itself.
///
/// In the browser shell this window is never shown: the shell's own setup window reads
/// and drives its controls (castlemist/ui/shell_dialogs.h). So every control has an id,
/// the window shows itself through present_dialog(), and its questions go through
/// ask(): a message box here, a prompt in the shell's window there, answered later --
/// which is why what follows a question is a continuation.

#include "detail/app_state.h"
#include "detail/dialog_host.h"
#include "detail/posted_result.h"
#include "detail/setup_wizard.h"
#include "detail/setup_locations.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>

#include <shlobj.h>

#include "castlemist/core/text.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/format/template_generator.h"
#include "castlemist/ui/shell_windows.h"

namespace castlemist::ui {
namespace {

namespace fs = std::filesystem;
namespace su = castlemist::ui::setup;

// Preference names under HKCU\Software\castlemist (ui_prefs.cpp).
constexpr wchar_t kPrefNoStartup[] = L"SetupNoStartup";  // DWORD 1: don't open at startup
constexpr wchar_t kPrefGameFolder[] = L"GameFolder";     // the folder the last setup used

const wchar_t* const kStepTitles[su::kStepCount] = {
    L"1. Game folder and Gw2.dat",
    L"2. Struct template (gw2_packfile.json)",
    L"3. Index (gw2_index.db)",
    L"4. Content map and game names (optional)",
};

// ---- the window's controls (UI thread)

struct StepControls {
    HWND title = nullptr, state = nullptr, detail = nullptr, run = nullptr, progress = nullptr;
    su::State shown = su::State::Checking;   ///< whose colour the word has
    const wchar_t* label = nullptr;   ///< the word on show, one of state_label()'s
    std::wstring detail_text, run_text;
};

HWND g_sw_wnd = nullptr;
std::array<StepControls, su::kStepCount> g_ctl;
HWND g_sw_locations = nullptr;
HWND g_sw_browse = nullptr, g_sw_load_json = nullptr, g_sw_bink = nullptr, g_sw_bink_note = nullptr;
HWND g_sw_all = nullptr, g_sw_no_startup = nullptr, g_sw_note = nullptr;
std::wstring g_sw_bink_text, g_sw_all_text;  // what they show, so the timer redraws only changes

// ---- worker results (R10)

// R12: held while a worker posts and while WM_DESTROY clears the target and moves the
// generation on, so no post lands after the close's drain, nor in a later window.
std::mutex g_sw_post_mutex;
HWND g_sw_post_wnd = nullptr;  // guarded by g_sw_post_mutex
uint64_t g_sw_gen = 0;         // guarded by g_sw_post_mutex: bumped when a window opens and closes
uint64_t g_sw_open_gen = 0;    // UI thread: the generation of the window open now
std::atomic<int> g_sw_workers{0};
std::atomic<bool> g_dat_worker_alive{false};
std::atomic<bool> g_tpl_worker_alive{false};

struct DatLoaded {
    uint64_t gen = 0;             // the window generation that started it
    std::wstring path;
    std::unique_ptr<Gw2Dat> dat;  // null on failure
    std::string error;            // ANSI, as std::exception::what() from the dat reader
};

struct TplDone {
    uint64_t gen = 0;
    fs::path out;
    castlemist::format::TemplateGenResult result;
};

template <typename T>
void post_result(UINT msg, T* result) {
    std::lock_guard<std::mutex> lock(g_sw_post_mutex);
    HWND w = g_sw_post_wnd;
    if (!su::post_is_current(result->gen, g_sw_gen, w != nullptr) || !IsWindow(w) ||
        !PostMessageW(w, msg, 0, reinterpret_cast<LPARAM>(result)))
        delete result;
}

void post_progress(uint64_t gen, int permille) {
    std::lock_guard<std::mutex> lock(g_sw_post_mutex);
    HWND w = g_sw_post_wnd;
    if (su::post_is_current(gen, g_sw_gen, w != nullptr) && IsWindow(w))
        PostMessageW(w, WM_APP_SETUP_TPL_PROGRESS, static_cast<WPARAM>(permille), static_cast<LPARAM>(gen));
}

// ---- session state (UI thread)

std::optional<su::GameFolder> g_game;  // picked or detected
uint64_t g_seen_archive_gen = 0;       // the archive g_game was last matched to (follow_open_archive)
bool g_dat_loading = false;
std::wstring g_dat_error;
uint64_t g_dat_archive_gen = 0;        // archive_generation() when the read started
bool g_tpl_running = false;
float g_tpl_progress = 0.0f;
std::wstring g_tpl_error;
std::shared_ptr<std::atomic<bool>> g_tpl_cancel;
uint64_t g_tpl_archive_gen = 0;        // archive_generation() when generation started
fs::path g_tpl_exe_folder;             // the folder whose Gw2-64.exe it reads
size_t g_index_done = 0, g_index_total = 0;
bool g_auto = false;                   // "Do everything" is running
uint64_t g_run_archive_gen = 0;        // the archive the run works on (its own step 1 moves it)
su::RunJobs g_run_jobs;                // what the run itself started: Stop cancels only these
std::array<bool, su::kStepCount> g_tried{};
uint64_t g_settle_need = 0;            // data_status_checks_finished() must reach this
std::array<su::State, su::kStepCount> g_prev{};
bool g_offered_at_startup = false;
// A step is being started. Some starts are synchronous and may show a message box
// (opening an index), whose modal loop runs this window's timer: no other step may
// start from inside it.
bool g_in_step = false;
// Questions of a step waiting for their answer (ask_step): in the shell they are
// answered later, and the step is still being started until then.
int g_step_asks = 0;
// "Do everything" opened the index it found on disk: if that one is stale or refused,
// the run builds instead of opening it again (gather() stops offering it).
bool g_index_open_tried = false;
bool g_bink_inherited = false;         // GW2_BINK_DLL came from the environment castlemist started in

// ---- helpers

bool path_exists(const fs::path& p) {
    std::error_code ec;
    return !p.empty() && fs::exists(p, ec);
}

std::wstring env(const wchar_t* name) {
    wchar_t buf[MAX_PATH * 2] = L"";
    const DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    return (n > 0 && n < std::size(buf)) ? std::wstring(buf, n) : std::wstring();
}

std::wstring reg_string(HKEY root, const wchar_t* key, const wchar_t* value, DWORD view) {
    wchar_t buf[MAX_PATH * 2] = L"";
    DWORD size = sizeof(buf);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ | view, nullptr, buf, &size) != ERROR_SUCCESS) return {};
    return buf;
}

bool same_path(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && !b.empty() && CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

fs::path open_dat_path() {
    if (!g_app || !g_app->dat_loaded) return {};
    return fs::path(castlemist::core::from_ansi(g_app->data_gw2.file_info.file_path));
}

// Where the game may be: the open dat, the folder an earlier setup used, what the
// ArenaNet installer and Steam recorded in the registry, the default install folders.
std::optional<su::GameFolder> detect_game() {
    su::FolderHints h;
    h.open_dat = open_dat_path();
    h.remembered = read_ui_pref_string(kPrefGameFolder);
    for (DWORD view : {static_cast<DWORD>(RRF_SUBKEY_WOW6464KEY), static_cast<DWORD>(RRF_SUBKEY_WOW6432KEY)}) {
        h.registry.push_back(reg_string(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ArenaNet\\Guild Wars 2", L"Path", view));
        const wchar_t* un = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Guild Wars 2";
        h.registry.push_back(reg_string(HKEY_LOCAL_MACHINE, un, L"InstallLocation", view));
        h.registry.push_back(reg_string(HKEY_LOCAL_MACHINE, un, L"DisplayIcon", view));
    }
    const fs::path steam = reg_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", 0);
    if (!steam.empty()) {
        h.steam_libraries.push_back(steam);
        std::ifstream vdf(steam / L"steamapps" / L"libraryfolders.vdf", std::ios::binary);
        if (vdf) {
            std::ostringstream text;
            text << vdf.rdbuf();
            for (const fs::path& lib : su::steam_library_folders(text.str())) h.steam_libraries.push_back(lib);
        }
    }
    for (const wchar_t* var : {L"ProgramFiles", L"ProgramFiles(x86)", L"ProgramW6432"})
        h.program_files.push_back(env(var));
    return su::detect_game_folder(su::game_folder_candidates(h), path_exists);
}

// The exe-relative places the app auto-loads a file from (absolute paths only: the
// working-directory ones depend on how castlemist was started).
std::vector<fs::path> absolute_only(const std::vector<fs::path>& all) {
    std::vector<fs::path> out;
    for (const fs::path& p : all)
        if (p.is_absolute()) out.push_back(p);
    return out;
}

// Where step 2 writes: one of castlemist::tpl::auto_load()'s own candidates, so the
// next start loads what was generated (detail/setup_wizard.h: choose_output).
fs::path template_output() {
    const auto configured = setup_location(SetupLocation::Template);
    if (!configured.empty()) return fs::path(configured);
    std::vector<fs::path> c;
    for (const std::string& s : castlemist::tpl::auto_load_candidates()) c.emplace_back(castlemist::core::from_ansi(s));
    return su::choose_output({}, absolute_only(c), path_exists);
}

// Where step 3 builds: over the index the app has (or refused), else where
// try_autoload_index() looks first.
fs::path index_output() {
    const auto configured = setup_location(SetupLocation::Index);
    if (!configured.empty()) return fs::path(configured);
    fs::path in_use;
    if (castlemist::db::is_open()) in_use = castlemist::db::path();
    else if (g_app) in_use = g_app->rejected_index_path;
    std::vector<fs::path> c;
    for (const std::wstring& s : index_db_candidates()) c.push_back(s);
    return su::choose_output(in_use, absolute_only(c), path_exists);
}

// An index on disk where try_autoload_index() looks that is not open (and was not refused).
std::wstring index_unopened() {
    if (!g_app) return {};
    const auto configured = setup_location(SetupLocation::Index);
    if (!configured.empty()) {
        if (castlemist::db::is_open_file(configured) ||
            same_path(g_app->rejected_index_path, configured))
            return {};
        std::error_code ec;
        return fs::is_regular_file(configured, ec) ? configured : std::wstring{};
    }
    if (g_app->index_loaded || !g_app->rejected_index_path.empty()) return {};
    for (const std::wstring& s : index_db_candidates())
        if (fs::path(s).is_absolute() && path_exists(s)) return fs::path(s).lexically_normal().wstring();
    return {};
}

// A Gw2.dat opened elsewhere (File > Open, a command line) since the window last looked:
// the game folder follows it, the user's latest choice.
void follow_open_archive() {
    const uint64_t now = archive_generation();
    if (now == g_seen_archive_gen) return;
    g_seen_archive_gen = now;
    const fs::path dat = open_dat_path();
    if (!dat.empty()) g_game = su::check_game_folder(dat.parent_path(), path_exists);
}

su::Inputs gather() {
    su::Inputs in;
    in.game = g_game;
    // Rows of a check that began before the open archive was installed are about another
    // archive: treat them as not in yet (Checking), and wait for the check it requested.
    static const std::vector<DataRow> kNone;
    const bool rows_current = data_status_rows_archive_generation() == archive_generation();
    for (const DataRow& r : rows_current ? data_status_rows() : kNone) {
        const std::wstring where = r.path.empty() ? std::wstring() : L" (" + r.path + L")";
        switch (r.item) {
        case DataItem::Dat: in.dat_row = r.state; break;
        case DataItem::Template:
            in.template_row = r.state;
            in.template_detail = r.detail + where;
            break;
        case DataItem::Index:
            in.index_row = r.state;
            in.index_detail = r.detail + where;
            break;
        case DataItem::ContentMap: in.cmap_row = r.state; break;
        case DataItem::Names: in.names_row = r.state; break;
        case DataItem::CheckFailed: in.status_error = r.detail.empty() ? L"unknown error" : r.detail; break;
        case DataItem::NameGuessClues:
        case DataItem::Other: break;
        }
    }
    if (rows_current && in.status_error.empty()) {
        const auto configured_template = setup_location(SetupLocation::Template);
        const auto template_path = castlemist::core::from_ansi(castlemist::tpl::source_path());
        if (!configured_template.empty() && !same_path(configured_template, template_path)) {
            in.template_row = castlemist::db::Freshness::Missing;
            in.template_detail = L"Setup template location: " + configured_template;
        }
        const auto configured_index = setup_location(SetupLocation::Index);
        if (!configured_index.empty() && !same_path(configured_index, castlemist::db::path()) &&
            !castlemist::db::is_open_file(configured_index)) {
            in.index_row = castlemist::db::Freshness::Missing;
            in.index_detail = L"Setup index location: " + configured_index;
        }
    }
    in.dat_open_path = open_dat_path().wstring();
    in.dat_loading = g_dat_loading;
    in.dat_retiring = !g_dat_loading && g_dat_worker_alive.load();
    in.dat_error = g_dat_error;
    in.template_running = g_tpl_running;
    in.template_retiring = !g_tpl_running && g_tpl_worker_alive.load();
    in.template_progress = g_tpl_progress;
    in.template_error = g_tpl_error;
    in.index_running = index_build_active();
    in.index_finishing = in.index_running && !index_build_cancellable();
    in.index_done = g_index_done;
    in.index_total = g_index_total;
    in.index_error = index_build_failure();
    if (!g_index_open_tried) in.index_unopened = index_unopened();
    in.cmap_running = content_map_building();
    in.names_running = names_download_active();
    in.extras_error = names_download_failure();
    in.bink_in_use = env(L"GW2_BINK_DLL");
    return in;
}

void set_note(const std::wstring& s) {
    if (g_sw_note) SetWindowTextW(g_sw_note, s.c_str());
}

// A question of this window. An answer that comes after the window closed (the shell's
// prompts are answered later) is for nothing and is dropped.
void ask(const std::wstring& text, const wchar_t* caption, UINT type, std::function<void(int)> answer) {
    dialog_ask(shell::Dialog::Setup, g_sw_wnd, text, caption, type,
               [gen = g_sw_open_gen, answer = std::move(answer)](int button) {
                   if (g_sw_wnd && gen == g_sw_open_gen) answer(button);
               });
}

// A question asked while a step is being started: no other step starts until it is
// answered (step_busy), as none starts from inside a message box's loop.
void ask_step(const std::wstring& text, const wchar_t* caption, UINT type, std::function<void(int)> answer) {
    ++g_step_asks;
    ask(text, caption, type, [answer = std::move(answer)](int button) {
        --g_step_asks;
        answer(button);
    });
}

bool step_busy() { return g_in_step || g_step_asks > 0; }

// A step just ended: the next "Do everything" decision waits for a Data status check
// that started after it (data_status_checks_started()).
void mark_settle() {
    g_settle_need = data_status_checks_started() + 1;
    request_data_status_refresh();
}

// ---- running the steps

void start_dat_open(const fs::path& dat) {
    if (g_dat_worker_alive.load() || dat.empty()) return;
    g_dat_loading = true;
    g_dat_error.clear();
    g_dat_archive_gen = archive_generation();
    g_dat_worker_alive = true;
    ++g_sw_workers;
    std::thread([dat, gen = g_sw_open_gen]() {
        auto* r = new DatLoaded;
        r->gen = gen;
        r->path = dat.wstring();
        try {
            r->dat = std::make_unique<Gw2Dat>();
            load_dat_file(*r->dat, castlemist::core::to_ansi(r->path));
        } catch (const std::exception& e) {
            r->dat.reset();
            r->error = e.what();
        } catch (...) {
            r->dat.reset();
            r->error = "unexpected error";
        }
        // Not alive before the post: once its result is in, a new read may start.
        g_dat_worker_alive = false;
        post_result(WM_APP_SETUP_DAT_LOADED, r);
        --g_sw_workers;
    }).detach();
}

void on_dat_loaded(std::unique_ptr<DatLoaded> r) {
    if (r->gen != g_sw_open_gen) return;  // another window's (post_result already refuses these)
    g_dat_loading = false;
    if (!r->dat) {
        g_dat_error = L"Could not open " + r->path + L": " + castlemist::core::from_ansi(r->error);
        // With another Gw2.dat still open, step 1 stays Done: say it here too.
        set_note(g_dat_error);
    } else if (archive_generation() != g_dat_archive_gen) {
        // Any install since the read began -- another file, or this one reopened.
        set_note(L"Another Gw2.dat was opened meanwhile (File > Open); it was left open.");
    } else {
        try {
            install_loaded_dat(g_app->hwnd_main, std::move(*r->dat), r->path.c_str());
            // The window's own install: the run carries on with it, and the folder stays.
            g_seen_archive_gen = archive_generation();
            if (g_auto) g_run_archive_gen = archive_generation();
            write_ui_pref_string(kPrefGameFolder, fs::path(r->path).parent_path().wstring());
            set_note(L"Opened " + r->path + L".");
        } catch (const std::exception& e) {
            g_dat_error = L"Could not open " + r->path + L": " + castlemist::core::from_ansi(e.what());
        }
    }
    mark_settle();
}

void generate_template(const fs::path& out);

// Starts the generator, after asking when it would replace a template at a chosen
// location. @p started runs once it has started.
void start_template(std::function<void()> started) {
    if (!g_game || !g_game->has_exe) return;
    if (g_tpl_worker_alive.load()) {
        set_note(L"The last template run is still stopping; try again in a moment.");
        return;
    }
    const fs::path out = template_output();
    if (out.empty()) {
        g_tpl_error = L"No place to write the template to.";
        return;
    }
    if (!setup_location(SetupLocation::Template).empty() && path_exists(out)) {
        const auto question = L"Replace the template at\n" + out.wstring() + L"\nwith a new template from Gw2-64.exe?";
        ask_step(question, L"Castlemist setup", MB_YESNO | MB_DEFBUTTON2, [out, started = std::move(started)](int answer) {
            if (answer != IDYES) {
                set_note(L"Template generation cancelled.");
                return;
            }
            // What the checks above looked at may have changed while the question was open.
            if (!g_game || !g_game->has_exe || g_tpl_running || g_tpl_worker_alive.load()) return;
            generate_template(out);
            if (started) started();
        });
        return;
    }
    generate_template(out);
    if (started) started();
}

void generate_template(const fs::path& out) {
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    g_tpl_cancel = cancel;
    g_tpl_running = true;
    g_tpl_progress = 0.0f;
    g_tpl_error.clear();
    g_tpl_archive_gen = archive_generation();
    g_tpl_exe_folder = g_game->folder;
    g_tpl_worker_alive = true;
    ++g_sw_workers;
    set_note(L"Generating the struct template from " + g_game->exe().wstring() + L" into " + out.wstring() + L"...");
    std::thread([exe = g_game->exe(), out, cancel, gen = g_sw_open_gen]() {
        auto* done = new TplDone;
        done->gen = gen;
        done->out = out;
        int last = -1;
        castlemist::format::TemplateGenOptions opt;
        opt.cancel = cancel.get();
        opt.progress = [&last, gen](float f) {
            const int pm = static_cast<int>(std::clamp(f, 0.0f, 1.0f) * 1000.0f);
            if (pm != last) {
                last = pm;
                post_progress(gen, pm);
            }
        };
        try {
            done->result = castlemist::format::generate_struct_template_file(exe, out, opt);
        } catch (const std::exception& e) {  // documented never to throw; bad_alloc still could
            done->result = {};
            done->result.error = e.what();
        }
        g_tpl_worker_alive = false;
        post_result(WM_APP_SETUP_TPL_DONE, done);
        --g_sw_workers;
    }).detach();
}

void on_template_done(std::unique_ptr<TplDone> d) {
    if (d->gen != g_sw_open_gen) return;  // another window's (post_result already refuses these)
    g_tpl_running = false;
    g_tpl_cancel.reset();
    const castlemist::format::TemplateGenResult& r = d->result;
    if (r.ok && !su::load_generated_template(g_tpl_archive_gen, archive_generation(), g_tpl_exe_folder,
                                             open_dat_path())) {
        // Read from one install's Gw2-64.exe while another's Gw2.dat was opened.
        set_note(L"The struct template was written to " + d->out.wstring() + L" from " +
                 (g_tpl_exe_folder / L"Gw2-64.exe").wstring() + L", but not loaded: another Gw2.dat (" +
                 open_dat_path().wstring() + L") was opened meanwhile. Load it with Load JSON... if both are the "
                 L"same game build.");
    } else if (r.ok) {
        std::string err;
        if (load_template_path(d->out.wstring(), err)) {
            std::wstring msg = L"Struct template written to " + d->out.wstring() + L" (" +
                               std::to_wstring(r.chunk_count) + L" chunk types, " + std::to_wstring(r.type_count) +
                               L" struct types) and loaded.";
            if (!r.warnings.empty())
                msg += L" " + std::to_wstring(r.warnings.size()) + L" warning(s): " + utf8_to_wide(r.warnings.front());
            set_note(msg);
        } else {
            g_tpl_error = L"It was written to " + d->out.wstring() + L" but would not load: " + castlemist::core::from_ansi(err);
        }
    } else if (r.cancelled) {
        set_note(L"Generating the struct template was cancelled; nothing was written.");
    } else {
        g_tpl_error = r.error.empty() ? L"Generating the struct template failed." : utf8_to_wide(r.error);
    }
    mark_settle();
}

void run_extras() {
    const su::Inputs in = gather();
    // A map on disk Data status cannot vouch for (Unknown): it counts once it is shown
    // to be this archive's -- it loads for the bound revision -- and is rebuilt if not.
    bool verified = false;
    if (in.cmap_row == castlemist::db::Freshness::Unknown)
        verified = content_map_usable() && content_map_current() && !castlemist::db::bound_archive().empty();
    const su::ExtrasAction first = su::plan_extras(in.cmap_row, verified);
    if (first == su::ExtrasAction::StampMap) {
        stamp_data_file("content_map", castlemist::db::fingerprint_of(g_app->data_gw2));
        set_note(L"The content map on disk is this Gw2.dat's; it is now recorded as current.");
    } else if (first == su::ExtrasAction::RebuildMap) {
        const wchar_t* why = nullptr;
        switch (rebuild_content_map(g_app->hwnd_main)) {
        case CmapEnsure::NeedDat: why = L"Open Gw2.dat first: the content map is built from it."; break;
        case CmapEnsure::NeedIndex: why = L"Open or build an index first: it lists the content packs."; break;
        case CmapEnsure::InUse: why = L"An export is reading the content map. Try again when it finishes."; break;
        default: break;
        }
        if (why) {
            set_note(why);
            return;
        }
    }
    clear_names_download_failure();
    // Builds the map first when it is not built, then downloads the names (quiet: problems
    // go to the status bar and, through names_download_failure(), to this window).
    download_all_names(g_app->hwnd_main, true);
    request_data_status_refresh();
}

void run_step_now(su::Step step, const su::StepView& v);

// The step button: run the step, or cancel it while it runs.
void run_step(su::Step step, const su::StepView& v) {
    if (step_busy()) return;
    g_in_step = true;
    run_step_now(step, v);
    g_in_step = false;
}

// One "where does the index go" conversation: the archive it is for, and what to do
// with the destination it ends on (the identity shown to the user).
struct IndexAsk {
    fs::path dat;
    uint64_t gen = 0;  // archive_generation() when it began
    std::function<void(const fs::path& out, std::string destination)> build;
    bool unchanged() const { return g_sw_wnd && archive_generation() == gen && !index_build_active(); }
};

// Keep the identity shown to the user. The builder checks it under the destination
// lock, including when publication is deferred because the old index is open.
// Asks until the destination is free, this archive's own, or accepted (then
// IndexAsk::build), or the user stops.
void confirm_index_destination(fs::path out, std::shared_ptr<IndexAsk> conv) {
    const auto cancelled = [] {
        if (g_sw_wnd) set_note(L"Index build cancelled before it started.");
    };
    if (!conv->unchanged()) return cancelled();
    const auto u8 = out.u8string();
    std::string why;
    auto destination = castlemist::db::index_destination_identity(std::string(u8.begin(), u8.end()), why);
    if (!destination) {
        set_note(L"Could not check the destination. " + utf8_to_wide(why));
        return;
    }
    if (destination->empty()) return conv->build(out, std::move(*destination));

    const auto meta = castlemist::db::index_meta(out);
    const auto from = meta.find("dat_path");
    const std::string built_from = from == meta.end() ? std::string{} : from->second;
    if (su::index_owner(true, built_from, conv->dat) == su::IndexOwner::ThisArchive)
        return conv->build(out, std::move(*destination));

    const std::wstring description = built_from.empty()
                                         ? L"with no recorded source archive"
                                         : L"with recorded source archive\n" + utf8_to_wide(built_from);
    const std::wstring message = out.wstring() + L"\nalready holds an index " + description +
                                 L".\n\nBuilding for " + conv->dat.wstring() + L" here replaces it.\n\n"
                                 L"Yes: replace it.\nNo: choose another destination.\nCancel: stop.";
    ask_step(message, L"castlemist", MB_ICONWARNING | MB_YESNOCANCEL | MB_DEFBUTTON3,
             [out, conv, cancelled, destination = std::move(*destination)](int answer) mutable {
                 if (!conv->unchanged()) return;
                 if (answer == IDYES) return conv->build(out, std::move(destination));
                 if (answer != IDNO) return cancelled();

                 wchar_t pick[MAX_PATH] = L"gw2_index.db";
                 const std::wstring dir = out.parent_path().wstring();
                 OPENFILENAMEW sfn{};
                 sfn.lStructSize = sizeof(sfn);
                 sfn.hwndOwner = dialog_owner(shell::Dialog::Setup, g_sw_wnd);
                 sfn.lpstrFilter = L"Index database (*.db)\0*.db\0All Files\0*.*\0";
                 sfn.lpstrFile = pick;
                 sfn.nMaxFile = MAX_PATH;
                 sfn.lpstrInitialDir = dir.c_str();
                 sfn.lpstrTitle = L"Save the new index as";
                 sfn.lpstrDefExt = L"db";
                 sfn.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                 // The picker's loop runs this window's timer: still a step being started.
                 ++g_step_asks;
                 const bool picked = GetSaveFileNameW(&sfn) != FALSE;
                 if (g_step_asks > 0) --g_step_asks;
                 if (!picked) return cancelled();
                 confirm_index_destination(pick, std::move(conv));
             });
}

void run_step_now(su::Step step, const su::StepView& v) {
    if (v.recheck) {
        // Data status's last check failed: check again rather than run the step blind.
        set_note(L"Checking again...");
        mark_settle();
        return;
    }
    switch (step) {
    case su::Step::Game: {
        fs::path dat = g_game && g_game->has_dat ? g_game->dat() : open_dat_path();
        start_dat_open(dat);
        break;
    }
    case su::Step::Template:
        if (v.cancellable) {
            if (g_tpl_cancel) g_tpl_cancel->store(true);
            set_note(L"Cancelling...");
        } else {
            start_template([] {
                if (g_auto) g_run_jobs.template_gen = true;
            });
        }
        break;
    case su::Step::Index: {
        if (v.cancellable) {
            cancel_index_build();
            set_note(L"Cancelling the index build; building again resumes it.");
            break;
        }
        const std::wstring unopened = index_unopened();
        if (v.state == su::State::Missing && !unopened.empty() && !g_index_open_tried) {
            if (g_auto) g_index_open_tried = true;
            load_index_path(g_app->hwnd_main, unopened.c_str());
            mark_settle();
            break;
        }
        auto conv = std::make_shared<IndexAsk>();
        conv->dat = open_dat_path();
        conv->gen = archive_generation();
        conv->build = [](const fs::path& out, std::string destination) {
            std::error_code ec;
            fs::create_directories(out.parent_path(), ec);
            clear_index_build_failure();
            g_index_done = g_index_total = 0;
            if (start_index_build(g_app->hwnd_main, open_dat_path().wstring(), out.wstring(),
                                  /*open_when_done=*/true, std::optional<std::string>(std::move(destination)))) {
                if (g_auto) g_run_jobs.index_build = true;
                set_note(L"Building the index into " + out.wstring() +
                         L". It keeps going if this window is closed (progress in the status bar).");
            }
        };
        confirm_index_destination(index_output(), std::move(conv));
        break;
    }
    case su::Step::Extras: run_extras(); break;
    }
}

// ---- drawing

COLORREF state_colour(su::State s) {
    switch (s) {
    case su::State::Done: return RGB(0x3F, 0xB9, 0x50);
    case su::State::Stale: return RGB(0xE3, 0x9B, 0x22);
    case su::State::Missing:
    case su::State::Failed: return RGB(0xE5, 0x53, 0x4B);
    case su::State::Running: return kColAccent;
    case su::State::Optional:
    case su::State::Checking: break;
    }
    return kColSubtle;
}

void set_text_if(HWND w, std::wstring& cache, const std::wstring& text) {
    if (!w || cache == text) return;
    cache = text;
    SetWindowTextW(w, text.c_str());
}

std::wstring bink_line(const su::Inputs& in) {
    // The configured path: the video player loads (or refuses, or falls back from) it
    // only when a video plays.
    if (!in.bink_in_use.empty())
        return L"Videos: played with " + in.bink_in_use +
               (g_bink_inherited ? L". GW2_BINK_DLL, set outside castlemist, says so at every start." : L".");
    if (!in.game) return {};
    if (in.game->bink.empty())
        return L"Videos: movies do not play, as your game folder has no bink2w64.dll. All else works. The user "
               L"guide tells more on its page \"Cinematics\". " + shell::menu_place_w("shell.about") + L" shows where the guide is.";
    return L"Videos: the game folder has " + in.game->bink.wstring() +
           L". \"Use for videos\" lets castlemist play movies with it. Nothing is copied.";
}

void auto_step(const std::array<su::StepView, su::kStepCount>& views);

void refresh_view() {
    if (!g_sw_wnd || !g_app) return;
    follow_open_archive();
    // A job the run started that has ended is no longer its own: a later one (a build
    // from the File menu, say) must not be cancelled by Stop.
    if (!g_tpl_running) g_run_jobs.template_gen = false;
    if (!index_build_active()) g_run_jobs.index_build = false;
    const su::Inputs in = gather();
    const auto views = su::evaluate(in);
    for (int i = 0; i < su::kStepCount; ++i) {
        StepControls& c = g_ctl[static_cast<size_t>(i)];
        const su::StepView& v = views[static_cast<size_t>(i)];
        // A step that stopped running ends a stretch of work: let Data status catch up.
        if (g_prev[static_cast<size_t>(i)] == su::State::Running && v.state != su::State::Running) mark_settle();
        g_prev[static_cast<size_t>(i)] = v.state;
        const su::State colour = v.not_open ? su::State::Stale : v.state;   // nothing is wrong: not in red
        if (const wchar_t* label = su::state_label(v); c.shown != colour || c.label != label) {
            c.shown = colour;
            c.label = label;
            SetWindowTextW(c.state, label);
            InvalidateRect(c.state, nullptr, TRUE);
        }
        set_text_if(c.detail, c.detail_text, v.detail);
        set_text_if(c.run, c.run_text, v.action.empty() ? std::wstring(L"Nothing to do") : v.action);
        // While Do everything runs, it alone starts and stops steps (Stop ends it).
        EnableWindow(c.run, !g_auto && v.can_run && !v.action.empty());
        if (c.progress) {
            ShowWindow(c.progress, v.progress >= 0 ? SW_SHOW : SW_HIDE);
            if (v.progress >= 0) SendMessageW(c.progress, PBM_SETPOS, static_cast<WPARAM>(v.progress), 0);
        }
    }
    EnableWindow(g_sw_browse, !g_auto);
    EnableWindow(g_sw_load_json, !g_auto);
    EnableWindow(g_sw_locations, !g_auto && !g_tpl_running && !index_build_active());
    const bool offer_bink = in.game && !in.game->bink.empty() && !same_path(in.bink_in_use, in.game->bink.wstring());
    ShowWindow(g_sw_bink, offer_bink ? SW_SHOW : SW_HIDE);
    set_text_if(g_sw_bink_note, g_sw_bink_text, bink_line(in));
    set_text_if(g_sw_all, g_sw_all_text, g_auto ? L"Stop" : L"Do everything");
    auto_step(views);
}

void auto_step(const std::array<su::StepView, su::kStepCount>& views) {
    if (!g_auto || step_busy()) return;
    if (archive_generation() != g_run_archive_gen) {
        // Another Gw2.dat was opened (File > Open): the run's steps were for the other.
        g_auto = false;
        g_run_jobs = {};
        set_note(L"Stopped: another Gw2.dat was opened while Do everything ran. Click Do everything to set up the "
                 L"one open now.");
        set_text_if(g_sw_all, g_sw_all_text, L"Do everything");
        return;
    }
    const bool settling = data_status_checks_finished() < g_settle_need ||
                          data_status_rows_archive_generation() != archive_generation();
    const su::AutoNext n = su::next_auto_step(views, g_tried, settling);
    const size_t i = static_cast<size_t>(n.step);
    switch (n.kind) {
    case su::AutoKind::Wait: return;
    case su::AutoKind::Run:
        // Opening an index found on disk is not the step's one try: if that index turns
        // out stale, the run still builds one (g_index_open_tried).
        if (!(n.step == su::Step::Index && views[i].action == L"Open index")) g_tried[i] = true;
        run_step(n.step, views[i]);
        return;
    case su::AutoKind::Finished:
        g_auto = false;
        g_run_jobs = {};
        set_note(L"Everything is set up.");
        break;
    case su::AutoKind::Stopped:
        g_auto = false;
        g_run_jobs = {};
        set_note(std::wstring(L"Stopped at ") + kStepTitles[i] + L": " + su::state_label(views[i]) +
                 L". See its line above; run it again, or fix it by hand and click Do everything again.");
        break;
    }
    set_text_if(g_sw_all, g_sw_all_text, L"Do everything");
}

void start_auto() {
    g_auto = true;
    g_tried = {};
    g_run_jobs = {};
    g_run_archive_gen = archive_generation();
    g_index_open_tried = false;
    // A failure from before this run is tried again.
    g_dat_error.clear();
    g_tpl_error.clear();
    clear_index_build_failure();
    clear_names_download_failure();
    set_note(L"Running the steps that are still needed, in order...");
    // The first decision waits for a check that starts now: the rows in hand may predate
    // what changed since (a dat opened, a file built elsewhere).
    mark_settle();
    refresh_view();
}

void stop_auto() {
    const su::StopPlan plan = su::plan_stop(g_run_jobs, gather());
    g_auto = false;
    g_run_jobs = {};
    if (plan.cancel_template && g_tpl_cancel) g_tpl_cancel->store(true);
    if (plan.cancel_index) cancel_index_build();
    set_note(plan.note);
    refresh_view();
}

void browse_game_folder(HWND owner) {
    BROWSEINFOW bi{};
    bi.hwndOwner = owner;
    bi.lpszTitle = L"Pick the Guild Wars 2 folder (the one with Gw2.dat and Gw2-64.exe):";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t folder[MAX_PATH] = L"";
    const bool ok = SHGetPathFromIDListW(pidl, folder);
    CoTaskMemFree(pidl);
    if (!ok) return;
    su::GameFolder g = su::check_game_folder(folder, path_exists);
    if (!g.has_dat) {
        set_note(std::wstring(folder) + L" has no Gw2.dat. Pick the folder Guild Wars 2 is installed in.");
        return;
    }
    g_game = g;
    g_dat_error.clear();
    write_ui_pref_string(kPrefGameFolder, g.folder.wstring());
    set_note(L"Game folder: " + g.folder.wstring() + (g.has_exe ? L"." : L" (no Gw2-64.exe: step 2 needs it)."));
    refresh_view();
}

void use_game_bink() {
    if (!g_game || g_game->bink.empty()) return;
    const std::wstring dll = g_game->bink.wstring();
    std::error_code ec;
    if (!fs::is_regular_file(g_game->bink, ec)) {
        set_note(dll + L" is not a file castlemist can use.");
        return;
    }
    set_setup_location(SetupLocation::Bink, dll);
    SetEnvironmentVariableW(L"GW2_BINK_DLL", dll.c_str());
    std::wstring note = L"Videos are configured to use " + dll + L", where it is. If a video was already played (or "
                        L"tried) in this session, restart castlemist for it to take effect.";
    if (g_bink_inherited)
        note += L" This is for this session only: GW2_BINK_DLL is set outside castlemist, and that one is used "
                L"again at the next start.";
    set_note(note);
    refresh_view();
}

void apply_bink_preference() {
    if (g_bink_inherited) return;
    const std::wstring dll = setup_location(SetupLocation::Bink);
    std::error_code error;
    SetEnvironmentVariableW(L"GW2_BINK_DLL", fs::is_regular_file(dll, error) ? dll.c_str() : nullptr);
}

void choose_setup_locations(HWND hwnd) {
    if (g_auto || g_tpl_running || index_build_active()) return;
    const auto previous_template = setup_location(SetupLocation::Template);
    const auto previous_index = setup_location(SetupLocation::Index);
    const auto previous_bink = setup_location(SetupLocation::Bink);
    // Runs once changed locations were saved: at once in the classic dialog box, when
    // its Save is clicked in the shell's editor.
    edit_setup_locations(hwnd, [=, gen = g_sw_open_gen] {
        if (!g_sw_wnd || gen != g_sw_open_gen) return;
        const auto template_path = setup_location(SetupLocation::Template);
        if (template_path != previous_template) {
            g_tpl_error.clear();
            std::error_code error;
            if (fs::is_regular_file(template_path, error)) {
                std::string why;
                if (!load_template_path(template_path, why)) g_tpl_error = castlemist::core::from_ansi(why);
            }
        }
        if (previous_index != setup_location(SetupLocation::Index)) {
            g_index_open_tried = false;
            clear_index_build_failure();
        }
        const bool bink_changed = previous_bink != setup_location(SetupLocation::Bink);
        if (bink_changed) apply_bink_preference();
        set_note(bink_changed ? L"Locations saved. If video was already used, restart Castlemist to switch runtimes."
                              : L"Setup locations saved.");
        mark_settle();
        refresh_view();
    });
}

void request_close(HWND hwnd) {
    if (!g_tpl_running) {
        DestroyWindow(hwnd);
        return;
    }
    ask(L"The struct template is still being generated.\n\nClose this window and cancel it?", L"castlemist",
        MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2, [hwnd](int answer) {
            if (answer == IDYES) DestroyWindow(hwnd);
        });
}

LRESULT CALLBACK SetupWndProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_COMMAND: {
        const UINT_PTR id = LOWORD(wparam);
        // While Do everything runs, it alone starts and stops steps (the buttons are
        // disabled too; this also covers a click queued before they were).
        const bool manual = (id >= ID_SW_RUN_FIRST && id < ID_SW_RUN_FIRST + su::kStepCount) || id == ID_SW_BROWSE ||
                            id == ID_SW_LOAD_JSON;
        if (manual && g_auto) return 0;
        if (id >= ID_SW_RUN_FIRST && id < ID_SW_RUN_FIRST + su::kStepCount) {
            const auto views = su::evaluate(gather());
            const size_t i = static_cast<size_t>(id - ID_SW_RUN_FIRST);
            if (views[i].can_run) run_step(static_cast<su::Step>(i), views[i]);
            refresh_view();
            return 0;
        }
        switch (id) {
        case ID_SW_BROWSE: browse_game_folder(dialog_owner(shell::Dialog::Setup, hwnd)); return 0;
        case ID_SW_LOAD_JSON:
            SendMessageW(g_app->hwnd_main, WM_COMMAND, ID_FILE_LOAD_TEMPLATE, 0);
            mark_settle();
            return 0;
        case ID_SW_BINK: use_game_bink(); return 0;
        case ID_SW_LOCATIONS: choose_setup_locations(hwnd); return 0;
        case ID_SW_ALL:
            if (g_auto) stop_auto();
            else start_auto();
            return 0;
        case ID_SW_NO_STARTUP:
            write_ui_pref_dword(kPrefNoStartup,
                                SendMessageW(g_sw_no_startup, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1u : 0u);
            return 0;
        case ID_SW_STATUS: open_data_status_dialog(g_app->hwnd_main); return 0;
        case ID_SW_CLOSE: request_close(hwnd); return 0;
        }
        break;
    }
    case WM_TIMER:
        if (wparam == TIMER_SW_REFRESH) refresh_view();
        return 0;
    case WM_APP_SETUP_DAT_LOADED:
        on_dat_loaded(std::unique_ptr<DatLoaded>(reinterpret_cast<DatLoaded*>(lparam)));
        refresh_view();
        return 0;
    case WM_APP_SETUP_TPL_PROGRESS:
        if (static_cast<uint64_t>(lparam) == g_sw_open_gen) g_tpl_progress = static_cast<float>(wparam) / 1000.0f;
        return 0;
    case WM_APP_SETUP_TPL_DONE:
        on_template_done(std::unique_ptr<TplDone>(reinterpret_cast<TplDone*>(lparam)));
        refresh_view();
        return 0;
    case WM_CTLCOLORSTATIC: {
        HDC dc = reinterpret_cast<HDC>(wparam);
        HWND ctl = reinterpret_cast<HWND>(lparam);
        COLORREF fg = kColText;
        for (const StepControls& c : g_ctl) {
            if (ctl == c.state) fg = state_colour(c.shown);
            else if (ctl == c.detail) fg = kColSubtle;
        }
        if (ctl == g_sw_bink_note) fg = kColSubtle;
        SetTextColor(dc, fg);
        SetBkColor(dc, kColBg);
        return reinterpret_cast<LRESULT>(theme_brush(kColBg));
    }
    case WM_CLOSE: request_close(hwnd); return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_SW_REFRESH);
        dialog_destroyed(shell::Dialog::Setup);
        g_step_asks = 0;
        // The generator stops at its next check; its result then goes nowhere. An index
        // build is the main window's and carries on there.
        if (g_tpl_cancel) g_tpl_cancel->store(true);
        // R10: no worker posts here from now on, nor (a new generation) in a later
        // window; results already queued are freed.
        {
            std::lock_guard<std::mutex> lock(g_sw_post_mutex);
            g_sw_post_wnd = nullptr;
            ++g_sw_gen;
        }
        drain_posted<DatLoaded>(hwnd, WM_APP_SETUP_DAT_LOADED);
        drain_posted<TplDone>(hwnd, WM_APP_SETUP_TPL_DONE);
        {
            MSG m;  // progress carries no payload
            while (take_posted(m, hwnd, WM_APP_SETUP_TPL_PROGRESS, WM_APP_SETUP_TPL_PROGRESS)) {}
        }
        g_sw_locations = nullptr;
        g_sw_wnd = g_sw_browse = g_sw_load_json = g_sw_bink = g_sw_bink_note = g_sw_all = g_sw_no_startup =
            g_sw_note = nullptr;
        g_sw_bink_text.clear();
        g_sw_all_text.clear();
        g_ctl = {};
        g_index_open_tried = false;
        g_auto = false;
        g_run_jobs = {};
        g_dat_loading = false;
        g_tpl_running = false;
        g_tpl_cancel.reset();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

} // namespace

int setup_wizard_tone(int control_id) {
    if (control_id == ID_SW_BINK_NOTE) return 5;
    const int state = control_id - ID_SW_STATE_FIRST, detail = control_id - ID_SW_DETAIL_FIRST;
    if (detail >= 0 && detail < su::kStepCount) return 5;
    if (state < 0 || state >= su::kStepCount) return 0;
    switch (g_ctl[static_cast<size_t>(state)].shown) {  // as state_colour()
    case su::State::Done: return 1;
    case su::State::Stale: return 2;
    case su::State::Missing:
    case su::State::Failed: return 3;
    case su::State::Running: return 4;
    case su::State::Optional:
    case su::State::Checking: break;
    }
    return 5;
}

void open_setup_wizard(HWND owner) {
    if (g_sw_wnd) {
        present_dialog(shell::Dialog::Setup, g_sw_wnd);
        request_data_status_refresh();
        return;
    }
    static bool registered = false;
    if (!registered) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = SetupWndProc;
        wc.hInstance = g_hinstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = theme_brush(kColBg);
        wc.lpszClassName = L"Gw2SetupWnd";
        RegisterClassW(&wc);
        registered = true;
    }
    const int W = 880, H = 610;
    g_sw_wnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"Gw2SetupWnd", L"Set up castlemist",
                               WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU, CW_USEDEFAULT, CW_USEDEFAULT, W, H, owner,
                               nullptr, g_hinstance, nullptr);
    if (!g_sw_wnd) return;
    {
        std::lock_guard<std::mutex> lock(g_sw_post_mutex);
        g_sw_post_wnd = g_sw_wnd;
        g_sw_open_gen = ++g_sw_gen;
    }

    HFONT font = g_ui_font ? g_ui_font : reinterpret_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    HFONT bold = g_ui_font_bold ? g_ui_font_bold : font;
    auto mk = [&](const wchar_t* cls, const wchar_t* txt, DWORD style, int x, int y, int w, int h, UINT_PTR id,
                  HFONT f = nullptr) {
        HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style, x, y, w, h, g_sw_wnd,
                                 reinterpret_cast<HMENU>(id), g_hinstance, nullptr);
        SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f ? f : font), TRUE);
        return c;
    };

    mk(L"STATIC",
       L"Castlemist reads your own game files. \"Do everything\" runs all the steps that are still needed. You can "
       L"also run one step at a time. Only step 4 goes online: it gets names from the game's official web service.",
       SS_LEFT, 12, 10, W - 44, 36, ID_SW_INTRO);

    const int kBlock = 104, kTop = 54, kButtonX = W - 214, kDetailW = W - 260;
    for (int i = 0; i < su::kStepCount; ++i) {
        const int y = kTop + i * kBlock;
        StepControls& c = g_ctl[static_cast<size_t>(i)];
        const UINT_PTR n = static_cast<UINT_PTR>(i);
        c.title = mk(L"STATIC", kStepTitles[i], SS_LEFT, 12, y, 400, 20, ID_SW_TITLE_FIRST + n, bold);
        c.state = mk(L"STATIC", su::state_label(su::State::Checking), SS_LEFT, 420, y, 160, 20, ID_SW_STATE_FIRST + n,
                     bold);
        c.detail = mk(L"STATIC", L"", SS_LEFT, 28, y + 22, kDetailW, 52, ID_SW_DETAIL_FIRST + n);
        c.run = mk(L"BUTTON", L"", BS_PUSHBUTTON, kButtonX, y + 16, 180, 28, ID_SW_RUN_FIRST + i);
        c.shown = su::State::Checking;
        if (i == static_cast<int>(su::Step::Template) || i == static_cast<int>(su::Step::Index)) {
            c.progress = mk(PROGRESS_CLASSW, L"", 0, 28, y + 78, kDetailW, 10, ID_SW_PROGRESS_FIRST + n);
            SendMessageW(c.progress, PBM_SETRANGE32, 0, 1000);
            ShowWindow(c.progress, SW_HIDE);
        }
    }
    g_sw_browse = mk(L"BUTTON", L"Browse...", BS_PUSHBUTTON, kButtonX, kTop + 48, 180, 26, ID_SW_BROWSE);
    g_sw_load_json =
        mk(L"BUTTON", L"Load JSON...", BS_PUSHBUTTON, kButtonX, kTop + kBlock + 48, 180, 26, ID_SW_LOAD_JSON);
    g_sw_bink = mk(L"BUTTON", L"Use for videos", BS_PUSHBUTTON, kButtonX, kTop + 3 * kBlock + 48, 180, 26, ID_SW_BINK);
    g_sw_bink_note =
        mk(L"STATIC", L"", SS_LEFT | SS_ENDELLIPSIS, 28, kTop + 3 * kBlock + 76, kDetailW, 18, ID_SW_BINK_NOTE);

    const int yNote = kTop + su::kStepCount * kBlock + 4;
    g_sw_note = mk(L"STATIC", L"", SS_LEFT, 12, yNote, W - 44, 36, ID_SW_NOTE);
    g_sw_no_startup = mk(L"BUTTON", L"Don't open this at startup", BS_AUTOCHECKBOX, 12, H - 76, 230, 22,
                         ID_SW_NO_STARTUP);
    SendMessageW(g_sw_no_startup, BM_SETCHECK, read_ui_pref_dword(kPrefNoStartup).value_or(0) ? BST_CHECKED : BST_UNCHECKED,
                 0);
    g_sw_locations = mk(L"BUTTON", L"Locations...", BS_PUSHBUTTON, 252, H - 80, 120, 28, ID_SW_LOCATIONS);
    g_sw_all = mk(L"BUTTON", L"Do everything", BS_PUSHBUTTON, W - 384, H - 80, 140, 28, ID_SW_ALL);
    mk(L"BUTTON", L"Data status...", BS_PUSHBUTTON, W - 238, H - 80, 120, 28, ID_SW_STATUS);
    mk(L"BUTTON", L"Close", BS_PUSHBUTTON, W - 112, H - 80, 80, 28, ID_SW_CLOSE);
    refresh_theme(g_sw_wnd);

    // Found by detection, or kept from the last time the window was open this session.
    if (!g_game || !path_exists(g_game->folder)) g_game = detect_game();
    else g_game = su::check_game_folder(g_game->folder, path_exists);
    // A Gw2.dat opened elsewhere since the window last saw one: the folder follows it.
    follow_open_archive();
    g_prev = {};
    g_settle_need = 0;
    refresh_view();
    present_dialog(shell::Dialog::Setup, g_sw_wnd);
    SetTimer(g_sw_wnd, TIMER_SW_REFRESH, 400, nullptr);
    request_data_status_refresh();
}

void maybe_offer_setup_at_startup(HWND owner) {
    if (g_offered_at_startup || !g_app) return;
    g_offered_at_startup = true;
    const bool dismissed = read_ui_pref_dword(kPrefNoStartup).value_or(0) != 0;
    // The loader's own verdict: a file it would skip (unreadable JSON, a folder by that
    // name) is no template. Asked only when nothing else answers, since it parses the file.
    const bool template_loaded = !dismissed && !g_app->dat_loaded && !g_app->index_loaded &&
                                 castlemist::tpl::get_or_auto_load() != nullptr;
    if (su::should_offer_at_startup(dismissed, g_app->dat_loaded, g_app->index_loaded, template_loaded))
        open_setup_wizard(owner);
}

void apply_saved_bink_dll() {
    g_bink_inherited = !env(L"GW2_BINK_DLL").empty();
    apply_bink_preference();
}

void setup_wizard_index_progress(size_t done, size_t total) {
    g_index_done = done;
    g_index_total = total;
}

void setup_wizard_data_status_changed() { refresh_view(); }

bool setup_wizard_wait_workers(int ms) {
    const DWORD until = GetTickCount() + static_cast<DWORD>(std::max(0, ms));
    while (g_sw_workers.load() > 0) {
        if (static_cast<LONG>(GetTickCount() - until) >= 0) return false;
        Sleep(10);
    }
    return true;
}

} // namespace castlemist::ui
