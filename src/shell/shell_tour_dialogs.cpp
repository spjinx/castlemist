/// @file
/// @brief Screenshot tours of the shell's dialogs and of the preview pane's scroll
///        bars (shell_dialogs.h, make_dialog_tour).
///
/// CASTLEMIST_SHELL_TOUR=<dir> with CASTLEMIST_SHELL_TOUR_SET naming one of:
///   - dialogs-first-run: castlemist started with nothing open. The setup window as the
///     startup offers it, its Locations editor, a step running (the struct template,
///     cancelled again), the question its close button asks meanwhile, Data status with
///     its rows missing, and the decoder with the message it shows without a Gw2.dat.
///   - dialogs: with a Gw2.dat, its index and the template open. The setup window with
///     everything in place, Data status, and the decoder: a link decoded, resolved,
///     its model opened in the shell and its id searched for.
///   - scroll: every surface of the preview pane that scrolls (text, structure tree,
///     hex, string table, content browser, texture list, the Slint inspector panels),
///     one shot each, with what each scroll bar is and whether the wheel, the keys and
///     a drag move it written to tour.txt.
///   - unity-export: with a Gw2.dat, its index and the template open. Export to Unity
///     project: the Locations editor's Unity project row, a model with its Export to
///     Unity action, and the export's two messages (the replace question, answered
///     Cancel, and the message after it) for CASTLEMIST_SHELL_TOUR_UNITY, a folder an
///     earlier export wrote. The tour itself exports nothing and saves no setting.
/// Each writes PNGs and a tour.txt into <dir> and closes the application. Driven step
/// by step from timers, never by blocking the event loop.
///
/// The tours click nothing that changes a setting of the user's (the game folder, the
/// startup check box, Use for videos, the Locations editor's Save), build no index, and
/// never open the API keys window or check the keys online.

#include "shell_dialogs.h"

#include "shell_app.h"
#include "shell_popups.h"
#include "shell_win32.h"

#include "castlemist/ui/shell_unity.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using D = cm::Dialog;

class DialogTour {
public:
    DialogTour(App& a, std::filesystem::path d, std::string s) : app(a), dir(std::move(d)), set(std::move(s)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        fit_on_screen();
        g_tour = this;
        box_timer = SetTimer(nullptr, 0, 250, dismiss_message_boxes);
        if (set == "dialogs-first-run") {
            build_first_run();
            wait_ms(1500, [this] { next(); });
            return;
        }
        if (set == "dialogs") build_dialogs();
        else if (set == "unity-export") build_unity();
        else build_scroll();
        // CASTLEMIST_SHELL_TOUR_FROM=<n>: the scroll set from its n-th surface on, to look
        // at one state without the ones before it.
        if (const char* from = std::getenv("CASTLEMIST_SHELL_TOUR_FROM"); from && set == "scroll" && steps.size() > 1) {
            const size_t skip = std::min(steps.size() - 2, static_cast<size_t>(std::max(0, std::atoi(from))));
            steps.erase(steps.begin() + 1, steps.begin() + 1 + static_cast<std::ptrdiff_t>(skip));
        }
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
                       next();
                   },
                   120000);
    }

    ~DialogTour() {
        if (box_timer) KillTimer(nullptr, box_timer);
        if (g_tour == this) g_tour = nullptr;
    }

private:
    App& app;
    std::filesystem::path dir;
    std::string set;
    UINT_PTR box_timer = 0;
    static inline DialogTour* g_tour = nullptr;

    // A message box of the classic main window (the index build says "cancelled" in one)
    // runs its own message loop, in which Slint's timers, and so this tour, stand still.
    // A Win32 timer still fires there: it writes the box's text to the log and clicks OK.
    static void CALLBACK dismiss_message_boxes(HWND, UINT, UINT_PTR, DWORD) {
        if (!g_tour) return;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND h, LPARAM) -> BOOL {
            wchar_t cls[32] = L"";
            GetClassNameW(h, cls, 32);
            if (wcscmp(cls, L"#32770") != 0 || !IsWindowVisible(h)) return TRUE;
            wchar_t body[600] = L"";
            if (const HWND label = GetDlgItem(h, 0xFFFF)) GetWindowTextW(label, body, 600);
            g_tour->log << "  (a classic message box: \"" << one_line(to_utf8(body)) << "\": dismissed)\n";
            g_tour->log.flush();
            PostMessageW(h, WM_COMMAND, GetDlgItem(h, IDOK) ? IDOK : GetDlgItem(h, IDNO) ? IDNO : IDCANCEL, 0);
            return TRUE;
        }, 0);
    }
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;

    Dialogs& dlg() { return *app.dialogs; }

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "set " << set << ", window " << w << " x " << h << " in a work area of " << (work.right - work.left) << " x "
            << (work.bottom - work.top) << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }
    void next() {
        if (at >= steps.size()) return finish();
        auto& s = steps[at++];
        s([this] { wait_ms(60, [this] { next(); }); });
    }
    void finish() {
        log << "done\n";
        log.flush();
        cm::request_close();
    }
    void wait_ms(int ms, std::function<void()> then) {
        timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then));
    }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 20000, const char* what = "") {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll, what] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without: " << what << ")\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(40), *poll);
        };
        (*poll)();
    }
    void shot(HWND window, const char* name, std::function<void()> then, int settle_ms = 700) {
        if (!window) {
            log << "shot " << name << " FAILED (no window)\n";
            return then();
        }
        wait_ms(settle_ms, [this, window, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (window == app.top && cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(window, (dir / name).string(), overlays);
            RECT wr{};
            GetWindowRect(window, &wr);
            RECT work{};
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
            const bool inside = wr.left >= work.left && wr.top >= work.top && wr.right <= work.right && wr.bottom <= work.bottom;
            log << "shot " << name << (ok ? " ok" : " FAILED") << " (" << (wr.right - wr.left) << " x " << (wr.bottom - wr.top)
                << (inside ? ", on screen" : ", NOT fully on screen") << ")\n";
            log.flush();
            std::error_code ec;
            std::filesystem::remove(dir / "view.bmp", ec);
            then();
        });
    }
    std::string text(D d, int id) { return to_utf8(cm::dialog_control(d, id).text); }
    static std::string one_line(std::string s) {
        std::replace(s.begin(), s.end(), '\n', ' ');
        s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
        return s;
    }

    // ------------------------------------------------------------ dialogs --

    /// Every control of @p d as the control map names it: what its Slint element shows.
    void dump(D d, const char* what) {
        log << what << ":\n";
        for (const cm::DialogControl& c : cm::dialog_controls(d)) {
            const cm::DialogControlState s = cm::dialog_control(d, c.id);
            log << "  " << c.id << " " << (c.slint ? c.slint : "-") << (s.exists ? "" : " MISSING") << (s.shown ? "" : " hidden")
                << (s.enabled ? "" : " disabled") << (s.checked ? " checked" : "");
            if (c.kind == cm::DialogControlKind::Progress) log << " " << s.value << "/" << s.max;
            if (c.kind == cm::DialogControlKind::List) {
                const cm::DialogList l = cm::dialog_list(d, c.id);
                log << " " << l.rows.size() << " rows, selected " << l.selected;
                for (const cm::DialogListRow& r : l.rows)
                    log << "\n      [" << r.tone << "] " << (r.cells.size() > 0 ? to_utf8(r.cells[0]) : "") << " | "
                        << (r.cells.size() > 1 ? to_utf8(r.cells[1]) : "") << " | " << (r.cells.size() > 2 ? one_line(to_utf8(r.cells[2])) : "");
            } else if (!s.text.empty()) {
                log << " tone " << s.tone << " \"" << one_line(to_utf8(s.text)).substr(0, 150) << "\"";
            }
            log << "\n";
        }
        log.flush();
    }
    /// The classic window behind @p d must exist and must not be on show.
    void model_report(D d) {
        const HWND model = cm::dialog_model(d);
        const HWND window = dlg().window(d);
        wchar_t cls[64] = L"";
        if (window) GetClassNameW(window, cls, 64);
        log << "  " << to_utf8(cm::dialog_title(d)) << ": classic window " << (model ? "exists" : "MISSING") << ", "
            << (model && IsWindowVisible(model) ? "VISIBLE (wrong)" : "hidden") << "; Slint window "
            << (window ? "on show" : "NOT on show") << ", class " << to_utf8(cls) << ", owner "
            << (window && GetWindow(window, GW_OWNER) == app.top ? "the shell" : "NOT the shell") << "\n";
    }
    void open_by_command(const char* command, D d, std::function<void()> done) {
        log << command << ": " << (app.run_command(command) ? "routed" : "NOT routed") << "\n";
        wait_until([this, d] { return dlg().window(d) != nullptr; }, [this, d, done] {
            model_report(d);
            done();
        }, 8000, "the dialog's window");
    }
    void click(D d, int id) { cm::dialog_click(d, id); }
    void close_dialog(D d, int close_id, std::function<void()> done) {
        click(d, close_id);
        wait_until([this, d] { return dlg().window(d) == nullptr; }, [this, d, done] {
            log << "  closed " << to_utf8(cm::dialog_title(d)) << ": " << (dlg().window(d) ? "STILL ON SHOW" : "yes")
                << ", classic window " << (cm::dialog_model(d) ? "STILL THERE" : "gone") << "\n";
            done();
        }, 6000, "the dialog closing");
    }

    bool running(int step) { return text(D::Setup, cm::setup_ctl::kStateFirst + step).rfind("Running", 0) == 0; }
    /// Whether top-level window @p a is over @p b (the foreground is not the tour's to take).
    static bool above(HWND a, HWND b) {
        if (!a || !b) return false;
        for (HWND h = GetWindow(a, GW_HWNDNEXT); h; h = GetWindow(h, GW_HWNDNEXT))
            if (h == b) return true;
        return false;
    }

    void build_first_run() {
        namespace sw = cm::setup_ctl;
        steps.push_back([this](auto done) {  // the startup offer
            log << "archive open: " << (cm::archive_loaded() ? "yes" : "no") << ", index open: " << (cm::index_open() ? "yes" : "no") << "\n";
            wait_until([this] { return dlg().window(D::Setup) != nullptr; }, [this, done] {
                const bool offered = dlg().window(D::Setup) != nullptr;
                log << "setup offered at startup: " << (offered ? "yes, as the shell's window" : "NO") << "\n";
                if (offered) {
                    model_report(D::Setup);
                    return done();
                }
                open_by_command("tools.setup", D::Setup, done);
            }, 6000, "the startup offer");
        });
        steps.push_back([this](auto done) {
            wait_ms(2500, [this, done] {  // the first Data status check
                dump(D::Setup, "setup, nothing open");
                shot(dlg().window(D::Setup), "setup-01-first-run.png", done);
            });
        });
        steps.push_back([this](auto done) {  // the Locations editor (nothing is saved)
            click(D::Setup, sw::kLocations);
            wait_until([] { return cm::dialog_open(D::Locations); }, [this, done] {
                wait_ms(300, [this, done] {
                    dump(D::Locations, "locations");
                    shot(dlg().window(D::Setup), "setup-02-locations.png", [this, done] {
                        click(D::Locations, cm::locations_ctl::kCancel);
                        wait_until([] { return !cm::dialog_open(D::Locations); }, [this, done] {
                            log << "  locations cancelled: " << (cm::dialog_open(D::Locations) ? "STILL OPEN" : "closed") << "\n";
                            done();
                        }, 4000, "the editor closing");
                    });
                });
            }, 4000, "the Locations editor");
        });
        steps.push_back([this](auto done) {  // Data status, from the setup window's button
            click(D::Setup, sw::kStatus);
            wait_until([this] { return dlg().window(D::DataStatus) != nullptr; }, [this, done] {
                model_report(D::DataStatus);
                wait_ms(2000, [this, done] {
                    dump(D::DataStatus, "data status, nothing open");
                    shot(dlg().window(D::DataStatus), "data-01-first-run.png", [this, done] {
                        cm::dialog_list_select(D::DataStatus, cm::data_ctl::kList, 0);
                        wait_ms(300, [this, done] {
                            log << "  row 0 selected: fix button \"" << text(D::DataStatus, cm::data_ctl::kFix) << "\""
                                << (cm::dialog_control(D::DataStatus, cm::data_ctl::kFix).enabled ? "" : " (disabled)") << "\n";
                            shot(dlg().window(D::DataStatus), "data-02-row-selected.png",
                                 [this, done] { close_dialog(D::DataStatus, cm::data_ctl::kClose, done); });
                        });
                    });
                });
            }, 6000, "Data status");
        });
        steps.push_back([this](auto done) { decoder_first_run(done); });
        steps.push_back([this](auto done) {  // step 1 running: the game's Gw2.dat is opened
            const cm::DialogControlState run = cm::dialog_control(D::Setup, sw::kRunFirst);
            log << "step 1 button: \"" << to_utf8(run.text) << "\"" << (run.enabled ? "" : " (disabled)") << "\n";
            if (!run.enabled || run.text.find(L"Open") == std::wstring::npos) return done();
            click(D::Setup, sw::kRunFirst);
            wait_until([this] { return running(0); }, [this, done] {
                log << "opening: step 1 \"" << text(D::Setup, sw::kStateFirst) << "\"; detail \"" << one_line(text(D::Setup, sw::kDetailFirst))
                    << "\"\n";
                shot(dlg().window(D::Setup), "setup-03-opening.png", [this, done] {
                    wait_until([this] { return text(D::Setup, sw::kStateFirst) == "Done"; }, [this, done] {
                        log << "  step 1 \"" << text(D::Setup, sw::kStateFirst) << "\"; note \"" << one_line(text(D::Setup, sw::kNote)) << "\"\n";
                        done();
                    }, 60000, "Gw2.dat open");
                }, 120);
            }, 5000, "step 1 running");
        });
        steps.push_back([this](auto done) {  // the title bar's close button while the template is generated
            const cm::DialogControlState run = cm::dialog_control(D::Setup, sw::kRunFirst + 1);
            log << "step 2 button: \"" << to_utf8(run.text) << "\"" << (run.enabled ? "" : " (disabled)") << "\n";
            if (!run.enabled || run.text.find(L"Generate") == std::wstring::npos) return done();
            click(D::Setup, sw::kRunFirst + 1);
            // The generator takes well under a second here: the close comes as soon as it runs.
            wait_until([this] { return running(1); }, [this, done] {
                PostMessageW(dlg().window(D::Setup), WM_CLOSE, 0, 0);
                wait_until([this] { return dlg().prompt_open(D::Setup) || !dlg().window(D::Setup); }, [this, done] {
                    log << "close while generating asks: " << (dlg().prompt_open(D::Setup) ? "yes" : "NO (it had finished)") << " \""
                        << one_line(to_utf8(dlg().prompt_text(D::Setup))) << "\"\n";
                    if (!dlg().prompt_open(D::Setup)) return done();
                    shot(dlg().window(D::Setup), "setup-04-close-question.png", [this, done] {
                        dlg().answer(D::Setup, IDNO);
                        wait_ms(1500, [this, done] {
                            log << "  answered No: window " << (dlg().window(D::Setup) ? "still on show" : "CLOSED") << ", step 2 \""
                                << text(D::Setup, sw::kStateFirst + 1) << "\"; note \"" << one_line(text(D::Setup, sw::kNote)) << "\"\n";
                            done();
                        });
                    });
                }, 4000, "the question");
            }, 8000, "step 2 running");
        });
        steps.push_back([this](auto done) {  // whatever happened above, the setup window is open for what follows
            if (dlg().window(D::Setup)) return done();
            open_by_command("tools.setup", D::Setup, done);
        });
        steps.push_back([this](auto done) {  // step 3 running: an index build, cancelled after a few seconds
            wait_until([this] { return cm::dialog_control(D::Setup, sw::kRunFirst + 2).enabled; }, [this, done] {
                const cm::DialogControlState run = cm::dialog_control(D::Setup, sw::kRunFirst + 2);
                log << "step 3 button: \"" << to_utf8(run.text) << "\"" << (run.enabled ? "" : " (disabled)") << "\n";
                if (!run.enabled || run.text.find(L"Build") == std::wstring::npos) return done();
                click(D::Setup, sw::kRunFirst + 2);
                wait_until([this] { return running(2) || dlg().prompt_open(D::Setup); }, [this, done] {
                    if (dlg().prompt_open(D::Setup)) {
                        // Where it would build already holds an index: leave it alone.
                        log << "index build asks: \"" << one_line(to_utf8(dlg().prompt_text(D::Setup))) << "\"\n";
                        return shot(dlg().window(D::Setup), "setup-05-index-question.png", [this, done] {
                            dlg().answer(D::Setup, IDCANCEL);
                            wait_ms(500, done);
                        });
                    }
                    wait_ms(3500, [this, done] {
                        const cm::DialogControlState bar = cm::dialog_control(D::Setup, sw::kProgressFirst + 2);
                        log << "building: step 3 \"" << text(D::Setup, sw::kStateFirst + 2) << "\", button \"" << text(D::Setup, sw::kRunFirst + 2)
                            << "\", progress " << (bar.shown ? "shown " : "hidden ") << bar.value << "/" << bar.max << "; detail \""
                            << one_line(text(D::Setup, sw::kDetailFirst + 2)) << "\"; Locations "
                            << (cm::dialog_control(D::Setup, sw::kLocations).enabled ? "enabled" : "disabled") << "\n";
                        shot(dlg().window(D::Setup), "setup-05-index-building.png", [this, done] {
                            if (running(2)) click(D::Setup, sw::kRunFirst + 2);  // Cancel
                            wait_until([this] { return !running(2); }, [this, done] {
                                wait_ms(1000, [this, done] {
                                    log << "  after Cancel: step 3 \"" << text(D::Setup, sw::kStateFirst + 2) << "\"; note \""
                                        << one_line(text(D::Setup, sw::kNote)) << "\"\n";
                                    shot(dlg().window(D::Setup), "setup-06-cancelled.png", done);
                                });
                            }, 120000, "the index build stopping");
                        }, 200);
                    });
                }, 8000, "step 3 running");
            }, 20000, "step 3's button");
        });
        steps.push_back([this](auto done) { close_dialog(D::Setup, sw::kClose, done); });
    }

    void decoder_first_run(std::function<void()> done) {
        namespace cl = cm::chat_ctl;
        open_by_command("tools.chat-link", D::ChatLink, [this, done] {
            shot(dlg().window(D::ChatLink), "chat-01-empty.png", [this, done] {
                dlg().set_link("[&AgH1WQAA]");
                click(D::ChatLink, cl::kDecode);
                wait_until([this] { return !text(D::ChatLink, cl::kOutput).empty(); }, [this, done] {
                    dump(D::ChatLink, "decoder, a link decoded");
                    shot(dlg().window(D::ChatLink), "chat-02-decoded.png", [this, done] {
                        click(D::ChatLink, cl::kResolve);  // no Gw2.dat: the classic window says so in a message box
                        wait_until([this] { return dlg().prompt_open(D::ChatLink); }, [this, done] {
                            log << "resolve without a Gw2.dat asks: " << (dlg().prompt_open(D::ChatLink) ? "yes" : "NO") << " \""
                                << one_line(to_utf8(dlg().prompt_text(D::ChatLink))) << "\"\n";
                            shot(dlg().window(D::ChatLink), "chat-03-message.png", [this, done] {
                                dlg().answer(D::ChatLink, IDOK);
                                wait_ms(300, [this, done] { close_dialog(D::ChatLink, cl::kClose, done); });
                            });
                        }, 4000, "the message");
                    });
                }, 4000, "the readout");
            });
        });
    }

    void build_dialogs() {
        namespace sw = cm::setup_ctl;
        namespace cl = cm::chat_ctl;
        steps.push_back([this](auto done) {
            log << "archive open: " << (cm::archive_loaded() ? "yes" : "no") << ", index open: " << (cm::index_open() ? "yes" : "no")
                << "; setup window at startup: " << (dlg().window(D::Setup) ? "ON SHOW (not expected)" : "not offered") << "\n";
            open_by_command("tools.setup", D::Setup, [this, done] {
                wait_ms(3000, [this, done] {
                    dump(D::Setup, "setup, everything open");
                    shot(dlg().window(D::Setup), "setup-06-all-set.png", done);
                });
            });
        });
        steps.push_back([this](auto done) {  // the status bar's badge runs this command
            open_by_command("tools.data-status", D::DataStatus, [this, done] {
                wait_ms(2500, [this, done] {
                    dump(D::DataStatus, "data status, everything open");
                    shot(dlg().window(D::DataStatus), "data-03-all-open.png", [this, done] {
                        // The first row that has a fix.
                        const cm::DialogList l = cm::dialog_list(D::DataStatus, cm::data_ctl::kList);
                        int row = 0;
                        for (size_t i = 0; i < l.rows.size(); ++i)
                            if (l.rows[i].tone == 2 || l.rows[i].tone == 3) {
                                row = static_cast<int>(i);
                                break;
                            }
                        cm::dialog_list_select(D::DataStatus, cm::data_ctl::kList, row);
                        wait_ms(300, [this, done, row] {
                            log << "  row " << row << " selected: fix button \"" << text(D::DataStatus, cm::data_ctl::kFix) << "\""
                                << (cm::dialog_control(D::DataStatus, cm::data_ctl::kFix).enabled ? "" : " (disabled)") << "\n";
                            shot(dlg().window(D::DataStatus), "data-04-row-selected.png", [this, done] {
                                // Set up castlemist... from here raises the setup window, already open.
                                const int before = dlg().presented;
                                click(D::DataStatus, cm::data_ctl::kSetup);
                                wait_ms(500, [this, done, before] {
                                    log << "  Set up castlemist... with the setup window open: "
                                        << (above(dlg().window(D::Setup), dlg().window(D::DataStatus)) ? "raised it over Data status"
                                                                                                           : "did not raise it")
                                        << ", windows shown " << before << " -> " << dlg().presented << "\n";
                                    close_dialog(D::DataStatus, cm::data_ctl::kClose,
                                                 [this, done] { close_dialog(D::Setup, cm::setup_ctl::kClose, done); });
                                });
                            });
                        });
                    });
                });
            });
        });
        steps.push_back([this](auto done) {  // the decoder: decode, resolve
            open_by_command("tools.chat-link", D::ChatLink, [this, done] {
                const char* link = std::getenv("CASTLEMIST_SHELL_TOUR_LINK");
                dlg().set_link(link && *link ? link : "[&AgH1WQAA]");
                click(D::ChatLink, cl::kDecode);
                wait_until([this] { return !text(D::ChatLink, cl::kOutput).empty(); }, [this, done] {
                    log << "decoded: status \"" << text(D::ChatLink, cl::kStatus) << "\"\n";
                    click(D::ChatLink, cl::kResolve);
                    wait_ms(600, [this, done] {
                        log << "resolve: status \"" << text(D::ChatLink, cl::kStatus) << "\"\n";
                        shot(dlg().window(D::ChatLink), "chat-04-resolving.png", [this, done] {
                            // The content map is built once from the cntc packs; then the ids show.
                            wait_until([this] { return text(D::ChatLink, cl::kStatus).find(" found for ") != std::string::npos; }, [this, done] {
                                dump(D::ChatLink, "decoder, resolved");
                                shot(dlg().window(D::ChatLink), "chat-05-resolved.png", done);
                            }, 300000, "the content map");
                        }, 200);
                    });
                }, 4000, "the readout");
            });
        });
        steps.push_back([this](auto done) {  // Open model: the entry opens in the shell
            const size_t rows_before = app.rows->view->size();
            const uint32_t applied_before = app.applied_base;
            click(D::ChatLink, cl::kOpenModel);
            wait_until([this, applied_before] { return app.applied_base != applied_before; }, [this, done, rows_before] {
                wait_ms(1500, [this, done, rows_before] {
                    log << "Open model: entry " << app.applied_base << " on show, viewer " << app.viewer_id << "; list rows "
                        << rows_before << " -> " << app.rows->view->size() << " (search \"" << app.query << "\"); status \""
                        << to_utf8(cm::status_text()) << "\"\n";
                    shot(app.top, "chat-06-model-opened.png", done);
                });
            }, 15000, "the model opening");
        });
        steps.push_back([this](auto done) {  // id->file: the id goes to the shell's search box
            click(D::ChatLink, cl::kSearchFile);
            wait_until([this] { return !app.query.empty() && !app.list_busy; }, [this, done] {
                wait_ms(1200, [this, done] {
                    log << "id->file: search \"" << app.query << "\", " << app.rows->view->size() << " rows, node " << app.node << "\n";
                    shot(app.top, "chat-07-searched.png",
                         [this, done] { shot(dlg().window(D::ChatLink), "chat-08-after.png", [this, done] {
                             close_dialog(D::ChatLink, cm::chat_ctl::kClose, done);
                         }); });
                });
            }, 8000, "the search");
        });
    }

    // ------------------------------------------------------------- scroll --

    uint32_t model_base = 0, text_base = 0, strs_base = 0, cntc_base = 0, map_base = 0, texture_base = 0;

    void pick() {
        const cm::Catalog& c = *app.cat;
        for (uint32_t r = 0; r < c.rows(); ++r) {
            const cm::Kind k = c.kind_of_row(r);
            const uint64_t size = c.size[r];
            if (!model_base && cm::is_mesh_kind(c.kind_of_row(r)) && size > 400000 && size < 3000000) {
                auto an = c.asset_names.find(r);
                if (an != c.asset_names.end() && an->second.path.find("Creature") != std::string::npos) model_base = c.base_id[r];
            }
            if (!text_base && cm::is_text(k) && size > 20000 && size < 400000)
                text_base = c.base_id[r];
            if (!strs_base && cm::is_strings(k) && size > 60000 && size < 3000000) strs_base = c.base_id[r];
            if (!cntc_base && k == cm::Kind::GameContent && size > 200000 && size < 30000000) cntc_base = c.base_id[r];
            if (!map_base && k == cm::Kind::Map && size > 3000000 && size < 12000000) map_base = c.base_id[r];
            if (!texture_base && k == cm::Kind::TexGeneric && size > 300000 && size < 6000000) texture_base = c.base_id[r];
        }
        for (uint32_t r = 0; r < c.rows() && !model_base; ++r)
            if (cm::is_mesh_kind(c.kind_of_row(r)) && c.size[r] > 400000) model_base = c.base_id[r];
        // CASTLEMIST_SHELL_TOUR_TEXTURE=<base id>: that image instead of the first one found.
        if (const char* t = std::getenv("CASTLEMIST_SHELL_TOUR_TEXTURE"); t && std::atoi(t) > 0)
            texture_base = static_cast<uint32_t>(std::atoi(t));
        log << "model " << model_base << "\ntext " << text_base << "\nstrings " << strs_base << "\ncontent " << cntc_base << "\nmap "
            << map_base << "\ntexture " << texture_base << "\n";
    }
    int node_of_base(uint32_t base) const {
        auto it = app.cat->row_of_base.find(base);
        if (it == app.cat->row_of_base.end()) return 0;
        return app.cat->leaf_node[app.cat->leaf[it->second]];
    }
    void open(uint32_t base, int settle_ms, std::function<void()> done) {
        if (!base) {
            log << "  no entry of that kind\n";
            return done();
        }
        app.select_node(node_of_base(base));
        wait_until([this] { return !app.list_busy; }, [this, base, settle_ms, done] {
            int pos = -1;
            auto it = app.cat->row_of_base.find(base);
            if (it != app.cat->row_of_base.end()) {
                const auto& v = *app.rows->view;
                auto f = std::find(v.begin(), v.end(), it->second);
                if (f != v.end()) pos = static_cast<int>(f - v.begin());
            }
            if (pos >= 0) {
                app.ui->set_current_row(pos);
                app.ui->invoke_ensure_row_visible(pos);
                app.activate(pos, true);
            } else {
                app.open_base(base);
            }
            wait_until([this, base] { return app.applied_base == base; }, [this, settle_ms, done] { wait_ms(settle_ms, done); },
                       30000, "the preview");
        });
    }

    struct Bar {
        HWND window = nullptr;
        std::string cls;
        bool vertical = true;
        SCROLLINFO info{};
    };
    /// Every window of the classic pane that is on show and can scroll, with its ranges.
    std::vector<Bar> scrollers() {
        std::vector<Bar> out;
        const HWND core = cm::core_window();
        if (!core) return out;
        struct Ctx {
            std::vector<Bar>* out;
        } ctx{&out};
        EnumChildWindows(core, [](HWND h, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            RECT rc{};
            GetClientRect(h, &rc);
            if (!IsWindowVisible(h) || rc.right < 24 || rc.bottom < 24) return TRUE;
            wchar_t cls[64] = L"";
            GetClassNameW(h, cls, 64);
            for (const int which : {SB_VERT, SB_HORZ}) {
                Bar b;
                b.window = h;
                b.cls = to_utf8(cls);
                b.vertical = which == SB_VERT;
                b.info.cbSize = sizeof(b.info);
                b.info.fMask = SIF_ALL;
                if (!GetScrollInfo(h, which, &b.info)) continue;
                if (b.info.nMax - b.info.nMin + 1 <= static_cast<int>(b.info.nPage) || b.info.nMax <= b.info.nMin) continue;
                // A bar that was never set up answers with the default range 0..100: not a surface.
                SCROLLBARINFO sbi{};
                sbi.cbSize = sizeof(sbi);
                if (b.info.nPage == 0 && GetScrollBarInfo(h, which == SB_VERT ? OBJID_VSCROLL : OBJID_HSCROLL, &sbi) &&
                    (sbi.rgstate[0] & STATE_SYSTEM_INVISIBLE))
                    continue;
                c->out->push_back(b);
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        return out;
    }
    static int pos_of(const Bar& b) {
        SCROLLINFO si{};
        si.cbSize = sizeof(si);
        si.fMask = SIF_POS;
        GetScrollInfo(b.window, b.vertical ? SB_VERT : SB_HORZ, &si);
        return si.nPos;
    }
    /// The shell's thin bar over @p b's edge, if there is one (src/ui/thin_scroll.cpp).
    static HWND thin_bar(const Bar& b) {
        struct Ctx {
            const Bar* bar;
            HWND found;
        } ctx{&b, nullptr};
        const auto find = [](HWND h, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<Ctx*>(lp);
            wchar_t cls[64] = L"";
            GetClassNameW(h, cls, 64);
            if (wcscmp(cls, L"CmThinScroll") != 0 || !IsWindowVisible(h)) return TRUE;
            if (reinterpret_cast<HWND>(GetPropW(h, L"CmThinScrollTarget")) != c->bar->window) return TRUE;
            if ((GetPropW(h, L"CmThinScrollVertical") != nullptr) != c->bar->vertical) return TRUE;
            c->found = h;
            return FALSE;
        };
        EnumChildWindows(GetParent(b.window), find, reinterpret_cast<LPARAM>(&ctx));
        if (!ctx.found) EnumChildWindows(b.window, find, reinterpret_cast<LPARAM>(&ctx));
        return ctx.found;
    }
    /// What each scroll bar on show is, and whether the wheel, the keys and a drag move it.
    void audit(const char* what) {
        const std::vector<Bar> bars = scrollers();
        log << what << ": " << bars.size() << " scrolling surface(s) on show\n";
        for (const Bar& b : bars) {
            RECT rc{}, wr{};
            GetClientRect(b.window, &rc);
            GetWindowRect(b.window, &wr);
            const LONG style = GetWindowLongW(b.window, GWL_STYLE);
            const bool native = (style & (b.vertical ? WS_VSCROLL : WS_HSCROLL)) != 0;
            const int nc = b.vertical ? (wr.right - wr.left) - rc.right : (wr.bottom - wr.top) - rc.bottom;
            const HWND thin = thin_bar(b);
            log << "  " << b.cls << " " << rc.right << " x " << rc.bottom << (b.vertical ? " vertical" : " horizontal") << ": range "
                << b.info.nMin << ".." << b.info.nMax << ", page " << b.info.nPage << ", at " << b.info.nPos << "; stock Win32 bar "
                << (!(native && nc >= 10) ? "not on show" : thin ? "covered" : "ON SHOW") << " (non-client " << nc << " px); shell bar "
                << (thin ? "on show" : "none");
            if (thin) {
                RECT tr{};
                GetWindowRect(thin, &tr);
                log << " (" << (tr.right - tr.left) << " x " << (tr.bottom - tr.top) << ")";
            }
            log << "\n";
            if (!b.vertical) {
                // A drag of the shell bar's thumb, 60 px to the right.
                if (thin) {
                    RECT tr{};
                    GetClientRect(thin, &tr);
                    const int h0 = pos_of(b);
                    SendMessageW(thin, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(6, tr.bottom / 2));
                    SendMessageW(thin, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(66, tr.bottom / 2));
                    SendMessageW(thin, WM_LBUTTONUP, 0, MAKELPARAM(66, tr.bottom / 2));
                    const int h1 = pos_of(b);
                    log << "    drag 60 px " << h0 << " -> " << h1 << (h1 != h0 ? " ok" : " NO MOVE") << "\n";
                }
                continue;
            }
            // The wheel, three notches down.
            const int p0 = pos_of(b);
            POINT centre{(wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2};
            SendMessageW(b.window, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-3 * WHEEL_DELTA)), MAKELPARAM(centre.x, centre.y));
            const int p1 = pos_of(b);
            // Page Down; twice in a list, whose first one only moves the focus to the last row on show.
            for (int press = 0; press < (b.cls == "SysListView32" ? 2 : 1); ++press) {
                SendMessageW(b.window, WM_KEYDOWN, VK_NEXT, 0);
                SendMessageW(b.window, WM_KEYUP, VK_NEXT, 0);
            }
            const int p2 = pos_of(b);
            log << "    wheel " << p0 << " -> " << p1 << (p1 != p0 ? " ok" : " NO MOVE") << "; Page Down " << p1 << " -> " << p2
                << (p2 != p1 ? " ok" : " NO MOVE");
            if (thin) {
                // A drag of the shell bar's thumb, from where it is to 60 px further down.
                RECT tr{};
                GetClientRect(thin, &tr);
                const int range = std::max(1, b.info.nMax - b.info.nMin + 1 - static_cast<int>(b.info.nPage));
                const int thumb_h = std::max(24, static_cast<int>(tr.bottom * static_cast<double>(b.info.nPage) / (b.info.nMax - b.info.nMin + 1)));
                const int y = static_cast<int>((tr.bottom - thumb_h) * static_cast<double>(p2 - b.info.nMin) / range) + thumb_h / 2;
                SendMessageW(thin, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(tr.right / 2, y));
                SendMessageW(thin, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(tr.right / 2, y + 60));
                SendMessageW(thin, WM_LBUTTONUP, 0, MAKELPARAM(tr.right / 2, y + 60));
                const int p3 = pos_of(b);
                log << "; drag 60 px " << p2 << " -> " << p3 << (p3 != p2 ? " ok" : " NO MOVE");
            }
            log << "\n";
        }
        log.flush();
    }
    void surface(const char* what, const char* file, std::function<void()> done) {
        wait_ms(500, [this, what, file, done] {
            shot(app.top, file, [this, what, done] {
                audit(what);  // after the shot: it scrolls
                done();
            });
        });
    }

    // ------------------------------------------------------- unity-export --

    /// CASTLEMIST_SHELL_TOUR_UNITY: the earlier export's project, kind and name, as
    /// plan_unity_export reads them (read only: plan writes nothing).
    castlemist::exportgltf::UnityTarget unity_plan() {
        namespace eg = castlemist::exportgltf;
        namespace fs = std::filesystem;
        eg::UnityTarget none;
        const char* env = std::getenv("CASTLEMIST_SHELL_TOUR_UNITY");
        if (!env || !*env) {
            none.why = "CASTLEMIST_SHELL_TOUR_UNITY is not set";
            return none;
        }
        const fs::path folder = fs::u8path(env).lexically_normal();
        fs::path project;
        for (fs::path p = folder; p.has_parent_path() && p != p.parent_path(); p = p.parent_path())
            if (p.filename() == "Assets") {
                project = p.parent_path();
                break;
            }
        const std::string up = folder.parent_path().filename().string();
        const eg::UnityKind kind = up == "Models" ? eg::UnityKind::Model : up == "NPCs" ? eg::UnityKind::Npc
                                 : up == "Avatars" ? eg::UnityKind::Avatar : eg::UnityKind::World;
        const std::u8string name = folder.filename().u8string();
        // The earlier export's own source (its marker), so the plan finds it as Castlemist's.
        return eg::plan_unity_export(project, kind, std::string(name.begin(), name.end()), eg::unity_marker_source(folder));
    }
    void notice_shot(const char* name, std::function<void()> then) {
        wait_until([this] { return app.popups->notice_window() != nullptr; }, [this, name, then] {
            log << "  notice: \"" << one_line(to_utf8(app.popups->notice_text())) << "\"\n";
            shot(app.popups->notice_window(), name, then);
        }, 4000, "the notice");
    }

    void build_unity() {
        namespace sw = cm::setup_ctl;
        namespace eg = castlemist::exportgltf;
        steps.push_back([this](auto done) {  // the Locations editor's Unity project row (nothing is saved)
            pick();
            open_by_command("tools.setup", D::Setup, [this, done] {
                click(D::Setup, sw::kLocations);
                wait_until([] { return cm::dialog_open(D::Locations); }, [this, done] {
                    wait_ms(300, [this, done] {
                        dump(D::Locations, "locations");
                        shot(dlg().window(D::Setup), "unity-01-locations.png", [this, done] {
                            click(D::Locations, cm::locations_ctl::kCancel);
                            wait_until([] { return !cm::dialog_open(D::Locations); }, [this, done] {
                                close_dialog(D::Setup, sw::kClose, done);
                            }, 4000, "the editor closing");
                        });
                    });
                }, 4000, "the Locations editor");
            });
        });
        steps.push_back([this](auto done) {  // a model: its header's Export... menu offers Export to Unity
            open(model_base, 2500, [this, done] {
                log << "model header:";
                for (size_t i = 0; i < app.actions->row_count(); ++i)
                    if (const auto a = app.actions->row_data(i)) log << " [" << std::string(a->label) << "]";
                // The Export... menu is a native menu (its own loop): its items, as show_export_menu lists them.
                log << "\n  Export... menu:";
                bool unity = false;
                for (const std::string& id : cm::pick_viewer(cm::current_facts()).actions) {
                    const cm::Command* c = cm::find_command(id);
                    if (!c || !c->legacy_id || id.rfind("export.", 0) != 0) continue;
                    log << " [" << c->title << "]";
                    unity = unity || id == "export.unity";
                }
                log << "\n  Export to Unity offered: " << (unity ? "yes" : "NO") << "\n";
                shot(app.top, "unity-02-model-actions.png", done);
            });
        });
        steps.push_back([this](auto done) {  // the replace question, answered Cancel
            const eg::UnityTarget t = unity_plan();
            log << "earlier export: " << (t.ok ? t.assetsPath : "none (" + t.why + ")") << ", Castlemist's own: "
                << (t.exists ? "yes" : "no") << "\n";
            if (!t.ok || !t.exists) return done();
            castlemist::ui::ask_unity_replace(app.top, t, [this](bool yes) { log << "  answered " << (yes ? "REPLACE (wrong)" : "Cancel") << "\n"; });
            notice_shot("unity-03-replace.png", [this, done] {
                app.popups->answer_notice(false);
                wait_ms(300, done);
            });
        });
        steps.push_back([this](auto done) {  // the message after it, for that folder as it is
            const eg::UnityTarget t = unity_plan();
            if (!t.ok || !t.exists) return done();
            eg::UnityExportSummary s;
            s.kind = t.kind;
            s.ok = true;
            s.assetsPath = t.assetsPath;
            s.folder = t.folder;
            s.replaced = true;
            // "Wrote:" names that export's files, as its marker lists them.
            s.written = eg::unity_marker_files(t.folder);
            const std::string fbx = eg::unity_find_fbx(t.folder);
            s.fbx = !fbx.empty();
            if (!s.fbx) s.fbxWhy = "Blender wasn't found";
            if (t.kind == eg::UnityKind::Avatar) {
                const std::filesystem::path an =
                    t.folder / std::filesystem::u8path(fbx.substr(0, fbx.size() >= 4 ? fbx.size() - 4 : 0) + ".animator.json");
                s.animator = !fbx.empty() && std::filesystem::exists(an);
                if (!s.animator) s.animatorWhy = "this race's moves weren't found";
            }
            castlemist::ui::show_unity_export_message(app.top, s);
            notice_shot("unity-04-done.png", [this, done] {
                app.popups->dismiss_notice();
                wait_ms(300, done);
            });
        });
    }

    void build_scroll() {
        steps.push_back([this](auto done) {
            pick();
            log << "classic pane " << (cm::bare() ? "bare" : "NOT bare") << "\n";
            done();
        });
        steps.push_back([this](auto done) { open(text_base, 1200, [this, done] { surface("text preview", "scroll-01-text.png", done); }); });
        steps.push_back([this](auto done) {
            app.run_command("view.tab-structure");
            surface("structure tab (text entry)", "scroll-02-structure-text.png", done);
        });
        steps.push_back([this](auto done) {
            app.run_command("view.tab-preview");
            open(model_base, 2500, [this, done] {
                app.run_command("view.tab-structure");
                surface("structure tab (model)", "scroll-03-structure.png", done);
            });
        });
        steps.push_back([this](auto done) {
            app.run_command("view.tab-hex");
            surface("hex tab", "scroll-04-hex.png", done);
        });
        steps.push_back([this](auto done) {
            app.run_command("view.tab-raw");
            surface("raw tab", "scroll-05-raw.png", done);
        });
        steps.push_back([this](auto done) {  // the model's texture list, a strip under the 3D view
            app.run_command("view.tab-preview");
            wait_ms(600, [this, done] {
                const cm::ControlState s = cm::control_state(cm::Control::TexturesPanel);
                log << "Textures toggle: " << (s.applies ? "applies" : "does not apply") << (s.checked ? ", on" : ", off") << "\n";
                if (s.applies && !s.checked) cm::control_click(cm::Control::TexturesPanel);
                wait_ms(900, [this, done] {
                    app.ui->set_inspector_open(true);
                    surface("model, texture list and inspector", "scroll-06-model-textures.png", [this, done] {
                        slint_report("model");
                        done();
                    });
                });
            });
        });
        steps.push_back([this](auto done) {
            const cm::ControlState s = cm::control_state(cm::Control::TexturesPanel);
            if (s.applies && s.checked) cm::control_click(cm::Control::TexturesPanel);
            open(strs_base, 1500, [this, done] { surface("string table", "scroll-07-strings.png", done); });
        });
        steps.push_back([this](auto done) { open(cntc_base, 4000, [this, done] { surface("content browser", "scroll-08-content.png", done); }); });
        steps.push_back([this](auto done) {
            open(map_base, 5000, [this, done] {
                surface("map", "scroll-09-map.png", [this, done] {
                    slint_report("map");
                    done();
                });
            });
        });
        steps.push_back([this](auto done) {
            open(texture_base, 1500, [this, done] {
                surface("image", "scroll-10-image.png", [this, done] {
                    // PrintWindow does not hold a D3D child's surface, and only the model
                    // view is pasted from its renderer (shot): what the capture shows where
                    // the image is drawn is whatever the window held there before.
                    log << "  (the image's own surface is not in the capture: it has no scroll bar, it zooms and pans)\n";
                    slint_report("image");
                    done();
                });
            });
        });
    }
    /// The Slint side: how far its panels can scroll (their bars are Slint's own).
    void slint_report(const char* what) {
        log << "  " << what << " (Slint): inspector " << (app.ui->get_inspector_open() ? "open" : "closed") << ", sections "
            << app.info_sections->row_count() << "\n";
        log.flush();
    }
};

} // namespace

std::shared_ptr<void> make_dialog_tour(App& app, const std::string& dir) {
    const char* set = std::getenv("CASTLEMIST_SHELL_TOUR_SET");
    if (!set || !app.dialogs) return nullptr;
    const std::string s = set;
    if (s != "dialogs" && s != "dialogs-first-run" && s != "scroll" && s != "unity-export") return nullptr;
    return std::make_shared<DialogTour>(app, dir, s);
}

} // namespace castlemist::shell
