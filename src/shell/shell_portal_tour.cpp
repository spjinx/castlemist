/// @file
/// @brief The Game Content Portal viewer's screenshot tour (shell_portal.h, make_portal_tour).
///
/// CASTLEMIST_SHELL_TOUR_PORTAL=<dir>: once the archive and its index are open, opens a
/// Game Content Portal file, picks a map and a start point (the portal shot); clicks
/// the start point's position, which reads the content database for the map file and
/// opens the Map window there (its own shot); opens a model of the list; then opens a
/// content pack in the content browser, as XML and as the object tree (whole, filtered
/// with an object picked, from a file it uses, and in a narrow window). Writes a PNG of each view into <dir>
/// with tour.txt, and closes the application. Driven from timers, never by blocking the
/// event loop.
///
/// What to open, each optional:
///   CASTLEMIST_SHELL_TOUR_PORTAL_FILE     base id of the prlt entry (default: the largest)
///   CASTLEMIST_SHELL_TOUR_PORTAL_CONTENT  base id of the cntc entry (default: the largest)

#include "shell_portal.h"

#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_pane_viewers.h"
#include "shell_win32.h"
#include "text_view.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_map_names.h"
#include "castlemist/ui/shell_map_window.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
namespace fmt = castlemist::format;

class PortalTour {
public:
    PortalTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        fit_on_screen();
        build();
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
                       next();
                   },
                   120000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<std::function<void(std::function<void()>)>> steps;
    size_t at = 0;
    slint::Timer timer;
    uint32_t map_file = 0;

    static uint32_t env_number(const char* name) {
        const char* v = std::getenv(name);
        return v ? static_cast<uint32_t>(std::strtoul(v, nullptr, 10)) : 0;
    }

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1600, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(940, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "window " << w << " x " << h << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }
    void next() {
        if (at >= steps.size()) {
            log << "done\n";
            log.flush();
            cm::set_content_xml_view(false);
            cm::set_content_tree_view(false);
            cm::request_close();
            return;
        }
        auto& s = steps[at++];
        s([this] { wait_ms(50, [this] { next(); }); });
    }
    void wait_ms(int ms, std::function<void()> then) { timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then)); }
    void wait_until(std::function<bool()> cond, std::function<void()> then, int budget_ms = 60000) {
        const auto start = Clock::now();
        auto poll = std::make_shared<std::function<void()>>();
        *poll = [this, cond, then, start, budget_ms, poll] {
            const bool late = std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() > budget_ms;
            if (late) log << "  (waited " << budget_ms << " ms without the condition)\n";
            if (cond() || late) then();
            else timer.start(slint::TimerMode::SingleShot, milliseconds(40), *poll);
        };
        (*poll)();
    }
    void shot(const char* name, std::function<void()> then, HWND window = nullptr) {
        wait_ms(700, [this, name, then, window] {
            // The D3D views do not print: paste the model view's (or the Map window's
            // world view's) own readback over its place.
            std::vector<Overlay> overlays;
            Overlay o;
            o.bmp_path = (dir / "view.bmp").string();
            if (window ? cm::save_map_view(o.bmp_path, o.screen) : cm::save_model_view(o.bmp_path, o.screen)) overlays.push_back(o);
            const bool ok = save_window_png(window ? window : app.top, (dir / name).string(), overlays);
            std::error_code ec;
            std::filesystem::remove(o.bmp_path, ec);
            log << "shot " << name << (ok ? " ok" : " FAILED") << (overlays.empty() ? "" : ", view pasted") << "\n";
            log.flush();
            then();
        });
    }
    uint32_t largest(cm::Kind kind) {
        if (!app.cat) return 0;
        uint32_t base = 0;
        uint64_t best = 0;
        for (uint32_t r = 0; r < app.cat->rows(); ++r)
            if (app.cat->kind_of_row(r) == kind && app.cat->size[r] > best) {
                best = app.cat->size[r];
                base = app.cat->base_id[r];
            }
        return base;
    }
    void open(uint32_t base, std::function<void()> then) {
        if (!base) {
            log << "  no entry to open\n";
            return then();
        }
        const auto asked = Clock::now();
        app.open_base(base);
        wait_until([this, base] { return app.applied_base == base; }, [this, then, asked] {
            log << "  entry applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
            wait_ms(150, then);
        }, 120000);
    }

    void pick_object() {
        const auto& rows = app.content_tree->rows().rows();
        int first = -1;
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].kind == cm::TreeRow::Folder) continue;
            if (first < 0) first = static_cast<int>(i);
            app.content_tree->pick(static_cast<int>(i));
            for (const cm::TreeFile& f : app.content_tree->detail().files)
                if (cm::base_of_file_id(f.file_id)) return;
            if (i > 3000) break;
        }
        if (first >= 0) app.content_tree->pick(first);
    }
    void log_tree(const char* what) {
        const cm::ContentTreeState* s = app.content_tree->state();
        if (!s || !s->store || !s->view) return;
        log << "  " << what << ": " << cm::content_tree_summary(*s->store, *s->view) << ", " << app.content_tree->rows().rows().size()
            << " rows, " << s->view->ms << " ms; picked " << app.content_tree->detail().type << " " << app.content_tree->detail().name
            << ", " << app.content_tree->detail().files.size() << " files\n";
    }

    void build() {
        // ---- 1. a portal file, a map, a start point ----
        steps.push_back([this](auto done) {
            uint32_t base = env_number("CASTLEMIST_SHELL_TOUR_PORTAL_FILE");
            if (!base) base = largest(cm::Kind::PortalManifest);
            log << "portal file " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) {
            const auto start = Clock::now();
            wait_until([this] { return app.portal->settled(); }, [this, done, start] {
                const cm::PortalState* s = app.portal->state();
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                if (!s || !s->manifest) {
                    log << "  NOTHING read\n";
                    return done();
                }
                const fmt::PortalManifest& m = *s->manifest;
                log << "  ok " << m.ok << (m.error.empty() ? "" : ", error " + m.error) << ", mfst v" << m.version << ", "
                    << cm::portal_summary(m, m.maps.size()) << "\n";
                for (const fmt::PortalMap& map : m.maps) {
                    log << "    " << fmt::portal_map_label(m, map) << ": " << map.starts.size() << " starts, " << map.model_count
                        << " models, " << map.redirectors.size() << " redirectors\n";
                }
                // The map of the reference shot when the file has it, else the one picked.
                const auto& rows = app.portal->map_rows();
                for (size_t i = 0; i < rows.size(); ++i)
                    if (rows[i].label == "{2b89bae0-0472-48e9-a842-1f4096b975ca}") app.portal->click_map(static_cast<int>(i));
                if (app.portal->current_map() >= 0) {
                    const auto& map = m.maps[static_cast<size_t>(app.portal->current_map())];
                    log << "  map on show " << fmt::portal_map_label(m, map) << "\n";
                    if (!map.starts.empty()) app.portal->click_start(0);
                    for (const cm::PortalStartRow& r : cm::portal_start_rows(map, [this](uint32_t id) { return app.portal->kind_of(id); }))
                        log << "    start " << r.token << " at " << r.position << " radius " << r.radius << ": " << r.total << " models ("
                            << r.statics << " / " << r.animated << " / " << r.skeleton << " / " << r.other << ")\n";
                }
                const auto& models = app.portal->model_rows();
                log << "  model rows " << models.size() << ", first:";
                for (size_t i = 0; i < models.size() && i < 8; ++i) log << " " << models[i].id << "(" << models[i].kind << ")";
                log << "\n";
                shot("01-portal.png", done);
            });
        });
        // ---- 2. a start point's position: the content database, then the Map window ----
        steps.push_back([this](auto done) {
            if (app.portal->current_map() < 0) return done();
            const auto start = Clock::now();
            app.portal->click_position(0);
            wait_until([this] {
                const cm::PortalState* s = app.portal->state();
                return s && !s->maps_loading;
            }, [this, done, start] {
                const cm::PortalState* s = app.portal->state();
                log << "  content database after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms: ";
                if (s && s->maps) {
                    size_t with_file = 0;
                    for (const auto& r : s->maps->maps()) with_file += r.map_file_id != 0;
                    log << s->maps->packs_read() << " packs, " << s->maps->maps().size() << " map objects, " << with_file
                        << " with a map file" << (s->maps_error.empty() ? "" : ", error " + s->maps_error) << "\n";
                    const fmt::PortalManifest& m = *s->manifest;
                    size_t resolved = 0;
                    for (const auto& map : m.maps) resolved += app.portal ? s->maps->find(map.guid) != nullptr : 0;
                    log << "  maps of this file with a map object: " << resolved << " of " << m.maps.size() << "\n";
                    const auto& map = m.maps[static_cast<size_t>(app.portal->current_map())];
                    const fmt::ContentMapRef* r = s->maps->find(map.guid);
                    if (r) {
                        map_file = r->map_file_id;
                        log << "  map on show -> file " << r->map_file_id << ", codename \"" << r->codename << "\", map id " << r->data_id << "\n";
                    }
                } else {
                    log << "NOT read" << (s ? ", " + s->maps_error : std::string()) << "\n";
                }
                shot("02-portal-map-file.png", done);
            }, 300000);
        });
        steps.push_back([this](auto done) {
            if (!map_file) return done();
            const auto start = Clock::now();
            wait_until([this] { return cm::map_is_open() && cm::map_file_id() == map_file; }, [this, done, start] {
                log << "  map window open " << (cm::map_is_open() ? "yes" : "NO") << ", map " << cm::map_file_id() << " after "
                    << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                // Its world: give the loaders time, then photograph the Map window.
                wait_ms(25000, [this, done] {
                    const std::wstring caption = L"Map Window - " + to_wide(cm::map_file_title(cm::map_names(), map_file));
                    HWND w = FindWindowW(nullptr, caption.c_str());
                    log << "  map window " << (w ? "found" : "NOT found") << "\n";
                    shot("03-portal-map-window.png", [this, done, w] {
                        if (w) PostMessageW(w, WM_CLOSE, 0, 0);
                        wait_ms(1500, done);
                    }, w);
                });
            }, 60000);
        });
        // ---- 3. a model of the list opens in the model viewer ----
        steps.push_back([this](auto done) {
            const auto& models = app.portal->model_rows();
            size_t pick = models.size();
            for (size_t i = 0; i < models.size(); ++i)
                if (models[i].link && models[i].kind == "animated") {
                    pick = i;
                    break;
                }
            if (pick == models.size())
                for (size_t i = 0; i < models.size(); ++i)
                    if (models[i].link) {
                        pick = i;
                        break;
                    }
            if (pick == models.size()) return done();
            log << "open model row " << pick << " file " << models[pick].id << " (" << models[pick].kind << ")\n";
            const uint32_t before = app.applied_serial;
            app.portal->open_model(static_cast<int>(pick));
            wait_until([this, before] { return app.applied_serial != before; }, [this, done] {
                log << "  viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
                wait_ms(2500, [this, done] { shot("04-portal-model-opened.png", done); });
            }, 60000);
        });
        // ---- 4. a content pack: the content browser, then its XML ----
        steps.push_back([this](auto done) {
            cm::set_content_xml_view(false);
            uint32_t base = env_number("CASTLEMIST_SHELL_TOUR_PORTAL_CONTENT");
            if (!base) base = largest(cm::Kind::GameContent);
            log << "content pack " << base << "\n";
            open(base, [this, done] { wait_ms(1500, [this, done] { shot("05-cntc-browser.png", done); }); });
        });
        steps.push_back([this](auto done) {
            const auto start = Clock::now();
            app.portal->show_content_xml(true);
            log << "  XML view: viewer " << app.viewer_id << ", view kind " << app.view_kind << ", slot " << app.portal->xml_slot() << "\n";
            wait_until([this] { return app.pane_viewers->settled(); }, [this, done, start] {
                const auto doc = app.pane_viewers->texts().document(app.portal->xml_slot());
                const auto t = app.pane_viewers->texts().timing(app.portal->xml_slot());
                log << "  XML built after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms (worker "
                    << t.work_ms << " ms), rows " << app.pane_viewers->texts().row_count(app.portal->xml_slot()) << "\n";
                (void)doc;
                shot("06-cntc-xml.png", done);
            }, 180000);
        });
        // ---- 5. the object tree: whole, filtered, from a file, narrow ----
        steps.push_back([this](auto done) {
            const auto start = Clock::now();
            app.run_command("view.content-tree");
            log << "object tree: viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
            wait_until([this] { return app.content_tree->settled(); }, [this, done, start] {
                const cm::ContentTreeState* s = app.content_tree->state();
                log << "  read after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms (worker "
                    << (s ? s->load_ms : 0.0) << " ms)" << (s && !s->error.empty() ? ", error " + s->error : std::string()) << "\n";
                if (s && s->store && s->view)
                    log << "  " << cm::content_tree_summary(*s->store, *s->view) << ", " << s->store->memory_bytes() / 1000000 << " MB\n";
                // The first folder is open by itself; the first one in it too.
                app.content_tree->toggle(1);
                app.content_tree->pick(0);
                log << "  rows " << app.content_tree->rows().rows().size() << "\n";
                shot("07-object-tree.png", done);
            }, 180000);
        });
        steps.push_back([this](auto done) {
            app.content_tree->set_filter("skill", "a", cm::TreeShow::NamedObjects);
            wait_until([this] { return app.content_tree->settled(); }, [this, done] {
                pick_object();
                log_tree("skill + a, known names");
                if (app.content_tree->rows().rows().empty()) app.content_tree->set_filter("", "a", cm::TreeShow::NamedObjects);
                wait_until([this] { return app.content_tree->settled(); }, [this, done] {
                    pick_object();
                    log_tree("on show");
                    shot("08-object-tree-filter.png", done);
                });
            });
        });
        steps.push_back([this](auto done) {
            // A file one of the objects uses, and back from it to the tree.
            const auto& files = app.content_tree->detail().files;
            uint32_t base = 0;
            for (const cm::TreeFile& f : files)
                if (!base) base = cm::base_of_file_id(f.file_id);
            if (!base) {
                log << "  the object picked uses no file of this archive\n";
                return done();
            }
            open(base, [this, done] {
                shot("09-object-file.png", [this, done] {
                    const uint32_t before = app.applied_serial;
                    app.run_command("go.content-object");
                    wait_until([this, before] { return app.applied_serial != before && app.content_tree->settled(); }, [this, done] {
                        log_tree("objects that use the file");
                        shot("10-object-tree-from-file.png", done);
                    });
                });
            });
        });
        steps.push_back([this](auto done) {
            app.ui->window().set_size(slint::PhysicalSize({900, 800}));
            shot("11-object-tree-narrow.png", done);
        });
    }
};

} // namespace

std::shared_ptr<void> make_portal_tour(App& app, const std::string& dir) { return std::make_shared<PortalTour>(app, dir); }

} // namespace castlemist::shell
