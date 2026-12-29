/// @file
/// @brief The browser shell: castlemist.exe's main window (shell_app.h,
///        castlemist/shell/application.h).
///
/// The Slint window shows the category tree, the list, the preview header and the
/// status bar. The classic window (every preview surface, the info pane, every
/// tool and dialog) is its child, kept exactly over the preview pane's body. The
/// two meet only at castlemist/ui/shell_bridge.h: this file asks it for names,
/// filters and the entry on show, sends it commands, and handles its events.
///
/// The classic window is *bare* (castlemist/ui/shell_controls.h): only its viewer
/// surface shows, and every viewer control and the info inspector are the shell's
/// own (ui/viewer.slint), driving the classic controls through the bridge.
///
/// Airspace: a Slint element cannot draw over a native child window. So the menus
/// (and the choice lists of the viewer controls) are native popup menus (they open
/// over everything), and while a Slint overlay (palette, about, shortcuts) is open
/// the classic pane is hidden.
///
/// Keyboard: Slint sees keys only while its own window has the focus. Keys typed
/// while a classic control has it pass a thread message hook first, which runs the
/// shell's shortcuts; a click on the Slint part takes the focus back.

#include "shell_app.h"

#include "shell_dialogs.h"
#include "shell_tools.h"
#include "shell_anim.h"
#include "shell_pane_viewers.h"
#include "shell_audio.h"
#include "shell_anim_docs.h"
#include "shell_content.h"
#include "shell_content_tree.h"
#include "shell_portal.h"
#include "shell_cinematic.h"
#include "shell_composite.h"
#include "shell_font.h"
#include "shell_model_collision.h"
#include "shell_web.h"
#include "shell_material.h"
#include "shell_model_facts.h"
#include "shell_model_parts.h"
#include "shell_model_shapes.h"
#include "shell_model_play.h"
#include "shell_similar.h"
#include "shell_tables.h"
#include "shell_popups.h"
#include "shell_cli.h"
#include "shell_win32.h"
#include "tool_windows.h"

#include "castlemist/db/index_db.h"
#include "castlemist/ripper/avatar_manifest.h"
#include "castlemist/ui/list_anchor.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/shell/application.h"

#include <commctrl.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <string_view>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

App* g_app_instance = nullptr;
HHOOK g_key_hook = nullptr;
/// How long a GPU renderer may take to present its first frame.
constexpr auto kFirstFrameBudget = std::chrono::seconds(6);
constexpr UINT_PTR kTopSubclassId = 0x5354;  // 'ST'

double ms_since(Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); }

slint::SharedString ss(const std::string& s) { return slint::SharedString(std::string_view(s)); }
slint::SharedString ss(std::string_view s) { return slint::SharedString(s); }
std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

slint::Color rgb(uint32_t c) {
    return slint::Color::from_rgb_uint8(static_cast<uint8_t>(c >> 16), static_cast<uint8_t>(c >> 8), static_cast<uint8_t>(c));
}

const std::shared_ptr<const std::vector<uint32_t>>& no_ids() {
    static const auto empty = std::make_shared<const std::vector<uint32_t>>();
    return empty;
}

/// The chord a key message makes, when it could be one of the shell's shortcuts:
/// Ctrl or Alt with a letter or digit, Alt with an arrow, or F1.
bool chord_of_key(WPARAM vk, cm::KeyChord& out) {
    out.ctrl = GetKeyState(VK_CONTROL) < 0;
    out.shift = GetKeyState(VK_SHIFT) < 0;
    out.alt = GetKeyState(VK_MENU) < 0;
    if (out.ctrl && out.alt) return false;  // AltGr: typing, not a shortcut
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        if (!out.ctrl && !out.alt) return false;
        out.key = std::string(1, static_cast<char>(vk));
        return true;
    }
    if (vk == VK_LEFT || vk == VK_RIGHT) {
        if (!out.alt) return false;
        out.key = vk == VK_LEFT ? "Left" : "Right";
        return true;
    }
    if (vk == VK_F1) {
        out.key = "F1";
        return true;
    }
    return false;
}

// Keys on their way to a classic control (the preview, the info pane): the shell's
// shortcuts work there too. Tool windows (Map Window, Particle Browser, dialogs) are
// not children of the classic pane, so their keys are never touched.
LRESULT CALLBACK key_hook(int code, WPARAM wp, LPARAM lp) {
    if (code == HC_ACTION && wp == PM_REMOVE) {
        MSG* m = reinterpret_cast<MSG*>(lp);
        App* a = g_app_instance;
        if (a && a->core_ready && !a->quitting && (m->message == WM_KEYDOWN || m->message == WM_SYSKEYDOWN)) {
            const HWND core = cm::core_window();
            if (core && (m->hwnd == core || IsChild(core, m->hwnd))) {
                cm::KeyChord chord;
                if (chord_of_key(m->wParam, chord) && a->on_chord(chord)) m->message = WM_NULL;
            }
        }
    }
    return CallNextHookEx(nullptr, code, wp, lp);
}

// A click on the Slint part while a classic control has the keyboard focus: Windows
// leaves the focus where it is (the click was on the parent), so take it back, or the
// list and the search box would not get the keys.
LRESULT CALLBACK top_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
    switch (msg) {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(h, top_proc, id);
        break;
    case WM_PAINT:
        if (App* app = app_instance(); app && app->on_paint) {
            const auto t0 = std::chrono::steady_clock::now();
            const LRESULT r = DefSubclassProc(h, msg, wp, lp);
            app->on_paint(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
            return r;
        }
        break;
    default:
        break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

PaletteItem palette_item(const cm::Command& c) {
    PaletteItem it{};
    it.id = ss(std::string_view(c.id));
    it.title = ss(cm::command_title_now(c.id, c.title));
    it.menu = ss(std::string_view(c.menu));
    it.shortcut = ss(std::string_view(c.shortcut));
    return it;
}

Action action_item(std::string_view id, std::string_view label) {
    Action a{};
    a.id = ss(id);
    a.label = ss(label);
    return a;
}

/// Header buttons that are not exports, by command id.
const char* action_label(std::string_view id) {
    if (id == "go.open-in-map-window") return "Open in Map Window";
    if (id == "view.anim-graph") return "State machines and 3D";
    if (id == "view.anim-sequences") return "Sequence cards";
    if (id == "view.content-xml") return "XML";
    if (id == "view.content-browser") return "Game content";
    if (id == "view.content-tree") return "Object tree";
    if (id == "go.content-object") return "Show in object tree";
    if (id == "shell.save-content-xml") return "Save XML...";
    if (id == "view.cinematic-movie") return "Movie";
    if (id == "view.cinematic-timeline") return "Timeline";
    const cm::Command* c = cm::find_command(id);
    return c ? c->title : "";
}

} // namespace

App* app_instance() { return g_app_instance; }

namespace anchor = castlemist::ui::anchor;

// ---------------------------------------------------------------- row model --

std::optional<FileRow> RowsModel::row_data(size_t i) const {
    if (!cat || i >= view->size()) return std::nullopt;
    const uint32_t r = (*view)[i];
    FileRow f{};
    // The Name cell, from the classic list's providers (API name, asset path, guess,
    // content folder). fetch: a shown row may start the work for its name, as a painted
    // row of the classic list does; the name arrives as a NamesChanged event.
    // A map row on show is what makes the map names worth reading.
    if (cat->indexed && cat->kind_of_row(r) == cm::Kind::Map) cm::want_map_names();
    const cm::RowName n = cm::row_name(cat->base_id[r], true);
    f.name = ss(n.text);
    f.guess = n.guess;
    f.asset = !n.guess && !n.path.empty();  // the classic list's asset-name marker
    f.pending = n.pending;
    if (!n.text.empty()) {
        auto [it, fresh] = known.try_emplace(r);
        if (fresh || it->second.text != n.text) {
            it->second = cm::Name{n.text, n.guess, n.path, n.folder};
            known_changed.push_back(r);
        }
    }
    f.base_id = ss(std::to_string(cat->base_id[r]));
    f.type = ss(cat->labels[cat->label[r]]);
    f.size = cat->size[r] ? ss(cm::format_size(cat->size[r])) : slint::SharedString();
    f.cat = cat->leaf_tone[cat->leaf[r]];
    return f;
}

// ------------------------------------------------------------- list worker --

void ListWorker::start() {
    th_ = std::thread([this] { run(); });
}

void ListWorker::post(ListJob j) {
    {
        std::lock_guard<std::mutex> l(m_);
        pending_ = std::move(j);
    }
    cv_.notify_one();
}

void ListWorker::stop() {
    {
        std::lock_guard<std::mutex> l(m_);
        quit_ = true;
    }
    cv_.notify_one();
    if (th_.joinable()) th_.join();
}

void ListWorker::run() {
    for (;;) {
        ListJob j;
        {
            std::unique_lock<std::mutex> l(m_);
            cv_.wait(l, [&] { return quit_ || pending_.has_value(); });
            if (quit_) return;
            j = std::move(*pending_);
            pending_.reset();
        }
        ListResult r;
        r.gen = j.gen;
        r.cat = j.cat;
        const bool reuse = order_ && cat_ == j.cat && j.col == col_ && j.ascending == asc_ &&
                           (j.col != cm::SortColumn::Name || j.sort_version == sort_version_);
        if (!reuse) {
            const auto t = Clock::now();
            order_ = std::make_shared<std::vector<uint32_t>>(cm::sort_rows(*j.cat, j.col, j.ascending, *j.names));
            r.sort_ms = ms_since(t);
            cat_ = j.cat;
            col_ = j.col;
            asc_ = j.ascending;
            sort_version_ = j.sort_version;
        }
        const auto t = Clock::now();
        const int node = j.node >= 0 && j.node < static_cast<int>(j.cat->nodes.size()) ? j.node : 0;
        r.view = std::make_shared<std::vector<uint32_t>>(
            cm::filter_rows(*j.cat, *order_, node, j.query, j.file_id_base, *j.names, *j.allowed, *j.name_hits,
                            *j.guess_hits));
        r.filter_ms = ms_since(t);
        j.names.reset();  // before the window hears: it may then add to them in place
        if (done) done(std::move(r));
    }
}

// -------------------------------------------------------- catalogue worker --

void CatalogWorker::start() {
    th_ = std::thread([this] { run(); });
}

void CatalogWorker::post(CatalogJob job) {
    {
        std::lock_guard<std::mutex> l(m_);
        pending_ = std::move(job);
    }
    cv_.notify_one();
}

void CatalogWorker::stop() {
    {
        std::lock_guard<std::mutex> l(m_);
        quit_ = true;
    }
    cv_.notify_one();
    if (th_.joinable()) th_.join();
}

void CatalogWorker::run() {
    const castlemist::db::StopReads until(quit_);
    for (;;) {
        CatalogJob job;
        {
            std::unique_lock<std::mutex> l(m_);
            cv_.wait(l, [&] { return quit_ || pending_.has_value(); });
            if (quit_) return;
            job = std::move(*pending_);
            pending_.reset();
        }
        const uint64_t gen = job.gen;
        cm::CatalogSource plain_source;
        plain_source.archive = job.archive;
        // The plain catalogue (sorting and building 800k rows) is built here too, never on
        // the UI thread; an archive without base ids gets one of no rows. A failure is
        // reported like the index's, never thrown out of the thread.
        if (job.plain_wanted) {
            std::shared_ptr<const cm::Catalog> plain;
            std::string error;
            try {
                std::vector<cm::CatalogInput> in(job.plain.size());
                for (size_t i = 0; i < job.plain.size(); ++i) in[i].base_id = job.plain[i];
                job.plain = {};
                plain = cm::build_catalog(std::move(in), {}, false);
            } catch (const std::exception& e) {
                error = e.what();
            } catch (...) {
                error = "unknown error";
            }
            report(gen, std::move(plain), plain_source, std::move(error), job.index);
        }
        if (!job.index) continue;
        std::shared_ptr<const cm::Catalog> c;
        cm::CatalogSource source;
        std::string error;
        // A commit to the index, or another connection, while it is read spoils the read:
        // read again, a few times, unless a newer job waits.
        for (int attempt = 1;; ++attempt) {
            try {
                c = cm::load_catalog_from_index(
                    [&](const char* what, float f) {
                        try {
                            if (step) step(gen, what ? what : "", f);
                        } catch (...) {
                            // progress only: a lost step changes nothing
                        }
                        if (quit_) throw std::runtime_error("the window closes");
                    },
                    &source);
                error.clear();
                break;
            } catch (const cm::IndexChangedWhileRead& e) {
                error = e.what();
                if (attempt == 3 || overtaken()) break;
            } catch (const std::exception& e) {
                error = e.what();
                break;
            } catch (...) {
                error = "unknown error";
                break;
            }
        }
        source.archive = job.archive;
        report(gen, std::move(c), source, std::move(error), false);
    }
}

bool CatalogWorker::overtaken() {
    std::lock_guard<std::mutex> l(m_);
    return quit_ || pending_.has_value();
}

// Posting to the window allocates and may throw: the thread outlives that, and the
// window must still hear that the read ended, or its busy state never clears. A failed
// post is tried again as a bare failure (an interim one needs none: the index's result
// follows it).
void CatalogWorker::report(uint64_t gen, std::shared_ptr<const cm::Catalog> c, const cm::CatalogSource& source,
                           std::string error, bool interim) noexcept {
    if (!done) return;
    try {
        done(gen, std::move(c), source, std::move(error), interim);
        return;
    } catch (...) {
    }
    if (interim) return;
    try {
        done(gen, nullptr, source, "the result could not be handed to the window", false);
    } catch (...) {
    }
}

// ---------------------------------------------------------------- the app --

App::App(HINSTANCE inst) : instance(inst) { g_app_instance = this; }

App::~App() {
    if (g_app_instance == this) g_app_instance = nullptr;
}

int App::run(int show_command) {
    fake_gpu_stall = std::getenv("CASTLEMIST_SHELL_TEST_GPU_STALL") != nullptr;
    wire();
    lister.start();
    cataloguer.start();
    ui->set_status_task(ss(std::string_view("Starting...")));
    ui->show();
    shown_at = std::chrono::steady_clock::now();
    // Slint's window has its HWND once the event loop has created it: the classic
    // window is embedded then.
    start_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this, show_command] { try_start_core(show_command); });
    slint::run_event_loop();

    // Workers end at their next step, which can take a moment: the window goes first.
    if (top) ShowWindow(top, SW_HIDE);
    quitting = true;
    name_work.reset();
    tour.reset();
    dialog_tour.reset();
    dialogs.reset();
    anim_tour.reset();
    if (anim) anim->shutdown();
    views_tour.reset();
    if (pane_viewers) pane_viewers->shutdown();
    audio_tour.reset();
    if (audio) audio->shutdown();
    anim_docs_tour.reset();
    if (anim_docs) anim_docs->shutdown();
    portal_tour.reset();
    if (portal) portal->shutdown();
    if (content) content->shutdown();
    if (content_tree) content_tree->shutdown();
    cinematic_tour.reset();
    if (cinematic) cinematic->shutdown();
    composite_tour.reset();
    if (composite) composite->shutdown();
    web_tour.reset();
    if (model_collision) model_collision->shutdown();
    if (web) web->shutdown();
    if (fonts) fonts->shutdown();
    material_tour.reset();
    if (material) material->shutdown();
    if (tables) tables->shutdown();
    popup_tour.reset();
    catalogue_tour.reset();
    popups.reset();
    cli_tour.reset();
    if (cli) cli->shutdown();
    for (slint::Timer* t : {&rest_timer, &search_timer, &work_timer, &names_wait_timer, &names_timer, &pulse_timer, &start_timer, &host_timer, &viewer_timer, &scroll_timer})
        t->stop();
    lister.stop();
    cataloguer.stop();
    if (g_key_hook) {
        UnhookWindowsHookEx(g_key_hook);
        g_key_hook = nullptr;
    }
    cm::set_event_sink({});
    // The shell's tool windows go before the classic window they show.
    close_map_particle_windows();
    close_tool_windows();
    // The usual way out is the classic window closing first (CoreClosed). If the loop
    // ended another way, close it now, while its parent still exists.
    if (const HWND core = cm::core_window(); core && IsWindow(core)) DestroyWindow(core);
    core_ready = false;
    ui->hide();
    return cm::shutdown_core();
}

void App::create_core() {
    const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
    // A GPU renderer must have presented a frame before the classic window goes in:
    // a context that was created but never draws is caught here, while nothing but
    // an empty Slint window exists, and the shell starts again on software.
    if (!h || (gpu && frames == 0)) {
        const auto waited = std::chrono::steady_clock::now() - shown_at;
        if (gpu && waited > kFirstFrameBudget) {
            if (relaunch_on_software()) {
                start_timer.stop();
                quitting = true;
                slint::quit_event_loop();
            }
            // Could not relaunch: carry on and embed, as the software default did.
            else
                gpu = false;
        }
        if (!h || gpu) return;
    }
    // The graphics driver loads on another thread: the window answers until it is there.
    if (!cm::prepared() && std::chrono::steady_clock::now() - shown_at < kFirstFrameBudget) return;
    top = h;
    // Slint must not paint over the classic pane.
    SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
    // An opaque window: GDI-drawn children carry alpha 0 and would show what is
    // behind the window through them (shell_win32.h, make_window_opaque).
    opaque = make_window_opaque(top);

    // Events are handled on the next turn of the loop, never inside the classic code
    // (or the Slint callback) that raised them.
    cm::set_event_sink([this](const cm::Event& e) {
        if (quitting) return;
        events.push_back(e);
        if (events_scheduled) return;
        events_scheduled = true;
        slint::invoke_from_event_loop([this] { drain_events(); });
    });

    if (!cm::start_core(instance, top)) {
        start_timer.stop();
        MessageBoxW(top, L"The preview pane could not be created.", L"castlemist", MB_ICONERROR | MB_OK);
        slint::quit_event_loop();
        return;
    }
    core_started = true;
}

// Every 10 ms until the classic window is in place, a step at a time: each takes a while.
void App::try_start_core(int show_command) {
    if (!core_started) {
        create_core();
        return;
    }
    if (cm::start_core_view()) return;
    start_timer.stop();
    core_ready = true;
    // Before the classic startup: its setup offer opens the shell's setup window.
    dialogs = std::make_shared<Dialogs>(*this);
    // The Map window and the Particle viewer open as the shell's own windows from here on.
    install_map_particle_windows(*this);
    // The popups the classic code opens from here on are the shell's own windows.
    popups = std::make_shared<Popups>(*this);
    // Bare: the shell draws the viewer controls and the info inspector. If viewer.slint
    // and shell_controls.h ever disagree on the control numbers, keep the classic
    // controls rather than drive the wrong ones.
    if (ctl_ids_ok) cm::set_bare(true);
    install_tool_windows(*this);   // Tools > Character Ripper and NPC catalogue open the shell's own
    // The animation viewers load their own models and clips (shell_anim.h).
    cm::anim_viewer_enable(ctl_ids_ok);
    // The sound script viewer reads a script itself and loads a sound when it plays (shell_audio.h).
    cm::audio_viewer_enable(true);
    viewer_timer.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
        refresh_controls();
        if (core_ready && !quitting && ctl_ids_ok && ui->get_has_entry()) {
            if (anim) anim->follow_model();
            // 1 a model, 6 and 7 an animation's host.
            if (model_facts && model_parts && similar && (view_kind == 1 || view_kind == 6 || view_kind == 7)) {
                model_facts->refresh();
                model_parts->refresh();
                model_shapes->refresh();
                similar->refresh();
            }
            if (model_play && view_kind == 1) model_play->refresh();
        }
    });
    set_window_icon(top);
    SetWindowSubclass(top, top_proc, kTopSubclassId, 0);
    g_key_hook = SetWindowsHookExW(WH_GETMESSAGE, key_hook, nullptr, GetCurrentThreadId());
    apply_palette();
    if (show_command == SW_SHOWMAXIMIZED) ui->window().set_maximized(true);

    ui->set_status_task(ss(GetEnvironmentVariableW(L"CASTLEMIST_SHELL_GPU_FAILED", nullptr, 0) != 0
                               ? std::string("The GPU renderer drew no frame, so the shell restarted on the software renderer")
                           : !ctl_ids_ok ? std::string("The viewer controls do not match this build, so the classic ones are shown")
                                         : to_utf8(cm::status_text())));
    ui->set_status_badge(ss(to_utf8(cm::data_badge_text())));
    classic_busy = cm::busy();
    update_busy();
    refresh_chips();
    pulse_timer.start(slint::TimerMode::Repeated, milliseconds(300), [this] { pulse(); });

    // The classic startup, once the window has drawn: the command line (Gw2.dat,
    // baseId), the index autoload, the data-status check and the setup offer.
    slint::invoke_from_event_loop([this] {
        if (quitting) return;
        cm::finish_startup([this] { start_tours(); });
    });
}

void App::start_tours() {
    if (quitting) return;
    const char* dir = std::getenv("CASTLEMIST_SHELL_TOUR");
    if (dir && *dir && !(dialog_tour = make_dialog_tour(*this, dir)) && !(popup_tour = make_popup_tour(*this, dir)) &&
        !(catalogue_tour = make_catalogue_tour(*this, dir)))
        tour = make_tour(*this, dir);
    const char* anim_dir = std::getenv("CASTLEMIST_SHELL_TOUR_ANIM");
    if (anim_dir && *anim_dir && !tour && !dialog_tour && !popup_tour) anim_tour = make_anim_tour(*this, anim_dir);
    const char* audio_dir = std::getenv("CASTLEMIST_SHELL_TOUR_AUDIO");
    if (audio_dir && *audio_dir && !tour && !dialog_tour && !popup_tour && !anim_tour) audio_tour = make_audio_tour(*this, audio_dir);
    const char* portal_dir = std::getenv("CASTLEMIST_SHELL_TOUR_PORTAL");
    if (portal_dir && *portal_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour)
        portal_tour = make_portal_tour(*this, portal_dir);
    const char* homestead_dir = std::getenv("CASTLEMIST_SHELL_TOUR_HOMESTEAD");
    if (homestead_dir && *homestead_dir && !tour && !dialog_tour && !popup_tour && !portal_tour)
        portal_tour = make_homestead_tour(*this, homestead_dir);   // a tour of its own in the same place
    const char* cine_dir = std::getenv("CASTLEMIST_SHELL_TOUR_CINE");
    if (cine_dir && *cine_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour)
        cinematic_tour = make_cinematic_tour(*this, cine_dir);
    const char* composite_dir = std::getenv("CASTLEMIST_SHELL_TOUR_COMPOSITE");
    if (composite_dir && *composite_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour)
        composite_tour = make_composite_tour(*this, composite_dir);
    const char* cli_dir = std::getenv("CASTLEMIST_SHELL_TOUR_CLI");
    if (cli_dir && *cli_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour) cli_tour = make_cli_tour(*this, cli_dir);
    const char* views_dir = std::getenv("CASTLEMIST_SHELL_TOUR_VIEWS");
    if (views_dir && *views_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour && !cli_tour)
        views_tour = make_views_tour(*this, views_dir);
    const char* anim_docs_dir = std::getenv("CASTLEMIST_SHELL_TOUR_ANIMDOCS");
    if (anim_docs_dir && *anim_docs_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour && !cli_tour &&
        !views_tour)
        anim_docs_tour = make_anim_docs_tour(*this, anim_docs_dir);
    const char* web_dir = std::getenv("CASTLEMIST_SHELL_TOUR_WEB");
    if (web_dir && *web_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour && !cli_tour && !views_tour)
        web_tour = make_web_tour(*this, web_dir);
    const char* amat_dir = std::getenv("CASTLEMIST_SHELL_TOUR_AMAT");
    if (amat_dir && *amat_dir && !tour && !dialog_tour && !popup_tour && !anim_tour && !audio_tour && !cli_tour && !views_tour)
        material_tour = make_material_tour(*this, amat_dir);
}

bool App::relaunch_on_software() {
    // Once only: a relaunched shell never relaunches again.
    if (GetEnvironmentVariableW(L"CASTLEMIST_SHELL_GPU_FAILED", nullptr, 0) != 0) return false;
    SetEnvironmentVariableW(L"CASTLEMIST_SHELL_GPU_FAILED", L"1");
    SetEnvironmentVariableW(L"SLINT_BACKEND", L"winit-software");
    SetEnvironmentVariableW(L"CASTLEMIST_SHELL_TEST_GPU_STALL", nullptr);
    wchar_t exe[MAX_PATH];
    if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0) return false;
    std::wstring cmd = GetCommandLineW();
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

void App::wire() {
    ui->set_rows(rows);
    ui->set_nodes(tree);
    ui->set_filters(chips);
    ui->set_preview_actions(actions);
    ui->set_palette_items(palette);
    ui->set_shortcut_items(shortcut_items);
    ui->global<Theme>().set_icons(ss(icon_font_family()));
    cli = std::make_unique<CliController>(*this);
    cli->wire();

    // The viewer chrome: one item per control, numbered alike on both sides.
    const Ctl& ids = ui->global<Ctl>();
    using K = cm::Control;
    ctl_ids_ok = ids.get_count() == cm::kControlCount && ids.get_mode_full() == static_cast<int>(K::ModeFull) &&
                 ids.get_anim_clip() == static_cast<int>(K::AnimClip) && ids.get_tex_fullres() == static_cast<int>(K::TexFullRes) &&
                 ids.get_light_follow() == static_cast<int>(K::LightFollow) &&
                 ids.get_transform_readout() == static_cast<int>(K::TransformReadout) &&
                 ids.get_img_full_atlas() == static_cast<int>(K::ImgFullAtlas) && ids.get_audio_time() == static_cast<int>(K::AudioTime) &&
                 ids.get_video_time() == static_cast<int>(K::VideoTime) && ids.get_color_by() == static_cast<int>(K::ColorBy) &&
                 ids.get_alpha_cutoff_reset() == static_cast<int>(K::AlphaCutoffReset) &&
                 ids.get_rig_reset() == static_cast<int>(K::RigReset);
    for (int i = 0; i < cm::kControlCount; ++i) {
        ControlItem it{};
        it.label = ss(std::string(cm::control_label(static_cast<K>(i))));
        it.kind = static_cast<int>(cm::control_kind(static_cast<K>(i)));
        controls->push_back(it);
    }
    ui->set_controls(controls);
    ui->set_info_sections(info_sections);
    ui->set_map_tiles(map_tiles);
    ui->set_color_legend(color_legend);
    anim = std::make_shared<AnimViewer>(*this);
    model_facts = std::make_shared<ModelFactsPanel>(*this);
    similar = std::make_shared<SimilarPanel>(*this);
    model_parts = std::make_shared<ModelPartsPanel>(*this);
    model_shapes = std::make_shared<ModelShapesPanel>(*this);
    model_play = std::make_shared<ModelPlayPanel>(*this);
    pane_viewers = std::make_shared<PaneViewers>(*this);
    pane_viewers->apply_palette(ui->global<Theme>().get_dark());
    audio = std::make_shared<AudioViewer>(*this);
    anim_docs = std::make_shared<AnimDocsViewer>(*this);
    portal = std::make_shared<PortalViewer>(*this);
    content = std::make_shared<ContentViewer>(*this);
    content_tree = std::make_shared<ContentTreeViewer>(*this);
    cinematic = std::make_shared<CinematicViewer>(*this);
    composite = std::make_shared<CompositeViewer>(*this);   // after pane_viewers: it takes two image slots
    model_collision = std::make_shared<ModelCollisionViewer>(*this);
    web = std::make_shared<WebViewer>(*this);   // after pane_viewers: it adds slots to its hubs
    fonts = std::make_shared<FontViewer>(*this);   // after pane_viewers: it adds an image slot
    material = std::make_shared<MaterialViewer>(*this);
    tables = std::make_shared<TablesViewer>(*this);
    ui->on_control_click([this](int id) {
        if (id < 0 || id >= cm::kControlCount) return;
        // On the next turn: a click may open a dialog (UV map, Materials) with a loop of its own.
        slint::invoke_from_event_loop([this, id] {
            cm::control_click(static_cast<cm::Control>(id));
            refresh_controls();
        });
    });
    ui->on_control_set([this](int id, int value, bool final) {
        if (id < 0 || id >= cm::kControlCount) return;
        cm::control_set(static_cast<cm::Control>(id), value, final);
        if (final) refresh_controls();
    });
    ui->on_choice_open([this](int id, float x, float y) {
        slint::invoke_from_event_loop([this, id, x, y] { open_choice(id, x, y); });
    });
    ui->on_info_toggle([this](int i) {
        if (i < 0 || static_cast<size_t>(i) >= info_sections->row_count()) return;
        InfoSection s = *info_sections->row_data(i);
        s.open = !s.open;
        const std::wstring title = to_wide(str(s.title));
        if (s.open) closed_sections.erase(title);
        else closed_sections.insert(title);
        info_sections->set_row_data(i, s);
    });
    ui->on_info_copy([this](int i) { copy_info(i); });
    ui->on_info_copy_all([this] { copy_info(-1); });
    ui->on_info_open_file([this](int file) {
        slint::invoke_from_event_loop([this, file] {
            if (const uint32_t base = file > 0 ? cm::base_of_file_id(static_cast<uint32_t>(file)) : 0) open_base(base);
        });
    });
    ui->set_about_version(ss("Version " CASTLEMIST_VERSION_STRING " (build " + castlemist::ripper::castlemist_build_commit().substr(0, 10) +
                              "). A Guild Wars 2 asset browser.\nUser guide: https://spjinx.github.io/castlemist/"));
    for (const cm::Command& c : cm::commands()) {
        if (!*c.shortcut) continue;
        shortcut_items->push_back(palette_item(c));
    }
    shortcut_items->push_back(PaletteItem{"", "Show or hide the inspector", "View", "Ctrl+I"});
    // The text viewer's own (ui/text_view.slint).
    shortcut_items->push_back(PaletteItem{"", "Search in the text (click the text first)", "Text viewer", "Ctrl+F"});
    shortcut_items->push_back(PaletteItem{"", "Next match / match before", "Text viewer", "F3 / Shift+F3"});

    ui->window().on_close_requested([this] {
        if (!core_ready) return slint::CloseRequestResponse::HideWindow;
        // The classic window decides (it may ask about a running export, or wait for an
        // index job); CoreClosed ends the loop when it goes.
        cm::request_close();
        return slint::CloseRequestResponse::KeepWindowShown;
    });

    ui->on_search_edited([this](slint::SharedString t) {
        // A leading ">" is the command bar's (shell_cli.h): the list is not searched.
        if (cli->on_search(str(t))) {
            if (query.empty()) return;
            t = slint::SharedString();
        }
        query = str(t);
        // Debounced: the filter runs once typing pauses for 150 ms (an empty box at once).
        if (query.empty()) {
            search_timer.stop();
            request_list();
        } else {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(150), [this] { request_list(); });
        }
    });
    ui->on_sort_by([this](int c) {
        const auto col = static_cast<cm::SortColumn>(c);
        if (col == sort_col) {
            sort_asc = !sort_asc;
        } else {
            sort_col = col;
            sort_asc = true;
        }
        if (name_work && name_work->sort) name_work.reset();
        if (col == cm::SortColumn::Name && cat) start_name_work(true);
        ui->set_sort_column(c);
        ui->set_sort_ascending(sort_asc);
        request_list();
    });
    ui->on_node_selected([this](int id) { select_node(id); });
    // The chevrons and the arrow keys (ui/shell_tree_nav.h): closing the branch that
    // holds the selection selects the branch.
    auto tree_step = [this](const cm::TreeStep& s) {
        if (s.toggled >= 0) refresh_tree_row(s.toggled);
        if (s.select >= 0 && s.select != node) select_node(s.select);
    };
    ui->on_node_toggled([this, tree_step](int id) {
        if (cat) tree_step(cm::toggle_node(*cat, expanded, id, node));
    });
    ui->on_tree_nav([this, tree_step](int d) {
        if (cat) tree_step(cm::tree_key(*cat, expanded, node, d));
    });
    ui->on_row_activated([this](int pos, bool now) { activate(pos, now); });
    // On the loop's next turn: a step reads the waiting events, never inside a Slint callback.
    const auto step = [this](int by) { slint::invoke_from_event_loop([this, by] { go_history(by); }); };
    ui->on_go_back([step] { step(-1); });
    ui->on_go_forward([step] { step(1); });

    // Menus run their own message loop: open them from the event loop, not from
    // inside the Slint callback of the click.
    ui->on_menu_requested([this](int which, float x, float y) {
        slint::invoke_from_event_loop([this, which, x, y] { show_menu(which, x, y); });
    });
    ui->on_filter_requested([this](int which, float x, float y) {
        slint::invoke_from_event_loop([this, which, x, y] { show_filter_menu(which, x, y); });
    });
    ui->on_row_menu_asked([this](int pos, float x, float y) {
        slint::invoke_from_event_loop([this, pos, x, y] { show_row_menu(pos, x, y); });
    });
    ui->on_preview_action([this](slint::SharedString id, float x, float y) {
        const std::string a = str(id);
        slint::invoke_from_event_loop([this, a, x, y] {
            if (a == "@export") show_export_menu(x, y);
            else run_command(a);
        });
    });
    ui->on_tab_selected([this](int t) {
        cm::set_preview_tab(static_cast<cm::PreviewTab>(std::clamp(t, 0, 3)));
        ui->set_preview_tab(static_cast<int>(cm::preview_tab()));
    });
    exports.start(ui);
    ui->on_badge_clicked([this] { run_command("tools.data-status"); });
    ui->on_palette_edited([this](slint::SharedString q) { fill_palette(str(q)); });
    ui->on_palette_run([this](slint::SharedString id) {
        const std::string a = str(id);
        slint::invoke_from_event_loop([this, a] { run_command(a); });
    });
    ui->on_chord([this](bool ctrl, bool shift, bool alt, slint::SharedString key) {
        cm::KeyChord chord{ctrl, shift, alt, str(key)};
        // Ctrl+letter may arrive as its control character.
        if (chord.key.size() == 1 && static_cast<unsigned char>(chord.key[0]) < 0x20)
            chord.key[0] = static_cast<char>(chord.key[0] + 0x40);
        return on_chord(chord);
    });

    lister.done = [this](ListResult r) {
        slint::invoke_from_event_loop([this, r = std::move(r)]() mutable { apply_list(std::move(r)); });
    };
    cataloguer.step = [this](uint64_t gen, std::string what, float) {
        slint::invoke_from_event_loop([this, gen, what = std::move(what)] {
            if (gen == catalog_gen && !quitting && !cm::renewing_content_map()) ui->set_status_task(ss("Reading the index: " + what + "..."));
        });
    };
    cataloguer.done = [this](uint64_t gen, std::shared_ptr<const cm::Catalog> c, cm::CatalogSource source,
                             std::string error, bool interim) {
        slint::invoke_from_event_loop(
            [this, gen, c = std::move(c), source = std::move(source), error = std::move(error), interim] {
                // Nothing is thrown into the event loop: a failure here ends the load as a
                // failed read does.
                std::string failure;
                try {
                    on_catalog_result(gen, c, source, error, interim);
                    return;
                } catch (const std::exception& e) {
                    failure = e.what();
                } catch (...) {
                    failure = "unknown error";
                }
                try {
                    // The plain list's failure leaves the load running: the index's
                    // result settles it.
                    if (!interim) {
                        catalog_loading = false;
                        update_busy();
                    }
                    ui->set_status_task(ss("The category tree could not be shown: " + failure));
                } catch (...) {
                }
            });
    };

    // The classic pane follows its Slint placeholder: checked before every frame, so
    // any layout change (splitter, resize, overlay) moves it in the same frame.
    const auto notifier_error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
        if (state == slint::RenderingState::BeforeRendering) {
            sync_host();
            if (on_before_frame) on_before_frame();
        } else if (state == slint::RenderingState::AfterRendering) {
            if (!fake_gpu_stall) ++frames;
            if (on_after_frame) on_after_frame();
        }
    });
    gpu = !notifier_error.has_value();
    ui->set_status_renderer(slint::SharedString(gpu ? "GPU" : "Software"));
    if (notifier_error.has_value()) {
        // The software renderer has no rendering notifier: follow the placeholder from
        // a 16 ms timer instead (a layout change can then show one tick late).
        host_timer.start(slint::TimerMode::Repeated, milliseconds(16), [this] { sync_host(); });
    }
}

// ------------------------------------------------------------------ events --

void App::drain_events() {
    events_scheduled = false;
    std::vector<cm::Event> batch;
    batch.swap(events);
    for (const cm::Event& e : batch) {
        if (quitting) return;
        on_event(e);
    }
}

void App::on_event(const cm::Event& e) {
    switch (e.kind) {
    case cm::EventKind::ArchiveInstalled: {
        // The classic window titles itself "castlemist - <path> (N assets)": show the same.
        wchar_t title[600] = L"";
        if (GetWindowTextW(cm::core_window(), title, 600) > 0) ui->set_window_title(ss(to_utf8(title)));
        // The rows on show name entries of the old archive: gone, with any open they
        // asked for, before a click or the key debounce can open one in the new archive.
        // (Until now the classic side's archive_generation() already differed from
        // archive_seen, which refused those opens: activate, go_history.)
        archive_seen = e.archive_gen;
        stale_reloads = 0;
        rest_timer.stop();
        debounce_open = nullptr;
        pending_base = 0;
        ++list_gen;  // a list sorted for the old catalogue is not applied
        list_busy = false;
        update_busy();
        name_work.reset();
        cat.reset();
        rows->cat.reset();
        rows->known.clear();
        rows->known_changed.clear();
        rows->set_view(std::make_shared<std::vector<uint32_t>>());
        ui->set_current_row(-1);
        update_counts();
        // So does the entry on show: the header, its actions and the status bar's
        // selection named the old archive's.
        clear_entry();
        if (content_tree) content_tree->archive_changed();
        history.start(e.archive_gen);
        if (content) content->history_cut(0);
        update_history_buttons();
        rebuild_catalog();
        break;
    }
    case cm::EventKind::IndexOpening:
        rebuild_catalog();
        break;
    case cm::EventKind::IndexChanged:
        // A material may be open while Build index adds its model references.
        if (material && viewer_id == "material.amat" && applied_base)
            material->index_changed();
        if (content) content->index_changed();
        // Read already, or being read, since IndexOpening?
        if (const uint64_t index = cm::readable_index(); !index || index != catalog_index) rebuild_catalog();
        refresh_chips();
        break;
    case cm::EventKind::NamesChanged:
        // Coalesced: names arrive in bursts while the list scrolls.
        names_timer.start(slint::TimerMode::SingleShot, milliseconds(40), [this] {
            if (map_names_seen != cm::map_names_serial()) {
                map_names_seen = cm::map_names_serial();
                tables->names_changed();
                portal->names_changed();
                map_tool_names_changed();
                // A search that ran before the names came finds the maps now.
                if (!query.empty() && !cm::is_id_query(query)) request_list();
            }
            refresh_visible_names();
            if (content) content->names_changed();
            list_again_for_names();
        });
        break;
    case cm::EventKind::EntryOpened:
        on_entry_opened(e.mft_index + 1, e.archive_gen);  // gw2dat.h: MFT row = base id - 1
        break;
    case cm::EventKind::EntryApplied:
        on_entry_applied(e.mft_index + 1);
        break;
    case cm::EventKind::StatusText:
        ui->set_status_task(ss(to_utf8(e.text)));
        break;
    case cm::EventKind::Busy:
        classic_busy = e.busy;
        classic_progress = e.progress;
        update_busy();
        break;
    case cm::EventKind::DataBadge:
        ui->set_status_badge(ss(to_utf8(e.text)));
        break;
    case cm::EventKind::FilterResult:
        allowed = std::make_shared<const std::vector<uint32_t>>(e.base_ids);
        refresh_chips();
        request_list();
        break;
    case cm::EventKind::ThemeChanged:
        apply_palette();
        break;
    case cm::EventKind::CoreClosed:
        core_ready = false;
        quitting = true;
        slint::quit_event_loop();
        break;
    }
}

void App::apply_palette() {
    const cm::Palette p = cm::palette();
    const auto& t = ui->global<Theme>();
    t.set_dark(p.dark);
    t.set_bg(rgb(p.bg));
    t.set_panel(rgb(p.panel));
    t.set_raised(rgb(p.card));
    t.set_hairline(rgb(p.border));
    t.set_text(rgb(p.text));
    t.set_muted(rgb(p.subtle));
    t.set_accent(rgb(p.accent));
    if (top) cm::apply_titlebar(top);
    if (dialogs) dialogs->apply_palette();
    if (popups) popups->apply_palette();
    if (pane_viewers) pane_viewers->apply_palette(p.dark);
    if (material) material->apply_palette();
}

void App::sync_host() {
    if (!core_ready || quitting) return;
    if (anim_docs) anim_docs->place_view();  // the emote card's own 3D view
    if (!ui->get_has_entry() || !ui->get_host_shown() || ui->get_overlay_open()) {
        cm::hide_core();
        return;
    }
    const float s = ui->window().scale_factor();
    RECT r;
    r.left = static_cast<LONG>(std::lround(ui->get_host_x() * s));
    r.top = static_cast<LONG>(std::lround(ui->get_host_y() * s));
    r.right = static_cast<LONG>(std::lround((ui->get_host_x() + ui->get_host_w()) * s));
    r.bottom = static_cast<LONG>(std::lround((ui->get_host_y() + ui->get_host_h()) * s));
    if (r.right - r.left < 8 || r.bottom - r.top < 8) {
        cm::hide_core();
        return;
    }
    cm::place_core(r);
}

// Three times a second: what the classic window changes without an event (a loose
// file opened, the Game 1:1 view switched on, a tab picked by a classic control, a
// filter that became available once the index was dated).
void App::pulse() {
    if (!core_ready || quitting) return;
    const bool has = cm::has_current_entry();
    if (ui->get_has_entry() != has) ui->set_has_entry(has);
    if (has) {
        refresh_viewer();
        refresh_info(false);
    }
    const int tab = static_cast<int>(cm::preview_tab());
    if (ui->get_preview_tab() != tab) ui->set_preview_tab(tab);
    refresh_chips();
}

// The viewer chrome, read off the classic controls (castlemist/ui/shell_controls.h)
// ten times a second while a viewer with controls is on show: what applies to the
// entry, what is checked, where the sliders are, the animation time.
void App::refresh_controls() {
    if (!core_ready || quitting || !ctl_ids_ok || !ui->get_has_entry()) return;
    if (view_kind < 1 || view_kind == 5) return;  // 6 and 7: an animation's host model
    if (view_kind >= 40) return;                   // the audio documents have controls of their own
    for (int i = 0; i < cm::kControlCount; ++i) {
        const cm::ControlState s = cm::control_state(static_cast<cm::Control>(i));
        const ControlItem old = *controls->row_data(i);
        ControlItem it = old;
        it.applies = s.applies;
        it.enabled = s.enabled;
        it.checked = s.checked;
        it.value = s.value;
        it.max = s.max;
        it.text = ss(to_utf8(s.text));
        if (!(it == old)) controls->set_row_data(i, it);
    }
    refresh_color_legend();
}

// The Inspect panel's colour-by legend, rebuilt only when the renderer's legend may have
// changed (a mode, model or LOD level change): a few dozen rows, read every 100 ms otherwise.
void App::refresh_color_legend() {
    const uint64_t gen = cm::color_legend_generation();
    if (gen == color_legend_gen) return;
    color_legend_gen = gen;
    std::vector<LegendRow> rows;
    for (const cm::ColorLegendRow& c : cm::color_legend())
        rows.push_back(LegendRow{slint::Color::from_rgb_uint8(c.r, c.g, c.b), c.swatch, ss(to_utf8(c.text))});
    color_legend->set_vector(std::move(rows));
}

// The info inspector (and the map card), when the classic text behind them changes.
void App::refresh_info(bool force) {
    if (!core_ready || quitting) return;
    const std::wstring t = cm::info_text();
    if (force || t != info_seen) {
        info_seen = t;
        info_parsed = cm::parse_info(t);
        std::vector<InfoSection> out;
        std::string mips;
        for (const cm::InfoSection& s : info_parsed) {
            auto rows = std::make_shared<slint::VectorModel<InfoRow>>();
            for (const cm::InfoRow& r : s.rows) {
                rows->push_back(InfoRow{ss(to_utf8(r.key)), ss(to_utf8(r.value)), static_cast<int>(r.file)});
                // The texture's size and mip count ("512 x 512  |  10 mip levels").
                if (mips.empty() && s.title == L"Texture metadata" && r.value.find(L"mip level") != std::wstring::npos)
                    mips = to_utf8(r.value);
            }
            out.push_back(InfoSection{ss(to_utf8(s.title)), rows, !closed_sections.count(s.title)});
        }
        info_sections->set_vector(std::move(out));
        ui->set_image_mips(ss(mips));
    }
    if (view_kind == 5) {
        const std::wstring p = cm::preview_text();
        if (force || p != preview_seen) {
            preview_seen = p;
            std::vector<StatTile> tiles;
            for (const cm::StatTile& s : cm::map_tiles(p)) tiles.push_back(StatTile{ss(to_utf8(s.label)), ss(to_utf8(s.value))});
            map_tiles->set_vector(std::move(tiles));
            std::wstring plain;
            for (wchar_t c : p)
                if (c != L'\r') plain += c;
            ui->set_map_summary(ss(to_utf8(plain)));
        }
    }
}

// A choice control's list, as a native menu (nothing Slint draws may cover the
// viewer surface): the pick goes to the classic combo box.
void App::open_choice(int id, float x, float y) {
    if (!core_ready || quitting || id < 0 || id >= cm::kControlCount) return;
    const cm::Control c = static_cast<cm::Control>(id);
    const cm::ControlState s = cm::control_state(c, true);
    if (s.items.empty() || !s.enabled) return;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < s.items.size(); ++i) {
        // Long lists (an animation bank) break into columns of 40.
        UINT flags = MF_STRING | (static_cast<int>(i) == s.value ? MF_CHECKED : 0) | (i && i % 40 == 0 ? MF_MENUBARBREAK : 0);
        const std::wstring label = s.items[i].empty() ? L"(unnamed)" : s.items[i];
        AppendMenuW(menu, flags, i + 1, label.c_str());
    }
    const POINT p = to_screen(x, y);
    const cm::ShownEntry shown = cm::shown_entry();
    const UINT_PTR pick = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (!pick) return;
    // The entry can change while the menu is open: a pick from the old list is no pick from the new.
    if (cm::shown_entry() != shown || cm::control_state(c, true).items != s.items) return;
    cm::control_set(c, static_cast<int>(pick) - 1, true);
    refresh_controls();
}

// One inspector section (or all of them, -1) to the clipboard, as "key: value" lines.
void App::copy_info(int section) {
    std::wstring text;
    for (size_t i = 0; i < info_parsed.size(); ++i) {
        if (section >= 0 && static_cast<size_t>(section) != i) continue;
        const cm::InfoSection& s = info_parsed[i];
        text += s.title + L"\r\n";
        for (const cm::InfoRow& r : s.rows) text += (r.key.empty() ? r.value : r.key + L": " + r.value) + L"\r\n";
        text += L"\r\n";
    }
    if (!text.empty() && copy_text(top, text))
        ui->set_status_task(ss(section < 0 ? std::string("Copied the details") : "Copied " + to_utf8(info_parsed[section].title)));
}

// --------------------------------------------------------------- catalogue --

void App::rebuild_catalog() {
    ++catalog_gen;
    if (!cm::archive_loaded()) return;
    // Built on the catalogue worker: the tree from the index when one is open, and until
    // it is read the list shows what it has (the previous tree, or the plain list of a
    // freshly opened archive); with no index the plain list alone. Only the copy of the
    // base ids is made here: the archive's tables belong to the UI thread.
    CatalogJob job;
    job.gen = catalog_gen;
    job.archive = cm::archive_generation();
    catalog_index = cm::readable_index();
    job.index = catalog_index != 0;
    job.plain_wanted = !job.index || !cat;
    if (job.plain_wanted) job.plain = cm::archive_base_ids(false);
    catalog_loading = true;
    update_busy();
    cataloguer.post(std::move(job));
}

void App::on_catalog_result(uint64_t gen, const std::shared_ptr<const cm::Catalog>& c,
                            const cm::CatalogSource& source, const std::string& error, bool interim) {
    if (gen != catalog_gen || quitting) return;  // a newer archive or index overtook it
    // Read for an archive the shell does not show (any more, or yet): the
    // ArchiveInstalled that came or follows reads it again.
    if (source.archive != archive_seen || source.archive != cm::archive_generation()) return;
    if (interim) {
        // The plain list of a freshly opened archive, while its index is read.
        if (c && !cat) on_catalog(c);
        if (!c) ui->set_status_task(ss("The plain list could not be built: " + error + " (the index is still being read)"));
        return;
    }
    // The index the tree was read from must still answer as it did: a commit to it, or
    // another connection, after the read (with no event to follow, maybe) reads it again.
    if (c && !cm::catalog_source_current(source, cm::archive_generation())) {
        if (++stale_reloads <= 3) {
            rebuild_catalog();
            return;
        }
        stale_reloads = 0;
        catalog_loading = false;
        update_busy();
        ui->set_status_task(ss(std::string("The category tree could not be built: the index kept changing while it was read")));
        return;
    }
    stale_reloads = 0;
    catalog_loading = false;
    update_busy();
    if (!c) {
        catalog_index = 0;
        if (fonts) fonts->catalog_changed(true);
        ui->set_status_task(ss("The category tree could not be built: " + error));
        return;
    }
    on_catalog(c);
    if (c->indexed && !cm::renewing_content_map())
        ui->set_status_task(ss("Index read: " + cm::format_count(c->rows()) + " entries in the category tree"));
}

void App::on_catalog(std::shared_ptr<const cm::Catalog> c) {
    // The category on show stays on show: the same node of the new tree.
    const int kept = cat && c ? cm::matching_node(*cat, node, *c) : 0;
    // So do the open nodes, by path; the first catalogue opens Models and Textures.
    const bool first = !cat || !cat->indexed;
    const std::vector<std::string> open = cat ? open_paths(*cat, expanded) : std::vector<std::string>{};
    cat = std::move(c);
    if (fonts) fonts->catalog_changed();   // a glyph file on show finds the font table now
    expanded = initial_expansion(*cat, open, first, kept);
    // The rows on show (and the selection, and the view) stay until the new
    // catalogue's list replaces them in apply_list, which carries the selection and the
    // view over by entry: a refresh never empties the list or sends it to the top.
    // Row numbers belong to one catalogue, so the new list's search starts from the new
    // catalogue's names only.
    names.reset();
    name_work.reset();
    node = kept;
    ui->set_current_node(kept);
    build_tree();
    ui->set_tree_caption(cat->indexed ? "CATEGORIES" : "CATEGORIES  (NEEDS AN INDEX)");
    ui->set_empty_text("No entries match.");
    if (tables) tables->catalog_changed();
    // An entry opened before the index was read: what it is, and a map's name, are known now.
    if (!refresh_header_loose() && selected_base) refresh_header(selected_base);
    request_list();
}

void App::build_tree() {
    expanded.resize(cat->nodes.size(), false);
    tree_rows.reset(cat, expanded);
}

void App::refresh_tree_row(int) { tree_rows.sync(expanded); }

void App::select_node(int id) {
    if (!cat || id < 0 || id >= static_cast<int>(cat->nodes.size())) return;
    if (id != node) other_node = true;
    node = id;
    ui->set_current_node(id);
    request_list();
}

void App::request_list() {
    if (!cat) return;
    if (name_work && name_work->sort) return;   // it asks for the list as it then should be
    name_work.reset();
    if (!query.empty() && !cm::is_id_query(query)) start_name_work(false);
    else post_list(query, {}, {});
}

// The new names go first: into the map the list is sorted and searched by, or into a copy
// of it when a job still reads it.
castlemist::ui::Sliced App::merge_known_names() {
    if (!names) {
        names = std::make_shared<NameMap>(cat->asset_names);
        if (rows->cat == cat) {
            rows->known_changed.clear();
            for (const auto& [r, n] : rows->known) rows->known_changed.push_back(r);
        }
    }
    if (rows->cat != cat || rows->known_changed.empty()) co_return;   // known is by row of the catalogue on show
    if (names.use_count() > 1) names = std::make_shared<NameMap>(*names);
    std::atomic_thread_fence(std::memory_order_acquire);  // what the worker did with it is done
    for (size_t step = 1; !rows->known_changed.empty(); ++step) {
        const uint32_t r = rows->known_changed.back();
        rows->known_changed.pop_back();
        (*names)[r] = rows->known[r];
        if (step % 256 == 0) co_await castlemist::ui::Sliced::Pause{};
    }
}

void App::post_list(const std::string& text, std::vector<uint32_t> hits, std::vector<uint32_t> guesses) {
    // What the search reads: the catalogue's asset paths and every name shown so far.
    merge_known_names().finish();
    ListJob j;
    j.gen = ++list_gen;
    j.cat = cat;
    j.col = sort_col;
    j.ascending = sort_asc;
    j.node = node;
    j.query = asked_query = text;
    j.names = names;
    j.sort_version = sort_version;
    j.allowed = allowed;
    j.name_hits = hits.empty() ? no_ids() : std::make_shared<const std::vector<uint32_t>>(std::move(hits));
    j.guess_hits = guesses.empty() ? no_ids() : std::make_shared<const std::vector<uint32_t>>(std::move(guesses));
    if (!text.empty() && cm::is_id_query(text)) {
        // A number may also be a file id: the archive's table maps it to its base id.
        std::string digits;
        for (char ch : text)
            if (ch >= '0' && ch <= '9') digits += ch;
        if (!digits.empty() && digits.size() <= 10) {
            const unsigned long long v = std::strtoull(digits.c_str(), nullptr, 10);
            if (v && v <= 0xffffffffull) j.file_id_base = cm::base_of_file_id(static_cast<uint32_t>(v));
        }
    }
    list_busy = true;
    update_busy();
    lister.post(std::move(j));
}

// A search by name (game names: items, skins, maps...) or, with @p sort, the names a Name
// sort needs; the list is asked for when it ends.
void App::start_name_work(bool sort) {
    name_work = std::make_unique<NameWork>();
    NameWork& w = *name_work;
    w.sort = sort;
    w.text = query;
    w.epoch = cm::names_epoch();
    w.work = sort ? collect_known_names(w.bases) : cm::search_names(w.text, w.bases, w.guesses);
    ++list_gen;   // a list still on its way is of what was asked before
    list_busy = true;
    update_busy();
    work_timer.start(slint::TimerMode::Repeated, milliseconds(1), [this] { step_name_work(); });
    step_name_work();
}

void App::step_name_work() {
    if (!name_work || quitting || !cat) {
        name_work.reset();
        work_timer.stop();
        return;
    }
    if (name_work->epoch != cm::names_epoch()) {   // what it reads was replaced: again, from the start
        start_name_work(name_work->sort);
        return;
    }
    try {
        // Shorter than a frame. The window draws and takes keys and clicks in between.
        if (name_work->work.run_for(milliseconds(10))) return;
    } catch (const std::exception&) {   // out of memory: what was found is listed
    }
    const std::unique_ptr<NameWork> w = std::move(name_work);
    work_timer.stop();
    if (w->sort) {
        ++sort_version;
        request_list();
    } else {
        post_list(w->text, std::move(w->bases), std::move(w->guesses));
    }
}

// Names that arrive change what a search finds and where a Name sort puts a row. The list follows at a quiet moment
// (castlemist/ui/quiet_wait.h), and keeps the picked row and its place. A search that found
// nothing has no rows to move: it follows at once.
void App::list_again_for_names() {
    const auto due = [this] {
        return cat && (sort_col == cm::SortColumn::Name || (!query.empty() && !cm::is_id_query(query)));
    };
    if (!due()) return;
    ++name_arrivals;
    if (names_wait_timer.running()) return;
    names_wait.reset();
    names_wait_timer.start(slint::TimerMode::Repeated, milliseconds(250), [this, due] {
        if (quitting || !due()) {
            names_wait_timer.stop();
            return;
        }
        castlemist::ui::QuietWait::State s;
        s.scroll = ui->get_list_scroll_y();
        s.row = ui->get_current_row();
        s.busy = list_busy || name_work || search_timer.running();
        s.arrivals = name_arrivals;
        POINT p{};
        if (GetCursorPos(&p) && GetAncestor(WindowFromPoint(p), GA_ROOT) == top) {
            s.over = true;
            s.x = p.x;
            s.y = p.y;
        }
        const bool nothing_to_move = !s.busy && rows->view->empty();
        if (!names_wait.rested(s, GetTickCount64()) && !nothing_to_move) return;
        names_wait_timer.stop();
        if (sort_col == cm::SortColumn::Name) start_name_work(true);   // it asks for the list
        else request_list();
    });
}

castlemist::ui::Sliced App::collect_known_names(std::vector<uint32_t>& bases) {
    // A snapshot of every name known now, as the classic list's Name sort takes
    // (fetch false: start no work). Names that arrive later fill their cells;
    // the rows move when the sort is applied again.
    // Only the rows that may have one are asked.
    co_await cm::list_named_bases(bases);
    size_t step = 0;
    for (const uint32_t base : bases) {
        if (++step % 64 == 0) co_await castlemist::ui::Sliced::Pause{};
        const auto row = cat->row_of_base.find(base);
        if (row == cat->row_of_base.end()) continue;
        const cm::RowName n = cm::row_name(base, false);
        if (n.text.empty()) continue;
        cm::Name now{n.text, n.guess, n.path, n.folder};
        auto [it, fresh] = rows->known.try_emplace(row->second);
        if (!fresh && it->second == now) continue;
        it->second = std::move(now);
        rows->known_changed.push_back(row->second);
    }
    co_await merge_known_names();
}

void App::apply_list(ListResult r) {
    if (quitting || r.gen != list_gen || r.cat != cat) return;  // a newer request is on its way
    // The selection and the view follow their entries (castlemist/ui/list_anchor.h):
    // the selected entry (the row the user is on, even before it opened, else the one
    // the preview shows) stays selected at its new row; it keeps its place on screen
    // when it was on screen, otherwise the top entry does. Rows that arrive before it
    // never push the view, and whatever the user scrolled to is what is kept.
    // Entries are told apart by base id; within one catalogue their rows do as well, and
    // need no copy of the two lists.
    const bool same_cat = rows->cat == r.cat;
    const auto keys = [](const cm::Catalog* c, const std::vector<uint32_t>& v) {
        std::vector<uint32_t> k(c ? v.size() : 0);
        for (size_t i = 0; i < k.size(); ++i) k[i] = c->base_id[v[i]];
        return k;
    };
    const std::vector<uint32_t>& old_view = *rows->view;
    const size_t old_rows = old_view.size();
    const int cur = ui->get_current_row();
    uint32_t sel = anchor::kNoKey;
    if (rows->cat && cur >= 0 && static_cast<size_t>(cur) < old_view.size()) sel = rows->cat->base_id[old_view[cur]];
    else if (selected_base) sel = selected_base;
    anchor::View v;
    // An update's offset the list has not taken yet (set_list_scroll) is where it stands.
    v.scroll = static_cast<int64_t>(std::lround(-(scroll_timer.running() ? scroll_target : ui->get_list_scroll_y())));
    v.row_h = static_cast<int>(kRowHeight);
    v.viewport_h = static_cast<int>(ui->get_list_visible_height());
    if (same_cat && sel != anchor::kNoKey) {
        const auto row = r.cat->row_of_base.find(sel);
        sel = row == r.cat->row_of_base.end() ? anchor::kNoKey : row->second;
    }
    anchor::Result a = same_cat ? anchor::reanchor(old_view, *r.view, sel, v)
                                : anchor::reanchor(keys(rows->cat.get(), old_view), keys(r.cat.get(), *r.view), sel, v);
    // Another search is another list: it shows from its top, where an exact id is.
    // So does another category, unless the selected entry is in it.
    if (anchor::new_search(shown_query, asked_query) || (other_node && a.selected_row < 0)) a.scroll = 0;
    shown_query = asked_query;
    other_node = false;

    if (rows->cat != r.cat) {
        // Names the rows were given are by row of the catalogue on show.
        rows->cat = r.cat;
        rows->known.clear();
        rows->known_changed.clear();
    }
    rows->set_view(r.view);
    list_busy = false;
    if (!same_cat && cat && sort_col == cm::SortColumn::Name) {
        // The names went with the old catalogue: taken again, and sorted once more.
        start_name_work(true);
    }
    update_busy();
    update_counts();
    ui->set_current_row(a.selected_row);
    set_list_scroll(static_cast<float>(a.scroll), old_rows);
}

// Puts the list's view at @p scroll (pixels from the top). The ListView learns its
// new content height only when it next lays its rows out, and until then it clamps
// the offset to the old rows' range: to the top, or to the old bottom. For a few
// frames, an offset found at one of those two bounds is set again. Anything else is
// the user's scroll, and the user wins; a click or a key press ends the watch too.
void App::set_list_scroll(float scroll, size_t old_rows) {
    scroll_target = -scroll;
    scroll_old_bottom = -std::max(0.0f, old_rows * kRowHeight - ui->get_list_visible_height());
    scroll_ticks = 0;
    ui->set_list_scroll_y(scroll_target);
    scroll_timer.start(slint::TimerMode::Repeated, milliseconds(16), [this] {
        const float now = ui->get_list_scroll_y();
        const bool stale_clamp = now != scroll_target &&
                                 (std::abs(now) < 0.5f || std::abs(now - scroll_old_bottom) < 0.5f);
        if (++scroll_ticks > 12 || (now != scroll_target && !stale_clamp)) {
            scroll_timer.stop();
        } else if (stale_clamp) {
            ui->set_list_scroll_y(scroll_target);
            ++scroll_reapplied;
        }
    });
}

void App::refresh_visible_names() {
    if (quitting || !cat) return;
    const float y = -ui->get_list_scroll_y();
    const size_t first = y > 0 ? static_cast<size_t>(y / kRowHeight) : 0;
    const size_t count = static_cast<size_t>(std::max(0.0f, ui->get_list_visible_height()) / kRowHeight) + 2;
    const size_t end = std::min(rows->view->size(), first + count);
    for (size_t pos = first; pos < end; ++pos) rows->row_changed(pos);
    // The header follows what the preview shows: a loose file is not named by a row
    // (an archive selection clears the loose path as it starts).
    if (!refresh_header_loose() && selected_base) refresh_header(selected_base);
}

void App::update_counts() {
    if (!cat) {
        ui->set_status_counts("");
        return;
    }
    ui->set_status_counts(ss(cm::format_count(cat->rows()) + " entries  \xC2\xB7  " + cm::format_count(rows->view->size()) + " shown"));
}

void App::update_busy() {
    ui->set_status_busy(classic_busy || list_busy || catalog_loading);
    ui->set_status_progress(classic_busy ? classic_progress : -1.0f);
}

// ------------------------------------------------------- selection, history --

void App::activate(int pos, bool now) {
    // The entry, not the row: rows may move before the keys rest.
    scroll_timer.stop();  // the user moved: no update's view is held against them
    pending_base = rows->cat && pos >= 0 && pos < static_cast<int>(rows->view->size())
                       ? rows->cat->base_id[(*rows->view)[pos]] : 0;
    // Opened only while the archive the rows were read for is still the installed one:
    // the classic side swaps an archive before the shell handles ArchiveInstalled, so
    // its generation is compared too (a click, Enter, or the keys' debounce).
    const auto open = [this, gen = archive_seen] {
        if (pending_base && gen == archive_seen && gen == cm::archive_generation()) open_base(pending_base);
    };
    if (now) {
        rest_timer.stop();
        debounce_open = nullptr;
        open();
        return;
    }
    // Keys: open once the selection rests for 70 ms, like the classic list (kSelectDelayMs).
    debounce_open = open;
    rest_timer.start(slint::TimerMode::SingleShot, milliseconds(70), [this] { run_debounce(); });
}

void App::run_debounce() {
    auto open = std::move(debounce_open);
    debounce_open = nullptr;
    if (open) open();
}

void App::open_base(uint32_t base) {
    if (!cm::base_exists(base)) return;
    ++opens;
    cm::open_entry(base - 1);  // EntryOpened follows, then EntryApplied
}

// Any entry that starts loading, whoever asked: a click here, Back and Forward, or
// the classic side ("Open model" in the content browser, a decoded chat link, the
// command line's baseId).
void App::on_entry_opened(uint32_t base, uint64_t gen) {
    selected_base = base;
    if (similar) similar->entry_opened(base);
    if (const auto cut = history.opened(base, gen); cut && content) content->history_cut(*cut);
    update_history_buttons();
    ui->set_has_entry(true);
    refresh_header(base);
    ui->set_preview_viewer("Loading");
    ui->set_preview_summary("");
    viewer_id.clear();
    close_viewers();

    int pos = -1;
    if (cat) {
        auto it = cat->row_of_base.find(base);
        if (it != cat->row_of_base.end()) {
            auto f = std::find(rows->view->begin(), rows->view->end(), it->second);
            if (f != rows->view->end()) pos = static_cast<int>(f - rows->view->begin());
        }
    }
    if (ui->get_current_row() != pos) {
        ui->set_current_row(pos);
        if (pos >= 0) ui->invoke_ensure_row_visible(pos);
    }
}

// Every viewer lets go of the entry it showed: a sound or voice line playing stops,
// and what its worker still owed that entry is dropped (test_ui_shell.cpp checks that
// every viewer fed in on_entry_applied is closed here).
void App::close_viewers() {
    if (anim) anim->entry_opened();
    if (pane_viewers) pane_viewers->entry_opened();
    if (audio) audio->entry_opened();
    if (anim_docs) anim_docs->entry_opened();
    if (portal) portal->entry_opened();
    if (content) content->entry_opened();
    if (content_tree) content_tree->entry_opened();
    if (cinematic) cinematic->entry_opened();
    if (composite) composite->entry_opened();
    if (model_collision) model_collision->entry_opened();
    if (web) web->entry_opened();
    if (fonts) fonts->entry_opened();
    if (material) material->entry_opened();
    if (tables) tables->entry_opened();
    // The classic pane's own clip (snd::play) is no viewer's: it stopped already, when
    // the selection started (announce_entry_opened) or the archive was installed. Not
    // here: these events are drained later, after a loose file may have been applied.
}

// Nothing selected: the header, its actions, the info and the status bar's selection
// say so (the archive was replaced, and the entry on show with it).
void App::clear_entry() {
    selected_base = applied_base = 0;
    if (similar) similar->entry_opened(0);
    kind_note.clear();
    viewer_id.clear();
    close_viewers();
    // The image and text views let go of the old archive's pixels and text too.
    if (pane_viewers) pane_viewers->entry_applied(0, 0);
    if (material) material->close();   // nothing selected: the material view lets go entirely
    ui->set_has_entry(false);
    ui->set_preview_title("");
    ui->set_preview_title_guess(false);
    ui->set_preview_title_asset(false);
    ui->set_preview_ids("");
    ui->set_preview_badge("");
    ui->set_preview_badge_cat(0);
    ui->set_preview_viewer("");
    ui->set_preview_summary("");
    ui->set_status_selection("");
    actions->set_vector(std::vector<Action>{});
    if (view_kind != 0) {
        view_kind = 0;
        ui->set_view_kind(0);
    }
    refresh_info(true);
}

void App::on_entry_applied(uint32_t base) {
    // A loose file (base 0) is applied with no EntryOpened before it.
    if (base == 0 && anim_docs) anim_docs->entry_opened();
    if (base == 0 && similar) similar->entry_opened(0);
    // Nor is the archive entry before it selected any more: its category note goes.
    if (base == 0) kind_note.clear();
    applied_base = base;
    ++applied_serial;
    if (base != 0 && base == selected_base) refresh_header(base);  // 0: a loose file
    else if (base == 0) refresh_header_loose();
    refresh_viewer();
    refresh_info(true);
    refresh_controls();
    if (anim && ctl_ids_ok) anim->entry_applied(base);
    if (pane_viewers) pane_viewers->entry_applied(base, view_kind);
    if (audio) audio->entry_applied(base);
    if (anim_docs) anim_docs->entry_applied(base);
    if (portal) portal->entry_applied(base, view_kind);
    if (content) content->entry_applied(base, view_kind);
    if (content_tree) content_tree->entry_applied(view_kind);
    if (cinematic) cinematic->entry_applied(base);
    if (composite) composite->entry_applied(base);
    if (model_collision) model_collision->entry_applied(base, view_kind);
    if (web) web->entry_applied(base);
    if (fonts) fonts->entry_applied(base);
    if (material) material->entry_applied(base);
    if (tables) tables->entry_applied(base, view_kind);
}

// A file opened from disk: its name and path, not the archive entry shown before it.
// So too a body a tool dressed: its own name.
bool App::refresh_header_loose() {
    if (const cm::MadePreview made = cm::made_preview(); !made.title.empty()) {
        ui->set_preview_title(ss(made.title));
        ui->set_preview_title_guess(false);
        ui->set_preview_title_asset(false);
        ui->set_preview_ids(ss(made.note));
        ui->set_preview_badge("Model");
        ui->set_preview_badge_cat(1);
        ui->set_status_selection(ss("Showing " + made.title));
        return true;
    }
    const std::wstring path = cm::loose_file_path();
    if (path.empty()) return false;
    const size_t slash = path.find_last_of(L"\\/");
    const std::string name = to_utf8(slash == std::wstring::npos ? path : path.substr(slash + 1));
    std::error_code ec;
    const uintmax_t bytes = std::filesystem::file_size(std::filesystem::path(path), ec);
    std::string ids = "Loose file";
    if (!ec) ids += "   " + cm::format_size(bytes);
    ids += "   " + to_utf8(path);
    ui->set_preview_title(ss(name));
    ui->set_preview_title_guess(false);
    ui->set_preview_title_asset(false);
    ui->set_preview_ids(ss(ids));
    ui->set_preview_badge(ss(std::string()));
    ui->set_preview_badge_cat(0);
    ui->set_status_selection(ss("Opened " + name));
    return true;
}

void App::refresh_header(uint32_t base) {
    const cm::RowName n = cm::row_name(base, true);
    ui->set_preview_title(ss(n.text));
    ui->set_preview_title_guess(n.guess);
    ui->set_preview_title_asset(!n.guess && !n.path.empty());
    std::string ids = "Base " + std::to_string(base);
    const std::vector<uint32_t> files = cm::file_ids_of_base(base);
    if (!files.empty()) {
        ids += "   File ";
        for (size_t i = 0; i < files.size() && i < 4; ++i) ids += (i ? ", " : "") + std::to_string(files[i]);
        if (files.size() > 4) ids += ", ...";
    }
    std::string badge, path = n.path;
    int tone = 0;
    kind_note.clear();
    if (cat) {
        auto it = cat->row_of_base.find(base);
        if (it != cat->row_of_base.end()) {
            const uint32_t r = it->second;
            if (cat->size[r]) ids += "   " + cm::format_size(cat->size[r]);
            badge = cat->labels[cat->label[r]];
            tone = cat->leaf_tone[cat->leaf[r]];
            if (cat->indexed) ids += "   " + cat->path_of_row(r);
            if (cat->indexed) kind_note = cm::kind_note(cat->kind_of_row(r));
            if (cat->indexed && cat->kind_of_row(r) == cm::Kind::Map) cm::want_map_names();
            if (path.empty()) {
                auto an = cat->asset_names.find(r);
                if (an != cat->asset_names.end()) path = an->second.path;
            }
        }
    }
    // Several maps can share the file or the name: which ones this is. The note has the
    // developers' word too, so a path that is only that word is not said twice.
    const std::string maps = files.empty() ? std::string() : cm::map_file_note(cm::map_names(), files.front());
    if (!path.empty() && (maps.empty() || path != cm::map_names().file_codename(files.front()))) ids += "   " + path;
    if (!maps.empty()) ids += "   " + maps;
    ui->set_preview_ids(ss(ids));
    ui->set_preview_badge(ss(badge));
    ui->set_preview_badge_cat(tone);
    ui->set_status_selection(ss("Selected " + std::to_string(base) + (n.text.empty() ? "" : (n.guess ? "  ~ " : !n.path.empty() ? "  \u25C7 " : "  ") + n.text)));
}

void App::refresh_viewer() {
    const cm::EntryFacts facts = cm::current_facts();
    const cm::ViewerSpec& v = cm::pick_viewer(facts);
    const cm::EntryHeader h = cm::current_header();
    std::string summary = h.summary;
    if (!h.kind_label.empty()) summary += (summary.empty() ? "" : "  ") + h.kind_label;
    // What the tree says of a model file without geometry, a glyph page, ...
    if (!kind_note.empty()) summary += (summary.empty() ? "" : "  ·  ") + kind_note;
    // Which chrome the viewer gets (ui/viewer.slint).
    const int kind = cm::view_kind_of(v.id, facts, ctl_ids_ok);
    if (kind != view_kind) {
        view_kind = kind;
        ui->set_view_kind(kind);
        refresh_controls();
        refresh_info(true);
    }
    // Content objects use this file: a button shows them (known once the object tree was read).
    const bool in_tree = selected_base != 0 && applied_base == selected_base && content_tree && content_tree->used(applied_base);
    const std::string key = std::string(v.id) + "|" + summary + (in_tree ? "|tree" : "");
    if (key == viewer_id) return;
    viewer_id = key;
    ui->set_preview_viewer(ss(v.host == cm::ViewerHost::None ? std::string() : v.label));
    ui->set_preview_summary(ss(summary));
    // The header's buttons: the viewer's own actions, and its exports behind one button.
    std::vector<Action> a;
    bool exports = false;
    for (const std::string& id : v.actions) {
        if (id.rfind("export.", 0) == 0) {
            exports = true;
            continue;
        }
        a.push_back(action_item(id, action_label(id)));
    }
    if (in_tree) a.push_back(action_item("go.content-object", action_label("go.content-object")));
    if (exports) a.push_back(action_item("@export", "Export..."));
    actions->set_vector(std::move(a));
}

void App::update_history_buttons() {
    // A link followed inside the Game Content viewer is a step too.
    ui->set_can_back(history.can_step(-1) || (content && content->can_step(-1)));
    ui->set_can_forward(history.can_step(1) || (content && content->can_step(1)));
}

void App::go_history(int step) {
    if (quitting) return;
    // A step before this one, or a click, may have opened an entry whose EntryOpened still
    // waits: with it unread the history is one entry behind and this step would cut it.
    drain_events();
    if (quitting) return;
    // The history names entries of one archive: none is opened in another.
    if (history.archive() != archive_seen || history.archive() != cm::archive_generation()) return;
    if (content && content->step(step)) return;
    const uint32_t base = history.step(step);
    if (!base) return;
    update_history_buttons();
    open_base(base);  // on_entry_opened finds it on show and adds nothing
}

// ------------------------------------------------- menus, commands, palette --

POINT App::to_screen(float x, float y) const {
    const float s = ui->window().scale_factor();
    POINT p{static_cast<LONG>(std::lround(x * s)), static_cast<LONG>(std::lround(y * s))};
    ClientToScreen(top, &p);
    return p;
}

void App::show_menu(int which, float x, float y) {
    if (!core_ready || quitting) return;
    // File, View and Tools are the classic menu bar's own popups, with their checks and
    // greyed items; Help is the shell's.
    const HMENU menu = which < 3 ? GetSubMenu(cm::core_menu(), which) : cm::help_menu();
    const POINT p = to_screen(x, y);
    const UINT_PTR id = cm::track_menu(menu, p.x, p.y);
    if (!id) return;
    if (const cm::Command* c = cm::command_for_menu_id(id)) run_command(c->id);
}

void App::show_filter_menu(int which, float x, float y) {
    if (!core_ready || quitting) return;
    const cm::FilterChoices c = cm::filter_choices(which);
    if (c.items.empty()) return;
    HMENU menu = CreatePopupMenu();
    for (size_t i = 0; i < c.items.size(); ++i)
        AppendMenuW(menu, MF_STRING | (static_cast<int>(i) == c.current ? MF_CHECKED : 0), i + 1, to_wide(c.items[i]).c_str());
    const POINT p = to_screen(x, y);
    const UINT_PTR id = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (!id || cm::filter_choices(which).items != c.items) return;   // an index opened meanwhile has its own list
    cm::set_filter_choice(which, static_cast<int>(id) - 1);  // FilterResult follows
    refresh_chips();
}

void App::show_row_menu(int pos, float x, float y) {
    if (!core_ready || quitting || !rows->cat || pos < 0 || pos >= static_cast<int>(rows->view->size())) return;
    const uint32_t row = (*rows->view)[static_cast<size_t>(pos)];
    const uint32_t base = rows->cat->base_id[row];
    const uint64_t gen = archive_seen;
    enum : UINT_PTR { Open = 1, Similar, Manifests, CopyId };
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, Open, L"Open");
    if (cm::is_mesh_kind(rows->cat->kind_of_row(row))) AppendMenuW(menu, MF_STRING, Similar, L"Similar models");
    AppendMenuW(menu, MF_STRING, Manifests, L"In which manifests?");
    AppendMenuW(menu, MF_STRING, CopyId, L"Copy base ID");
    const POINT p = to_screen(x, y);
    const UINT_PTR id = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (!id || quitting || gen != archive_seen || gen != cm::archive_generation()) return;   // the menu was another archive's
    if (id == Open) open_base(base);
    else if (id == Similar) similar->show(base);
    else if (id == Manifests) open_manifests_window(base);
    else if (copy_text(top, std::to_wstring(base))) ui->set_status_task(ss("Copied base ID " + std::to_string(base)));
}

void App::show_export_menu(float x, float y) {
    if (!core_ready || quitting) return;
    const cm::ViewerSpec& v = cm::pick_viewer(cm::current_facts());
    HMENU menu = CreatePopupMenu();
    for (const std::string& id : v.actions) {
        const cm::Command* c = cm::find_command(id);
        if (!c || !c->legacy_id || id.rfind("export.", 0) != 0) continue;
        AppendMenuW(menu, MF_STRING, c->legacy_id, to_wide(c->title).c_str());
    }
    const POINT p = to_screen(x, y);
    const cm::ShownEntry shown = cm::shown_entry();
    const UINT_PTR id = cm::track_menu(menu, p.x, p.y);
    DestroyMenu(menu);
    if (!id || cm::shown_entry() != shown) return;   // the menu was the last entry's
    if (const cm::Command* c = cm::command_for_menu_id(id)) run_command(c->id);
}

void App::refresh_chips() {
    static const char* const kLabels[] = {"Content", "Era", "Seen"};
    for (int i = 0; i < 3; ++i) {
        const cm::FilterChoices c = cm::filter_choices(i);
        FilterChip chip{};
        chip.label = kLabels[i];
        chip.value = c.current >= 0 && c.current < static_cast<int>(c.items.size()) ? ss(cm::filter_chip_value(kLabels[i], c.items[c.current])) : slint::SharedString("All");
        chip.active = c.current > 0;
        chip.available = c.available && c.items.size() > 1;
        if (static_cast<size_t>(i) >= chips->row_count()) {
            chips->push_back(chip);
        } else {
            const FilterChip old = *chips->row_data(i);
            if (old.value != chip.value || old.active != chip.active || old.available != chip.available) chips->set_row_data(i, chip);
        }
    }
}

bool App::run_command(std::string_view id) {
    if (!core_ready || quitting) return false;
    const cm::CommandRouter router{[](UINT_PTR legacy) { return cm::run_legacy_command(legacy); },
                                   [this](std::string_view shell_id) { return run_shell_command(shell_id); }};
    return cm::route_command(id, router);
}

bool App::run_shell_command(std::string_view id) {
    if (id == "view.tab-preview" || id == "view.tab-structure" || id == "view.tab-hex" || id == "view.tab-raw") {
        const cm::PreviewTab t = id == "view.tab-preview"     ? cm::PreviewTab::Preview
                                 : id == "view.tab-structure" ? cm::PreviewTab::Structure
                                 : id == "view.tab-hex"       ? cm::PreviewTab::Hex
                                                              : cm::PreviewTab::Raw;
        cm::set_preview_tab(t);
        ui->set_preview_tab(static_cast<int>(cm::preview_tab()));
        return true;
    }
    if (id == "go.back") return go_history(-1), true;
    if (id == "go.forward") return go_history(1), true;
    if (id == "go.search") {
        focus_shell();
        ui->invoke_focus_search();
        return true;
    }
    if (id == "view.anim-graph" || id == "view.anim-sequences") {
        // The anic file's two faces (shell_anim_docs.h).
        if (anim_docs) anim_docs->show_graph(id == "view.anim-graph");
        return true;
    }
    if (id == "go.open-in-map-window") {
        if (!cm::open_map_window_for_current())
            ui->set_status_task("Select a map entry first (Maps in the tree), or use Tools > Map Window.");
        return true;
    }
    if (id == "view.content-tree" || id == "go.content-object") {
        if (content_tree) id == "go.content-object" ? content_tree->show_file() : content_tree->show();
        // The tree took the Game content viewer's place: Back and Forward are the window's again.
        if (content && view_kind != 65) content->entry_applied(applied_base, view_kind);
        return true;
    }
    if (id == "view.content-xml" || id == "view.content-browser") {
        cm::set_content_tree_view(false);
        if (portal) portal->show_content_xml(id == "view.content-xml");
        if (content) content->entry_applied(applied_base, view_kind);
        return true;
    }
    if (id == "shell.save-content-xml") {
        if (portal) portal->save_content_xml();
        return true;
    }
    if (id == "view.cinematic-movie" || id == "view.cinematic-timeline") {
        if (cinematic) cinematic->show_movie(id == "view.cinematic-movie");
        return true;
    }
    if (id == "shell.palette") return open_palette(), true;
    if (id == "shell.command-bar") {
        if (!query.empty()) {
            query.clear();
            search_timer.stop();
            request_list();
        }
        cli->open_bar();
        return true;
    }
    if (id == "shell.cli-reference") return cli->open_reference(), true;
    if (id == "shell.output") return cli->toggle_output(), true;
    if (id == "shell.shortcuts") {
        focus_shell();
        ui->set_shortcuts_open(true);
        return true;
    }
    if (id == "shell.about") {
        focus_shell();
        ui->set_about_open(true);
        return true;
    }
    if (id == "shell.classic-next") {
        const bool on = !cm::classic_next_time();
        cm::set_classic_next_time(on);
        cm::check_help_item(cm::find_command("shell.classic-next")->shell_id, on);
        ui->set_status_task(on ? "The classic window opens next time (castlemist.exe --classic does the same once)."
                               : "The browser shell opens next time.");
        return true;
    }
    return false;
}

bool App::on_chord(const cm::KeyChord& chord) {
    // Ctrl+I: the inspector beside the viewer (a shell panel, not a classic command).
    if (chord.ctrl && !chord.shift && !chord.alt && (chord.key == "I" || chord.key == "i")) {
        if (!ui->get_has_entry()) return false;
        ui->invoke_toggle_inspector();
        return true;
    }
    const cm::Command* c = cm::command_for_chord(chord);
    if (!c || !core_ready || quitting) return false;
    // From the event loop: a command may open a dialog with its own message loop.
    const std::string id = c->id;
    slint::invoke_from_event_loop([this, id] { run_command(id); });
    return true;
}

void App::open_palette() {
    focus_shell();
    ui->set_about_open(false);
    ui->set_shortcuts_open(false);
    ui->set_palette_query("");
    fill_palette({});
    ui->set_palette_current(0);
    ui->set_palette_open(true);
    ui->invoke_focus_palette();
}

void App::fill_palette(const std::string& q) {
    std::vector<PaletteItem> v;
    for (const cm::Command* c : cm::filter_commands(q))
        v.push_back(palette_item(*c));
    palette->set_vector(std::move(v));
}

void App::focus_shell() {
    if (top && GetFocus() != top) SetFocus(top);
}

// -------------------------------------------------------------- entry point --

int run(HINSTANCE instance, int show_command) {
    // Slint's OpenGL renderer (FemtoVG) unless SLINT_BACKEND says otherwise. It draws
    // beside the embedded D3D11 surfaces (proto/slint-d3d-repro and the plan's P2.1).
    // Two fallbacks keep a machine without a usable GPU working:
    //   - Slint probes for an OpenGL 2 driver before it creates the window and takes
    //     its software renderer when there is none (a VM, a remote session);
    //   - a GPU renderer that starts but presents no frame within kFirstFrameBudget
    //     restarts the shell on the software renderer (App::try_start_core).
    // Set before the first Slint call: Slint reads it when it creates its backend.
    if (GetEnvironmentVariableW(L"SLINT_BACKEND", nullptr, 0) == 0) SetEnvironmentVariableW(L"SLINT_BACKEND", L"winit-femtovg");
    cm::prepare_ahead();
    App app(instance);
    return app.run(show_command);
}

} // namespace castlemist::shell
