/// @file
/// @brief The screenshot tour of the shader viewer and the materials (shell_material.h, make_material_tour).
///
/// CASTLEMIST_SHELL_TOUR_AMAT=<dir>: once the archive and its index are open, opens a
/// shader file and photographs its overview, then a vertex and a pixel program with their
/// tables and disassembly, then the card at the preview's narrowest; then the tree's
/// "Materials" and "Shaders" branches, that shader's materials, one material's page and the
/// Materials window of its model, the last ones in the light theme too.
/// Writes a PNG of each into <dir> with tour.txt (what was opened and what the viewer
/// listed), and closes the application. Driven from timers, as the other tours.
///
/// The overview is photographed on each preview shape as well.
///
///   CASTLEMIST_SHELL_TOUR_AMAT_FILE   file id of the shader file (default 3816609)

#include "shell_material.h"

#include "shell_app.h"
#include "shell_material_list.h"
#include "shell_pane_viewers.h"
#include "shell_popups.h"
#include "shell_win32.h"
#include "text_view.h"

#include "castlemist/ui/shell_bridge.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_materials.h"
#include "castlemist/ui/shell_popups.h"
#include "castlemist/ui/shell_tree_nav.h"
#include "castlemist/ui/theme.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;
namespace ex = castlemist::extract;

class MaterialTour {
public:
    MaterialTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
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
    void wait_settled(std::function<void()> then) {
        const auto start = Clock::now();
        wait_until([this] { return app.material->settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!app.material->settled()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count() << " ms\n";
                then();
            });
        });
    }
    // Slint's own picture of a window: everything here is drawn by Slint, and it holds what
    // other windows cover too.
    bool save(const slint::Window& window, const std::string& name) {
        const auto px = window.take_snapshot();
        if (!px) return false;
        const auto* at = reinterpret_cast<const uint8_t*>(px->begin());
        return save_png_rgba((dir / name).string(), static_cast<int>(px->width()), static_cast<int>(px->height()),
                             {at, at + size_t(4) * px->width() * px->height()});
    }
    void shot(std::string name, std::function<void()> then) {
        wait_ms(900, [this, name, then] {
            const bool ok = save(app.ui->window(), name);
            log << "shot " << name << (ok ? " ok" : " FAILED") << "\n";
            log.flush();
            then();
        });
    }
    void wide_shot(const char* name, std::function<void()> then) {
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        shot(name, [this, was, then] {
            app.ui->set_inspector_open(was);
            then();
        });
    }
    void narrow_shot(const char* name, std::function<void()> then) {
        const float width = app.ui->get_preview_width();
        const bool was = app.ui->get_inspector_open();
        app.ui->set_inspector_open(false);
        app.ui->set_preview_width(420.0f);
        log << "  narrow: preview pane 420 px (was " << width << ")\n";
        shot(name, [this, width, was, then] {
            app.ui->set_preview_width(width);
            app.ui->set_inspector_open(was);
            wait_ms(300, then);
        });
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
            wait_ms(100, then);
        });
    }
    const ex::AmatView* doc() const {
        const cm::MaterialState* s = app.material->state();
        return s && s->doc ? s->doc.get() : nullptr;
    }
    void report_shader(int index) {
        const ex::AmatView* d = doc();
        if (!d) return;
        log << "  " << cm::material_shader_title(*d, index) << ": " << cm::material_shader_facts(*d, index) << "\n";
        log << "    used by " << cm::material_shader_users(*d, index) << "\n";
        for (const cm::MaterialInfoRow& r : cm::material_shader_left(*d, index))
            log << "    L " << static_cast<int>(r.kind) << " | " << r.a << " | " << r.b << " | " << r.c << "\n";
        for (const cm::MaterialInfoRow& r : cm::material_shader_right(*d, index))
            log << "    R " << static_cast<int>(r.kind) << " | " << r.a << " | " << r.b << " | " << r.c << "\n";
        const int slot = app.ui->global<AmatView>().get_text_slot();
        if (app.pane_viewers) {
            const auto text = app.pane_viewers->texts().document(slot);
            log << "    disassembly: " << app.pane_viewers->texts().row_count(slot) << " rows, note \""
                << std::string(app.ui->global<AmatView>().get_listing_note().data()) << "\"\n";
            (void)text;
        }
    }

    // ---- the materials ----
    using P = cm::Popup;
    int branch(const char* path) const { return cm::node_by_path(*app.cat, path); }
    void wait_list(std::function<void()> then) {
        const auto asked = Clock::now();
        wait_until([this] { return !app.material_list->list().loading() && !app.material_list->list().pending(); }, [this, asked, then] {
            cm::MaterialList& l = app.material_list->list();
            log << "  list after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count() << " ms: " << l.status()
                << ", filter \"" << l.shader_filter() << "\", notice \"" << l.notice().title << "\"\n";
            for (size_t i = 0; i < std::min<size_t>(l.count(), 12); ++i) {
                const auto row = l.row(i);
                log << "    " << row.name << " " << row.more << " | " << row.shader << " | " << row.textures << " | " << row.settings << "\n";
            }
            then();
        });
    }
    void open_page(int row, std::function<void()> then) {
        app.material_list->open_row(row);
        wait_until([this] { return app.material_list->page_on() && !app.material_list->list().page().loading && app.material_list->settled(); },
                   [this, then] {
                       const auto& p = app.material_list->list().page();
                       log << "  page \"" << p.title << "\", " << p.line << ", shader " << p.shader_file << ", " << p.textures.size() << " textures, "
                           << p.settings.size() << " settings, " << p.models.size() << " models" << (p.error.empty() ? "" : ", ERROR " + p.error) << "\n";
                       for (const auto& s : p.settings) log << "    " << s.name << " = " << s.value << " (start " << s.start << ")" << (s.changed ? " *" : "") << "\n";
                       then();
                   });
    }
    /// Every view of the materials: the branches, the list, a page, and its model's Materials window.
    void materials(std::string tail, std::function<void()> done) {
        const auto name = [tail](const char* n) { return n + tail + ".png"; };
        const int node = branch("Materials"), shaders = branch("Shaders");
        if (node < 0 || shaders < 0) {
            log << "  the tree has no such branches\n";
            return done();
        }
        app.expanded[static_cast<size_t>(shaders)] = true;
        app.material_list->list().only_shader(0);
        app.select_node(node);
        app.refresh_tree_row(0);
        wait_list([=, this] { shot(name("07-materials-list"), [=, this] {
            open_page(0, [=, this] { shot(name("08-material-page"), [=, this] {
                app.material_list->show_shader(shader_);
                wait_list([=, this] { open_page(1, [=, this] { shot(name("09-material-of-shader"), [=, this] {
                    const auto models = app.material_list->list().page().models;
                    open(models.empty() ? 0 : models[0].base_id, [=, this] { wait_ms(4000, [=, this] { materials_window(name("10-materials-window"), [=, this] {
                        app.material_list->list().only_shader(0);
                        app.select_node(shaders);
                        wait_until([this] { return !app.list_busy; }, [=, this] { shot(name("11-shaders-branch"), done); });
                    }); }); });
                }); }); });
            }); });
        }); });
    }
    void materials_window(std::string name, std::function<void()> done) {
        cm::control_click(cm::Control::Materials);
        wait_until([this] { return app.popups && app.popups->window(P::Materials); }, [=, this] {
            if (!app.popups || !app.popups->window(P::Materials)) return done();
            wait_until([this] { return app.popups->materials_thumbs_wanted() > 0 && app.popups->materials_thumbs_ready() >= app.popups->materials_thumbs_wanted(); },
                       [=, this] {
                           wait_ms(900, [=, this] {
                               log << "shot " << name << (save(*app.popups->slint_window(static_cast<int>(P::Materials)), name) ? " ok" : " FAILED") << "\n";
                               cm::popup_close(P::Materials);
                               wait_until([this] { return !app.popups->window(P::Materials); }, done, 5000);
                           });
                       }, 25000);
        }, 15000);
    }
    uint32_t shader_ = 0;

    void build() {
        // ---- 1. the overview ----
        steps.push_back([this](auto done) {
            uint32_t file = env_number("CASTLEMIST_SHELL_TOUR_AMAT_FILE");
            if (!file) file = 3816609;
            const uint32_t base = cm::base_of_file_id(file);
            shader_ = base;
            log << "shader file " << file << ", base " << base << "\n";
            open(base, done);
        });
        steps.push_back([this](auto done) { wait_settled(done); });
        steps.push_back([this](auto done) {
            const cm::MaterialState* s = app.material->state();
            if (!s || !s->doc) {
                log << "  NOT read by the shader viewer" << (s && !s->error.empty() ? ": " + s->error : std::string()) << "\n";
                return done();
            }
            const ex::AmatView& d = *s->doc;
            log << "  " << cm::material_summary(d) << (s->error.empty() ? "" : "  ERROR " + s->error) << "\n";
            for (const cm::MaterialFact& f : cm::material_facts(d)) log << "    " << f.label << ": " << f.value << "\n";
            for (const cm::MaterialSlotChip& c : cm::material_slot_chips(d)) log << "    slot " << c.index << " " << c.name << " (" << c.tip << ")\n";
            const auto tree = cm::material_tree_rows(d);
            log << "  tree: " << tree.size() << " rows\n";
            size_t shown = 0;
            for (const cm::MaterialTreeRow& r : tree) {
                if (shown++ > 40) break;
                log << "    " << static_cast<int>(r.kind) << " " << r.title << " | " << r.sub << " | " << r.state << " | " << r.flags << " | ps "
                    << r.pixel << " | vs";
                for (const cm::MaterialVsChip& c : r.vertex) log << " " << c.variant << "->" << c.shader;
                log << "\n";
            }
            wide_shot("01-shader-overview.png", done);
        });
        // ---- 1b. the preview's other shapes, and the narrowest pane ----
        for (const auto& [shape, name] : {std::pair{cm::MaterialShape::Sphere, "01b-shader-sphere.png"},
                                          std::pair{cm::MaterialShape::Box, "01c-shader-box.png"},
                                          std::pair{cm::MaterialShape::Flat, "01d-shader-flat.png"}})
            steps.push_back([this, shape, name](auto done) {
                app.material->set_shape(shape);
                const cm::MaterialPicture& p = app.material->state()->picture;
                log << "  " << name << ": " << (p.pixels.valid() ? p.label : p.note) << "\n";
                wide_shot(name, done);
            });
        steps.push_back([this](auto done) {
            app.material->set_shape(cm::MaterialShape::Sphere);
            narrow_shot("01e-shader-sphere-narrow.png", [this, done] {
                app.material->set_shape(cm::MaterialShape::Model);
                done();
            });
        });
        // ---- 2. a vertex shader: the one the first effect draws variant 0 with ----
        steps.push_back([this](auto done) {
            const ex::AmatView* d = doc();
            int vs = -1;
            if (d)
                for (const cm::MaterialTreeRow& r : cm::material_tree_rows(*d))
                    if (r.kind == cm::MaterialTreeKind::Effect && !r.vertex.empty()) { vs = r.vertex[0].shader; break; }
            if (vs < 0) return done();
            app.material->open_shader(vs);
            wait_settled([this, vs, done] {
                report_shader(vs);
                wide_shot("02-shader-vertex-program.png", done);
            });
        });
        // ---- 3. the list on shader #2, as rustbrowser's shot 13 has it ----
        steps.push_back([this](auto done) {
            const ex::AmatView* d = doc();
            if (!d || d->shaders.size() < 3) return done();
            app.material->open_shader(2);   // as a click on its row, scrolled into view
            wait_settled([this, done] {
                report_shader(2);
                wide_shot("03-shader-program-2.png", done);
            });
        });
        // ---- 4. a pixel shader: the first effect's ----
        steps.push_back([this](auto done) {
            const ex::AmatView* d = doc();
            int ps = -1;
            if (d)
                for (const cm::MaterialTreeRow& r : cm::material_tree_rows(*d))
                    if (r.kind == cm::MaterialTreeKind::Effect && r.pixel >= 0) { ps = r.pixel; break; }
            if (ps < 0) return done();
            app.material->open_shader(ps);
            wait_settled([this, ps, done] {
                report_shader(ps);
                wide_shot("04-shader-pixel-program.png", [this, done] { narrow_shot("05-shader-narrow.png", done); });
            });
        });
        // ---- 5. the filter, and back to the overview ----
        steps.push_back([this](auto done) {
            app.material->set_filter("pixel");
            log << "filter \"pixel\": " << app.material->rows().size() << " programs\n";
            app.material->set_filter("");
            app.material->show_overview();
            shot("06-shader-overview-inspector.png", done);
        });
        // ---- 6. the materials, then all of it in the light theme, of this run only ----
        steps.push_back([this](auto done) { materials("", done); });
        steps.push_back([this](auto done) {
            castlemist::ui::apply_theme(castlemist::ui::ThemeMode::Light);
            app.apply_palette();
            open(shader_, [this, done] { wait_settled([this, done] { wide_shot("01-shader-overview-light.png", done); }); });
        });
        steps.push_back([this](auto done) { materials("-light", done); });
    }
};

} // namespace

std::shared_ptr<void> make_material_tour(App& app, const std::string& dir) { return std::make_shared<MaterialTour>(app, dir); }

} // namespace castlemist::shell
