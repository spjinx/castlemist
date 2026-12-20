/// @file
/// @brief The screenshot tour of the shell's popups (shell_popups.h, make_popup_tour).
///
/// CASTLEMIST_SHELL_TOUR=<dir> with CASTLEMIST_SHELL_TOUR_SET=popups, and a Gw2.dat,
/// its index and the struct template open: opens each popup the way a user does (its
/// command, or its button of the viewer), works its controls, and writes a PNG of each
/// state into <dir> with a tour.txt that says, per popup, where its classic window is
/// (it must exist and must not be on show), what each of its controls holds, and that
/// the shell's window has no native child of its own. Then it closes the application.
/// Driven step by step from timers, never by blocking the event loop.
///
/// The entries come from CASTLEMIST_SHELL_TOUR_MODEL, _ARMOR and _MAP (base ids), or
/// from the catalogue when they are not set.
///
/// The tour exports nothing and leaves the clipboard alone: it never clicks Export
/// selected or Copy IDs, cancels the atlas bake at its material selection and the
/// skybox export at its preview (the folder name it types into that export's file
/// dialog is never written to), and saves or loads no material edits.

#include "shell_popups.h"

#include "shell_app.h"
#include "shell_win32.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
using P = cm::Popup;

class PopupTour {
public:
    PopupTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        fit_on_screen();
        g_tour = this;
        box_timer = SetTimer(nullptr, 0, 250, on_dialog_timer);
        build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
                       pick();
                       next();
                   },
                   120000, "the catalogue");
    }

    ~PopupTour() {
        if (box_timer) KillTimer(nullptr, box_timer);
        if (g_tour == this) g_tour = nullptr;
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;
    UINT_PTR box_timer = 0;
    uint32_t model_base = 0, armor_base = 0, map_base = 0, content_base = 0;
    std::vector<uint32_t> armor_tries;
    int sky_dialog_tries = 0;
    static inline PopupTour* g_tour = nullptr;

    Popups& pop() { return *app.popups; }

    // A message box or a file dialog of the classic code runs its own message loop, in
    // which Slint's timers, and so this tour, stand still. A Win32 timer still fires
    // there. It names the skybox export's folder (the export is cancelled at its preview,
    // so nothing is written there) and dismisses anything else, saying so in the log.
    static void CALLBACK on_dialog_timer(HWND, UINT, UINT_PTR, DWORD) {
        if (!g_tour) return;
        EnumThreadWindows(GetCurrentThreadId(), [](HWND h, LPARAM) -> BOOL {
            wchar_t cls[32] = L"";
            GetClassNameW(h, cls, 32);
            if (wcscmp(cls, L"#32770") != 0 || !IsWindowVisible(h)) return TRUE;
            wchar_t title[200] = L"";
            GetWindowTextW(h, title, 200);
            if (wcsncmp(title, L"Export Skybox", 13) == 0 && g_tour->sky_dialog_tries < 3) {
                // The file name box is the dialog's first edit control.
                HWND edit = nullptr;
                EnumChildWindows(h, [](HWND c, LPARAM out) -> BOOL {
                    wchar_t cc[32] = L"";
                    GetClassNameW(c, cc, 32);
                    if (wcscmp(cc, L"Edit") != 0 || !IsWindowVisible(c)) return TRUE;
                    *reinterpret_cast<HWND*>(out) = c;
                    return FALSE;
                }, reinterpret_cast<LPARAM>(&edit));
                ++g_tour->sky_dialog_tries;
                const std::wstring folder = (g_tour->dir / "skybox-never-written").wstring();
                if (edit) SendMessageW(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(folder.c_str()));
                g_tour->log << "  (the skybox export's file dialog: " << (edit ? "named a folder in the tour's own" : "no name box found")
                            << ", try " << g_tour->sky_dialog_tries << ")\n";
                g_tour->log.flush();
                if (const HWND ok = GetDlgItem(h, IDOK); ok && edit) PostMessageW(ok, BM_CLICK, 0, 0);
                else PostMessageW(h, WM_COMMAND, IDCANCEL, 0);
                return TRUE;
            }
            wchar_t body[600] = L"";
            if (const HWND label = GetDlgItem(h, 0xFFFF)) GetWindowTextW(label, body, 600);
            g_tour->log << "  (a classic dialog \"" << one_line(to_utf8(title)) << "\": \"" << one_line(to_utf8(body)) << "\": dismissed)\n";
            g_tour->log.flush();
            PostMessageW(h, WM_COMMAND, GetDlgItem(h, IDCANCEL) ? IDCANCEL : GetDlgItem(h, IDOK) ? IDOK : IDNO, 0);
            return TRUE;
        }, 0);
    }

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "set popups, window " << w << " x " << h << " in a work area of " << (work.right - work.left) << " x "
            << (work.bottom - work.top) << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }
    void next() {
        if (at >= steps.size()) return finish();
        auto& s = steps[at++];
        s([this] { wait_ms(60, [this] { next(); }); });
    }
    void finish() {
        log << "windows shown: " << pop().presented << "\ndone\n";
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
    void shot(HWND window, const char* name, std::function<void()> then, int settle_ms = 600) {
        if (!window) {
            log << "shot " << name << " FAILED (no window)\n";
            log.flush();
            return then();
        }
        wait_ms(settle_ms, [this, window, name, then] {
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (window == app.top && cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = IsWindow(window) && save_window_png(window, (dir / name).string(), overlays);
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
    static std::string one_line(std::string s) {
        std::replace(s.begin(), s.end(), '\n', ' ');
        s.erase(std::remove(s.begin(), s.end(), '\r'), s.end());
        return s;
    }
    static uint32_t env_base(const char* name) {
        const char* v = std::getenv(name);
        return v && *v ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0;
    }

    void pick() {
        const cm::Catalog& c = *app.cat;
        model_base = env_base("CASTLEMIST_SHELL_TOUR_MODEL");
        armor_base = env_base("CASTLEMIST_SHELL_TOUR_ARMOR");
        map_base = env_base("CASTLEMIST_SHELL_TOUR_MAP");
        const auto mesh_with = [&](const char* word, uint64_t lo, uint64_t hi) -> uint32_t {
            for (uint32_t r = 0; r < c.rows(); ++r) {
                if (!cm::is_mesh_kind(c.kind_of_row(r)) || c.size[r] < lo || c.size[r] > hi) continue;
                auto an = c.asset_names.find(r);
                if (an != c.asset_names.end() && an->second.path.find(word) != std::string::npos) return c.base_id[r];
            }
            return 0;
        };
        if (!model_base) model_base = mesh_with("Creature", 400000, 3000000);
        for (uint32_t r = 0; r < c.rows() && !model_base; ++r)
            if (cm::is_mesh_kind(c.kind_of_row(r)) && c.size[r] > 400000) model_base = c.base_id[r];
        // Armor meshes to try for one with dye channels (open_dyeable).
        if (armor_base) armor_tries.push_back(armor_base);
        // Two coats the Composite file names (tests/test_format_composite.cpp), by file id.
        for (const uint32_t file_id : {40405u, 2693820u})
            if (const uint32_t b = armor_base ? 0 : cm::base_of_file_id(file_id)) armor_tries.push_back(b);
        for (uint32_t r = 0; r < c.rows() && armor_tries.size() < 24 && !armor_base; ++r) {
            if (!cm::is_mesh_kind(c.kind_of_row(r)) || c.size[r] < 100000 || c.size[r] > 3000000) continue;
            auto an = c.asset_names.find(r);
            if (an == c.asset_names.end()) continue;
            const std::string& path = an->second.path;
            if (path.find("Armor") != std::string::npos || path.find("armor") != std::string::npos) armor_tries.push_back(c.base_id[r]);
        }
        if (armor_tries.empty()) armor_tries.push_back(model_base);
        armor_base = armor_tries.front();
        for (uint32_t r = 0; r < c.rows() && !map_base; ++r)
            if (c.kind_of_row(r) == cm::Kind::Map && c.size[r] > 3000000 && c.size[r] < 12000000)
                map_base = c.base_id[r];
        for (uint32_t r = 0; r < c.rows() && !content_base; ++r)
            if (c.kind_of_row(r) == cm::Kind::GameContent) content_base = c.base_id[r];
        log << "model " << model_base << "\narmor " << armor_base << "\nmap " << map_base << "\n";
        log.flush();
    }

    /// Opens @p base in the preview pane and waits for its preview.
    void open(uint32_t base, int settle_ms, std::function<void()> done) {
        if (!base) {
            log << "no entry to open\n";
            return done();
        }
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; },
                   [this, base, settle_ms, done] {
                       log << "opened base " << base << ", viewer " << app.viewer_id << "\n";
                       wait_ms(settle_ms, done);
                   },
                   60000, "the entry's preview");
    }

    /// Opens the armor candidates in turn until the viewer offers Dyes for one (a piece
    /// with dye channels); the last one stays on show when none does.
    void open_dyeable(size_t i, std::function<void()> done) {
        if (i >= armor_tries.size()) {
            log << "dyes: none of " << armor_tries.size() << " armor meshes has dye channels; the popup is shown without\n";
            return done();
        }
        open(armor_tries[i], 1800, [this, i, done] {
            if (cm::control_state(cm::Control::ArmorDyes).applies) {
                log << "dyes: base " << armor_tries[i] << " has dye channels (candidate " << i + 1 << " of " << armor_tries.size() << ")\n";
                return done();
            }
            open_dyeable(i + 1, done);
        });
    }

    /// Where @p p's classic window is, every control of it as the control map names it,
    /// and what the shell's window is made of.
    void report(P p) {
        const HWND model = cm::popup_model(p);
        const HWND window = pop().window(p);
        log << cm::popup_name(p) << ": classic window " << (model ? "exists" : "NONE")
            << (model ? (IsWindowVisible(model) ? ", ON SHOW (wrong)" : ", not on show") : "") << "; the shell's window "
            << (window ? "is on show" : "is NOT on show");
        if (window) {
            int children = 0;
            EnumChildWindows(window, [](HWND, LPARAM n) -> BOOL {
                ++*reinterpret_cast<int*>(n);
                return TRUE;
            }, reinterpret_cast<LPARAM>(&children));
            log << ", " << children << " native child windows, owner "
                << (GetWindow(window, GW_OWNER) == app.top ? "the shell" : "NOT the shell");
        }
        log << "\n";
        if (model) {
            // Both ways: the classic window has as many controls as the map names.
            size_t classic = 0;
            for (HWND c = GetWindow(model, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT)) ++classic;
            log << "  " << classic << " classic controls, " << cm::popup_controls(p).size() << " in the control map"
                << (classic == cm::popup_controls(p).size() ? "" : " (MISMATCH)") << "\n";
        }
        for (const cm::PopupControl& c : cm::popup_controls(p)) {
            const cm::PopupControlState s = cm::popup_control(p, c.key);
            log << "  " << c.key << " " << (c.element ? c.element : "-") << (s.exists ? "" : " MISSING") << (s.enabled ? "" : " disabled")
                << (s.checked ? " checked" : "");
            if (s.max > 0) log << " " << s.value << "/" << s.max;
            if (!s.text.empty()) log << " \"" << one_line(to_utf8(s.text)).substr(0, 140) << "\"";
            log << "\n";
        }
        log.flush();
    }
    /// Waits for @p p's window, then runs @p then; says so when it never came.
    void when_open(P p, std::function<void()> then, std::function<void()> done) {
        wait_until([this, p] { return pop().window(p) != nullptr; },
                   [this, p, then, done] {
                       if (!pop().window(p)) {
                           log << cm::popup_name(p) << ": its window did NOT open\n";
                           log.flush();
                           return done();
                       }
                       then();
                   },
                   15000, "the popup's window");
    }
    /// Closes @p p as its title bar does and waits for the window to go.
    void close(P p, std::function<void()> done) {
        cm::popup_close(p);
        wait_until([this, p] { return pop().window(p) == nullptr; },
                   [this, p, done] {
                       log << cm::popup_name(p) << ": closed, classic window " << (cm::popup_model(p) ? "STILL THERE" : "gone")
                           << ", the shell's window " << (pop().window(p) ? "STILL ON SHOW" : "hidden") << "\n";
                       log.flush();
                       done();
                   },
                   8000, "the popup closing");
    }

    // -------------------------------------------------------------- steps --

    void token(std::function<void()> done) {
        app.run_command("tools.token-decoder");
        when_open(P::TokenDecoder, [this, done] {
            pop().type(P::TokenDecoder, cm::td_ctl::kShaderIn, "BEF8FD7F");
            pop().click(P::TokenDecoder, cm::td_ctl::kShaderDecode);
            wait_ms(200, [this, done] {
                pop().type(P::TokenDecoder, cm::td_ctl::kShaderIn, "gloover");
                pop().click(P::TokenDecoder, cm::td_ctl::kShaderEncode);
                pop().type(P::TokenDecoder, cm::td_ctl::kBoneIn, "Rig1:bone:BSpine01");
                pop().click(P::TokenDecoder, cm::td_ctl::kBoneEncode);
                pop().type(P::TokenDecoder, cm::td_ctl::kFidIn, "8F 03 01 01 00 00 00 00");
                pop().click(P::TokenDecoder, cm::td_ctl::kFidDecode);
                wait_ms(300, [this, done] {
                    report(P::TokenDecoder);
                    shot(pop().window(P::TokenDecoder), "01-token-decoder.png", [this, done] {
                        pop().click(P::TokenDecoder, cm::td_ctl::kClose);  // its own Close button
                        wait_until([this] { return pop().window(P::TokenDecoder) == nullptr; },
                                   [this, done] {
                                       log << "token-decoder: Close " << (pop().window(P::TokenDecoder) ? "did NOT close it" : "closed it") << "\n";
                                       done();
                                   },
                                   8000, "the decoder closing");
                    });
                });
            });
        }, done);
    }

    void gallery(std::function<void()> done) {
        app.run_command("view.texture-gallery");
        when_open(P::Gallery, [this, done] {
            // Thumbnails decode on the gallery's workers: most of the first screen, or 20 s.
            wait_until([this] { return pop().gallery_shown() > 0 && pop().gallery_ready() * 10 >= pop().gallery_shown() * 9; },
                       [this, done] {
                           log << "gallery: " << cm::gallery_count() << " entries, " << pop().gallery_shown() << " cells on show, "
                               << pop().gallery_ready() << " thumbnails drawn\n";
                           report(P::Gallery);
                           shot(pop().window(P::Gallery), "02-texture-gallery.png", [this, done] { gallery_select(done); });
                       },
                       20000, "the first screen of thumbnails");
        }, done);
    }
    void gallery_select(std::function<void()> done) {
        // A click, Ctrl+click and Shift+click, as the classic grid takes them.
        const int first = pop().gallery_first();
        pop().gallery_click(first + 1, false, false);
        pop().gallery_click(first + 4, true, false);
        pop().gallery_click(first + 9, false, true);
        log << "gallery: after click, Ctrl+click, Shift+click: \"" << to_utf8(cm::popup_control(P::Gallery, cm::tg_ctl::kStatus).text)
            << "\"\n";
        shot(pop().window(P::Gallery), "03-texture-gallery-selection.png", [this, done] {
            log << "gallery: the preview pane shows base " << app.selected_base << " (the last cell clicked is "
                << cm::gallery_cell(static_cast<size_t>(pop().gallery_first()) + 9).base_id << ")\n";
            // The filter: world textures only, 256 px and up, small cells.
            pop().click(P::Gallery, cm::tg_ctl::kKind0 + 0);
            pop().click(P::Gallery, cm::tg_ctl::kKind0 + 2);
            pop().click(P::Gallery, cm::tg_ctl::kKind0 + 3);
            pop().type(P::Gallery, cm::tg_ctl::kMin, "256");
            pop().choose(P::Gallery, cm::tg_ctl::kSize, 0);
            wait_ms(1500, [this, done] {
                wait_until([this] { return pop().gallery_shown() > 0 && pop().gallery_ready() * 10 >= pop().gallery_shown() * 8; },
                           [this, done] {
                               log << "gallery: filtered to " << cm::gallery_count() << " entries, " << pop().gallery_shown()
                                   << " cells on show, " << pop().gallery_ready() << " drawn: \""
                                   << to_utf8(cm::popup_control(P::Gallery, cm::tg_ctl::kStatus).text) << "\"\n";
                               shot(pop().window(P::Gallery), "04-texture-gallery-filtered.png", [this, done] {
                                   // An id range in the box, back at the largest cells.
                                   pop().choose(P::Gallery, cm::tg_ctl::kSize, 2);
                                   const uint32_t id = cm::gallery_cell(0).base_id;
                                   pop().type(P::Gallery, cm::tg_ctl::kSearch, std::to_string(id) + "-" + std::to_string(id + 4000));
                                   wait_ms(1500, [this, done] {
                                       wait_until([this] { return pop().gallery_ready() * 10 >= pop().gallery_shown() * 8; },
                                                  [this, done] {
                                                      log << "gallery: id range: " << cm::gallery_count() << " entries: \""
                                                          << to_utf8(cm::popup_control(P::Gallery, cm::tg_ctl::kStatus).text) << "\"\n";
                                                      shot(pop().window(P::Gallery), "05-texture-gallery-ids.png",
                                                           [this, done] { close(P::Gallery, done); });
                                                  },
                                                  15000, "the range's thumbnails");
                                   });
                               });
                           },
                           20000, "the filtered thumbnails");
            });
        });
    }

    void uv(std::function<void()> done) {
        cm::control_click(cm::Control::UvMap);
        when_open(P::UvMap, [this, done] {
            report(P::UvMap);
            shot(pop().window(P::UvMap), "06-uv-map.png", [this, done] {
                // The plot follows the main window's Submesh choice.
                const cm::ControlState sub = cm::control_state(cm::Control::Submesh, true);
                if (sub.items.size() > 2) {
                    cm::control_set(cm::Control::Submesh, 2, true);
                    wait_ms(400, [this, done] {
                        log << "uv-map: after picking a submesh: \"" << to_utf8(cm::popup_control(P::UvMap, cm::uv_ctl::kTitle).text) << "\"\n";
                        shot(pop().window(P::UvMap), "07-uv-map-submesh.png", [this, done] {
                            cm::control_set(cm::Control::Submesh, 0, true);
                            close(P::UvMap, done);
                        });
                    });
                } else {
                    log << "uv-map: the model has one submesh; no second shot\n";
                    close(P::UvMap, done);
                }
            });
        }, done);
    }

    void materials(std::function<void()> done) {
        cm::control_click(cm::Control::Materials);
        when_open(P::Materials, [this, done] {
            wait_until([this] { return pop().materials_thumbs_wanted() > 0 && pop().materials_thumbs_ready() >= pop().materials_thumbs_wanted(); },
                       [this, done] {
                           const cm::MaterialsView v = cm::materials_view();
                           log << "materials: " << to_utf8(v.model) << ", " << v.slots.size() << " slots, inspector "
                               << (v.inspector ? to_utf8(v.title) : std::string("none")) << ", shader \"" << to_utf8(v.shader) << "\", "
                               << v.textures.size() << " texture slots, " << v.properties.size() << " constants, " << v.engine_inputs.size()
                               << " engine inputs, " << v.cells.size() << " browser cells; thumbnails " << pop().materials_thumbs_ready()
                               << " of " << pop().materials_thumbs_wanted() << "\n";
                           report(P::Materials);
                           shot(pop().window(P::Materials), "08-materials.png", [this, done] { materials_pick(done); });
                       },
                       25000, "the material previews");
        }, done);
    }
    void materials_pick(std::function<void()> done) {
        const cm::MaterialsView v = cm::materials_view();
        if (v.slots.empty()) {
            log << "materials: no slots: " << to_utf8(v.slots_note) << "\n";
            return close(P::Materials, done);
        }
        // A slot's target button: the banner, and the browser assigns to it.
        cm::materials_pick_slot(v.slots.back().index);
        pop().refresh();
        wait_ms(500, [this, done] {
            log << "materials: banner \"" << to_utf8(cm::materials_view().banner) << "\"\n";
            shot(pop().window(P::Materials), "09-materials-pick-slot.png", [this, done] {
                cm::materials_cancel_pick();
                // A constant scrubbed (live), then committed: the accent bar and the buttons that undo it.
                const cm::MaterialsView v = cm::materials_view();
                if (!v.properties.empty()) {
                    const cm::MatProperty& p = v.properties.front();
                    std::array<float, 4> value = p.value;
                    value[0] += 0.25f;
                    cm::materials_set_uniform(p.key, value, true);
                    log << "materials: constant " << p.key << " x " << p.value[0] << " -> " << value[0] << "\n";
                }
                // A texture slot picked: the browser turns to its Textures tab.
                if (!v.textures.empty()) cm::materials_pick_texture(v.textures.front().slot);
                pop().refresh();
                wait_until([this] { return pop().materials_thumbs_ready() >= pop().materials_thumbs_wanted(); },
                           [this, done] {
                               const cm::MaterialsView v = cm::materials_view();
                               log << "materials: after the edit: can reset " << (v.can_reset ? "yes" : "no") << ", tab " << v.tab << ", "
                                   << v.cells.size() << " cells, banner \"" << to_utf8(v.banner) << "\", status \"" << to_utf8(v.status) << "\"\n";
                               shot(pop().window(P::Materials), "10-materials-edited-textures.png", [this, done] {
                                   cm::materials_cancel_pick();
                                   cm::materials_reset_all();
                                   cm::materials_set_tab(0);
                                   pop().refresh();
                                   log << "materials: Reset all: can reset " << (cm::materials_view().can_reset ? "STILL yes" : "no") << "\n";
                                   close(P::Materials, done);
                               });
                           },
                           15000, "the previews after the edit");
            });
        });
    }

    void bake(std::function<void()> done) {
        app.run_command("export.gltf-atlas");
        when_open(P::BakeSelect, [this, done] {
            report(P::BakeSelect);
            log << "bake-select: " << cm::bake_rows().size() << " materials; the shell's main window is "
                << (IsWindowEnabled(app.top) ? "ENABLED (wrong: the question is modal)" : "disabled while it is asked") << "\n";
            shot(pop().window(P::BakeSelect), "11-bake-select.png", [this, done] {
                pop().click(P::BakeSelect, cm::bs_ctl::kNone);
                wait_ms(200, [this, done] {
                    if (!cm::bake_rows().empty()) cm::bake_set_checked(0, true);
                    pop().refresh();
                    size_t checked = 0;
                    for (const cm::BakeRow& r : cm::bake_rows()) checked += r.checked ? 1 : 0;
                    log << "bake-select: after Select None and one check: " << checked << " checked\n";
                    shot(pop().window(P::BakeSelect), "12-bake-select-one.png", [this, done] {
                        pop().click(P::BakeSelect, cm::bs_ctl::kCancel);  // nothing is exported
                        wait_until([this] { return pop().window(P::BakeSelect) == nullptr; },
                                   [this, done] {
                                       log << "bake-select: Cancel " << (pop().window(P::BakeSelect) ? "did NOT close it" : "closed it")
                                           << "; the shell's main window is " << (IsWindowEnabled(app.top) ? "enabled again" : "STILL DISABLED")
                                           << "\n";
                                       done();
                                   },
                                   8000, "the selection closing");
                    });
                });
            });
        }, done);
    }

    void dyes(std::function<void()> done) {
        const cm::ControlState button = cm::control_state(cm::Control::ArmorDyes);
        log << "dyes: the viewer's Dyes button is " << (button.applies ? "shown" : "hidden") << (button.enabled ? "" : ", disabled") << "\n";
        cm::control_click(cm::Control::ArmorDyes);
        when_open(P::Dyes, [this, done] {
            // The dye list comes from the content map (built once per index).
            wait_until([] { return !cm::dye_state().cells.empty(); },
                       [this, done] {
                           const cm::DyeState s = cm::dye_state();
                           log << "dyes: " << s.cells.size() << " dyes, channels";
                           for (const cm::DyeChannel& c : s.channels) log << (c.has ? " yes" : " no");
                           log << "\n";
                           report(P::Dyes);
                           shot(pop().window(P::Dyes), "13-dyes.png", [this, done] { dyes_pick(done); });
                       },
                       60000, "the dye list");
        }, done);
    }
    void dyes_pick(std::function<void()> done) {
        const cm::DyeState s = cm::dye_state();
        if (s.cells.empty()) return close(P::Dyes, done);
        // The second channel, a dye two thirds down the grid, and its material.
        pop().click(P::Dyes, cm::dy_ctl::kSwatch0 + 1);
        wait_ms(200, [this, done] {
            const int cell = static_cast<int>(cm::dye_state().cells.size() * 2 / 3);
            cm::dye_cell_hover(cell);
            cm::dye_cell_click(cell);
            pop().choose(P::Dyes, cm::dy_ctl::kMat0 + 1, 2);
            pop().refresh();
            wait_ms(1200, [this, done] {
                log << "dyes: channel 2 dyed: \"" << to_utf8(cm::popup_control(P::Dyes, -4).text) << "\", status \""
                    << to_utf8(cm::popup_control(P::Dyes, cm::dy_ctl::kStatus).text) << "\"\n";
                shot(app.top, "14-dyes-model-dyed.png", [this, done] {
                    shot(pop().window(P::Dyes), "15-dyes-dyed.png", [this, done] {
                        pop().type(P::Dyes, cm::dy_ctl::kSearch, "blue");
                        wait_ms(300, [this, done] {
                            log << "dyes: \"blue\": " << cm::dye_state().cells.size() << " dyes\n";
                            shot(pop().window(P::Dyes), "16-dyes-search.png", [this, done] {
                                pop().type(P::Dyes, cm::dy_ctl::kSearch, "");
                                pop().click(P::Dyes, cm::dy_ctl::kReset);
                                wait_ms(800, [this, done] { close(P::Dyes, done); });
                            });
                        });
                    });
                });
            });
        });
    }

    void sky(std::function<void()> done) {
        // The export asks for its folder first, in a file dialog (on_dialog_timer names
        // one), then reads the map's sky and previews it.
        sky_dialog_tries = 0;
        app.run_command("export.skybox");
        when_open(P::SkyPreview, [this, done] {
            report(P::SkyPreview);
            log << "sky-preview: \"" << to_utf8(cm::popup_caption(P::SkyPreview)) << "\"; the shell's main window is "
                << (IsWindowEnabled(app.top) ? "ENABLED (wrong: the preview is modal)" : "disabled while it is asked") << "\n";
            shot(pop().window(P::SkyPreview), "17-sky-preview.png", [this, done] {
                pop().click(P::SkyPreview, cm::sp_ctl::kWhite);
                wait_ms(300, [this, done] {
                    cm::popup_set_slider(P::SkyPreview, cm::sp_ctl::kFade, 40);
                    pop().refresh();
                    wait_ms(600, [this, done] {
                        log << "sky-preview: Fade to white, band 40: \"" << to_utf8(cm::popup_control(P::SkyPreview, cm::sp_ctl::kFadeLabel).text)
                            << "\"\n";
                        shot(pop().window(P::SkyPreview), "18-sky-preview-white.png", [this, done] {
                            pop().click(P::SkyPreview, cm::sp_ctl::kSkirt);
                            wait_ms(600, [this, done] {
                                log << "sky-preview: Stretched horizon: the fade slider is "
                                    << (cm::popup_control(P::SkyPreview, cm::sp_ctl::kFade).enabled ? "enabled" : "disabled") << "\n";
                                shot(pop().window(P::SkyPreview), "19-sky-preview-stretched.png", [this, done] {
                                    pop().click(P::SkyPreview, cm::sp_ctl::kCancel);  // nothing is baked
                                    wait_until([this] { return pop().window(P::SkyPreview) == nullptr; },
                                               [this, done] {
                                                   log << "sky-preview: Cancel " << (pop().window(P::SkyPreview) ? "did NOT close it" : "closed it")
                                                       << "; the shell's main window is "
                                                       << (IsWindowEnabled(app.top) ? "enabled again" : "STILL DISABLED") << "; status \""
                                                       << to_utf8(cm::status_text()) << "\"\n";
                                                   done();
                                               },
                                               8000, "the preview closing");
                                });
                            });
                        });
                    });
                });
            });
        }, done);
    }

    /// A message of the main window that asks nothing: the shell's own notice.
    void notice(std::function<void()> done) {
        // With a map on show, the atlas export has nothing to bake and says so.
        app.run_command("export.gltf-atlas");
        wait_until([this] { return pop().notice_window() != nullptr; },
                   [this, done] {
                       log << "notice: " << (pop().notice_window() ? "\"" + to_utf8(pop().notice_text()) + "\"" : std::string("did NOT open")) << "\n";
                       shot(pop().notice_window(), "20-notice.png", [this, done] {
                           pop().dismiss_notice();
                           wait_ms(200, [this, done] {
                               log << "notice: OK " << (pop().notice_window() ? "did NOT close it" : "closed it") << "\n";
                               done();
                           });
                       });
                   },
                   6000, "the notice");
    }

    /// The stock pieces of the preview pane the shell themes: the Structure tab with
    /// its Chunk list, the texture list, and the content browser's three lists.
    void pane(std::function<void()> done) {
        open(model_base, 2500, [this, done] {
            cm::set_preview_tab(cm::PreviewTab::Structure);
            shot(app.top, "21-structure-tab.png", [this, done] {
                cm::set_preview_tab(cm::PreviewTab::Preview);
                if (!cm::control_state(cm::Control::TexturesPanel).checked) cm::control_click(cm::Control::TexturesPanel);
                shot(app.top, "22-texture-list.png", [this, done] {
                    cm::control_click(cm::Control::TexturesPanel);
                    if (!content_base) {
                        log << "pane: no game content (cntc) entry to show\n";
                        return done();
                    }
                    open(content_base, 4000, [this, done] { shot(app.top, "23-content-browser.png", done); });
                }, 1200);
            }, 1200);
        });
    }

    void build() {
        const char* only = std::getenv("CASTLEMIST_SHELL_TOUR_ONLY");
        if (only && std::string(only) == "pane") {
            steps.push_back([this](auto done) { pane(done); });
            return;
        }
        steps.push_back([this](auto done) { token(done); });
        steps.push_back([this](auto done) { gallery(done); });
        steps.push_back([this](auto done) { open(model_base, 2500, done); });
        steps.push_back([this](auto done) { uv(done); });
        steps.push_back([this](auto done) { materials(done); });
        steps.push_back([this](auto done) { bake(done); });
        steps.push_back([this](auto done) { open_dyeable(0, done); });
        steps.push_back([this](auto done) { dyes(done); });
        steps.push_back([this](auto done) { open(map_base, 8000, done); });
        steps.push_back([this](auto done) { sky(done); });
        steps.push_back([this](auto done) { notice(done); });
        steps.push_back([this](auto done) { pane(done); });
    }
};

} // namespace

std::shared_ptr<void> make_popup_tour(App& app, const std::string& dir) {
    const char* set = std::getenv("CASTLEMIST_SHELL_TOUR_SET");
    if (!set || std::string(set) != "popups") return nullptr;
    return std::make_shared<PopupTour>(app, dir);
}

} // namespace castlemist::shell
