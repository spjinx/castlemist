/// @file
/// @brief The image and text viewers' screenshot tour (shell_pane_viewers.h,
///        make_views_tour).
///
/// CASTLEMIST_SHELL_TOUR_VIEWS=<dir>: once the archive and its index are open, opens
/// a few images and texts and photographs each in the preview pane: an image fitted,
/// its red channel alone, on white; a texture with transparency, its alpha alone; a
/// text as it comes, then with wrapped lines. Writes the PNGs and tour.txt (what was
/// opened and what each viewer said) into <dir> and closes the application. Driven
/// from timers, never by blocking the event loop.
///
/// What to open: CASTLEMIST_SHELL_TOUR_VIEWS_BASES, base ids separated by commas;
/// without it, the first fitting entry of the catalogue's JPEG, PNG, DDS, ATEX, Web pages,
/// Scripts, Other text and Text packs leaves, and its largest text.

#include "shell_pane_viewers.h"

#include "image_view.h"
#include "shell_app.h"
#include "shell_win32.h"
#include "text_view.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <new>
#include <sstream>

#include "castlemist/ui/shell_catalog.h"

namespace castlemist::shell {
namespace {

using Clock = std::chrono::steady_clock;
using std::chrono::milliseconds;

std::string str(const slint::SharedString& s) { return std::string(s.data(), s.size()); }

class ViewsTour {
public:
    ViewsTour(App& a, std::filesystem::path d) : app(a), dir(std::move(d)) {
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        log.open(dir / "tour.txt");
        log << std::unitbuf;
        fit_on_screen();
        // A frame that takes long is worth a line: a viewer must never hold the UI up.
        app.on_paint = [this](double ms) {
            if (ms > 100) log << "  slow frame: " << static_cast<int>(ms) << " ms\n";
        };
        wait_until([this] { return app.cat && app.cat->indexed && !app.list_busy; },
                   [this] {
                       log << "catalogue " << (app.cat ? app.cat->rows() : 0) << " rows, indexed "
                           << (app.cat && app.cat->indexed ? "yes" : "NO") << "\n";
                       pick();
                       next();
                   },
                   120000);
    }

private:
    App& app;
    std::filesystem::path dir;
    std::ofstream log;
    std::vector<uint32_t> bases;
    size_t at = 0;
    bool loose_done = false;
    uint32_t texture_base = 0;   // the last archive image whose inspector gave a mip count
    int shot_no = 0;
    slint::Timer timer;

    void fit_on_screen() {
        RECT work{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
        const int w = std::min(1440, static_cast<int>(work.right - work.left) - 40);
        const int h = std::min(900, static_cast<int>(work.bottom - work.top) - 40);
        app.ui->window().set_maximized(false);
        app.ui->window().set_position(
            slint::PhysicalPosition({static_cast<int32_t>(work.left + 20), static_cast<int32_t>(work.top + 20)}));
        app.ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
        log << "window " << w << " x " << h << ", renderer " << (app.gpu ? "GPU" : "software") << "\n";
    }

    void pick() {
        const char* list = std::getenv("CASTLEMIST_SHELL_TOUR_VIEWS_BASES");
        if (list && *list) {
            std::stringstream ss(list);
            std::string item;
            while (std::getline(ss, item, ','))
                if (uint32_t b = static_cast<uint32_t>(std::strtoul(item.c_str(), nullptr, 10))) bases.push_back(b);
        }
        if (!bases.empty() || !app.cat) return;
        const cm::Catalog& c = *app.cat;
        // The catalogue's kinds (shell_catalog.h Kind) for what the tree once called the
        // JPEG, PNG, DDS, ATEX, Web pages, Scripts, Other text and Text packs leaves.
        using K = cm::Kind;
        const auto is_script = [](K k) { return k == K::TextJavaScript || k == K::TextActionScript; };
        const auto is_other_text = [&](K k) { return cm::is_text(k) && k != K::TextHtml && !is_script(k); };
        const auto is_text_pack = [](K k) {
            return k == K::TextPackManifest || k == K::TextPackPasswords || k == K::TextPackVariants || k == K::TextPackVoices;
        };
        auto first = [&](const std::function<bool(K)>& match, uint32_t lo, uint32_t hi) {
            for (uint32_t r = 0; r < c.rows(); ++r)
                if (c.size[r] >= lo && c.size[r] <= hi && match(c.kind_of_row(r))) {
                    bases.push_back(c.base_id[r]);
                    return;
                }
        };
        first([](K k) { return k == K::TexJpeg; }, 2000, 400000);
        first([](K k) { return k == K::TexPng; }, 2000, 400000);
        first([](K k) { return k == K::TexDds; }, 20000, 2000000);   // block-compressed: decoded by the viewer itself
        first([](K k) { return k == K::TexGeneric; }, 20000, 400000);  // ATEX
        first([](K k) { return k == K::TextHtml; }, 3000, 200000);
        first(is_script, 3000, 200000);
        first(is_other_text, 500, 200000);
        first(is_text_pack, 2000, 2000000);
        // The largest text: the "first N characters" and "too large to highlight" notes.
        uint32_t big = 0, big_size = 0;
        for (uint32_t r = 0; r < c.rows(); ++r) {
            if (cm::is_text(c.kind_of_row(r)) && c.size[r] > big_size) {
                big = c.base_id[r];
                big_size = c.size[r];
            }
        }
        if (big) bases.push_back(big);
    }

    void next() {
        if (at >= bases.size() && !loose_done) {
            loose_done = true;
            return loose([this] { next(); });
        }
        if (at >= bases.size()) {
            log << "done\n";
            log.flush();
            cm::request_close();
            return;
        }
        const uint32_t base = bases[at++];
        open(base, [this] { look([this] { wait_ms(50, [this] { next(); }); }); });
    }
    void wait_ms(int ms, std::function<void()> then) {
        timer.start(slint::TimerMode::SingleShot, milliseconds(ms), std::move(then));
    }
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
    /// Both hubs idle, looked at twice so a result still on its way is not missed.
    void wait_settled(std::function<void()> then) {
        const auto start = Clock::now();
        wait_until([this] { return app.pane_viewers->settled(); }, [this, then, start] {
            wait_ms(150, [this, then, start] {
                if (!app.pane_viewers->settled()) return wait_settled(then);
                log << "  settled after " << std::chrono::duration_cast<milliseconds>(Clock::now() - start).count()
                    << " ms\n";
                then();
            });
        });
    }
    void shot(const std::string& what, std::function<void()> then) {
        wait_ms(500, [this, what, then] {
            char name[96];
            std::snprintf(name, sizeof name, "%02d-%s.png", ++shot_no, what.c_str());
            const bool ok = save_window_png(app.top, (dir / name).string());
            log << "  shot " << name << (ok ? " ok" : " FAILED") << "\n";
            then();
        });
    }
    void open(uint32_t base, std::function<void()> then) {
        log << "base " << base << "\n";
        if (!app.cat) return then();
        auto it = app.cat->row_of_base.find(base);
        if (it != app.cat->row_of_base.end()) {
            log << "  " << app.cat->path_of_row(it->second) << ", " << app.cat->size[it->second] << " bytes\n";
            app.select_node(app.cat->leaf_node[app.cat->leaf[it->second]]);
        }
        wait_until([this] { return !app.list_busy; }, [this, base, then] {
            int pos = -1;
            auto it = app.cat->row_of_base.find(base);
            if (it != app.cat->row_of_base.end()) {
                const auto& v = *app.rows->view;
                auto f = std::find(v.begin(), v.end(), it->second);
                if (f != v.end()) pos = static_cast<int>(f - v.begin());
            }
            const auto asked = Clock::now();
            if (pos >= 0) {
                app.ui->set_current_row(pos);
                app.ui->invoke_ensure_row_visible(pos);
                app.activate(pos, true);
            } else {
                app.open_base(base);
            }
            wait_until([this, base] { return app.applied_base == base; }, [this, base, then, asked] {
                if (app.view_kind == 20 && !app.ui->get_image_mips().empty()) texture_base = base;
                log << "  applied after " << std::chrono::duration_cast<milliseconds>(Clock::now() - asked).count()
                    << " ms, viewer " << app.viewer_id << ", view kind " << app.view_kind << "\n";
                wait_settled(then);
            });
        });
    }

    // Loose files (File > Open File and a path a command printed take this way): two
    // of each kind in a row, so a viewer that kept the first would show.
    void loose(std::function<void()> done) {
        const std::filesystem::path in = dir / "loose";
        std::error_code ec;
        std::filesystem::create_directories(in, ec);
        auto write_text = [&](const char* name, const std::string& body) {
            std::ofstream(in / name, std::ios::binary) << body;
            return in / name;
        };
        auto write_png = [&](const char* name, int w, int h, uint8_t r, uint8_t g, uint8_t b) {
            std::vector<uint8_t> px(static_cast<size_t>(w) * h * 4);
            for (size_t i = 0; i < px.size(); i += 4) {
                px[i] = r;
                px[i + 1] = g;
                px[i + 2] = b;
                px[i + 3] = 255;
            }
            save_png_rgba((in / name).string(), w, h, px);
            return in / name;
        };
        struct Step {
            std::filesystem::path path;
            std::string expect;   // text the document holds, or "W x H" of the image
            bool after_texture = false;   // an archive texture with mips is shown first
        };
        auto steps = std::make_shared<std::vector<Step>>(std::vector<Step>{
            {write_text("loose-a.js", "// loose file A\nfunction a() { return /a+/.test('aaa'); }\n"), "loose file A"},
            {write_text("loose-b.js", "// loose file B\nfunction b() { return 2; }\n"), "loose file B"},
            {write_png("loose-a.png", 48, 32, 200, 40, 40), "48 x 32", true},
            {write_png("loose-b.png", 20, 60, 40, 40, 200), "20 x 60"},
        });
        auto run = std::make_shared<std::function<void(size_t)>>();
        *run = [this, steps, run, done](size_t k) {
            if (k >= steps->size()) return leave_loose([this, done] { throwing(done); });
            const Step& s = (*steps)[k];
            if (s.after_texture && texture_base && app.applied_base != texture_base)
                return open(texture_base, [run, k] { (*run)(k); });
            if (s.after_texture && !texture_base) log << "  (no archive texture with a mip count was shown)\n";
            const uint32_t before = app.applied_serial;
            log << "loose " << s.path.filename().string() << " (before it: title \"" << str(app.ui->get_preview_title())
                << "\", mips \"" << str(app.ui->get_image_mips()) << "\")\n";
            const bool opened = cm::open_loose_file(s.path.wstring());
            wait_until([this, before] { return app.applied_serial != before; }, [this, opened, steps, run, k] {
                wait_settled([this, opened, steps, run, k] {
                    const Step& s = (*steps)[k];
                    std::string seen;
                    if (app.view_kind == 21) {
                        auto doc = app.pane_viewers->texts().document(0);
                        seen = doc && doc->text().find(s.expect) != std::string::npos ? s.expect : "(other text)";
                    } else if (app.view_kind == 20) {
                        const cm::ImagePixels px = app.pane_viewers->images().pixels(0);
                        seen = std::to_string(px.width) + " x " + std::to_string(px.height);
                    } else {
                        seen = "view kind " + std::to_string(app.view_kind);
                    }
                    log << "  opened " << (opened ? "yes" : "NO") << ", applied (base " << app.applied_base
                        << "), view kind " << app.view_kind << ", shows " << seen << ": "
                        << (seen == s.expect ? "ok" : "WRONG") << "\n";
                    // The header and inspector name the file; nothing of the archive
                    // entry before it (its MFT fields, texture metadata, mip count) stays.
                    const std::string title = str(app.ui->get_preview_title());
                    const std::string mips = str(app.ui->get_image_mips());
                    bool loose_section = false, archive_left = false;
                    for (const cm::InfoSection& sec : app.info_parsed) {
                        loose_section |= sec.title == L"Loose file";
                        // Only the one section: no archive fields, no "Image" of its own.
                        archive_left |= sec.title != L"Loose file";
                    }
                    const bool meta_ok = title == s.path.filename().string() && mips.empty() && loose_section &&
                                         !archive_left;
                    log << "  title \"" << title << "\", mips \"" << mips << "\", inspector "
                        << (loose_section ? "Loose file" : "no Loose file section")
                        << (archive_left ? " + other sections" : "") << ": " << (meta_ok ? "ok" : "WRONG") << "\n";
                    shot("loose-" + s.path.filename().replace_extension().string().substr(6) + "-" +
                             s.path.extension().string().substr(1),
                         [run, k] { (*run)(k + 1); });
                });
            });
        };
        (*run)(0);
    }

    // After a loose file: a catalogue name update keeps its header (the archive row
    // selected before it is not what the preview shows), and an archive selection drops
    // the loose file's details as it starts, before any apply.
    void leave_loose(std::function<void()> done) {
        const std::string name = str(app.ui->get_preview_title());
        log << "a name update over a loose file (selected base " << app.selected_base << ")\n";
        app.refresh_visible_names();
        const std::string after = str(app.ui->get_preview_title());
        log << "  title \"" << after << "\": " << (!name.empty() && after == name ? "ok" : "WRONG") << "\n";
        const uint32_t base = texture_base ? texture_base : (bases.empty() ? 0 : bases.front());
        if (!base) return done();
        log << "an archive selection after a loose file\n";
        const uint32_t before = app.applied_serial;
        app.open_base(base);
        const bool path_gone = cm::loose_file_path().empty();
        const bool info_gone = cm::info_text().find(L"Loose file") == std::wstring::npos;
        log << "  as it starts: loose path " << (path_gone ? "cleared" : "KEPT") << ", inspector "
            << (info_gone ? "without" : "STILL WITH") << " the loose file: "
            << (path_gone && info_gone ? "ok" : "WRONG") << "\n";
        wait_until([this, before] { return app.applied_serial != before; }, [this, base, done] {
            wait_settled([this, base, done] {
                bool loose = false;
                for (const cm::InfoSection& sec : app.info_parsed) loose |= sec.title == L"Loose file";
                const std::string title = str(app.ui->get_preview_title());
                const bool ok = app.applied_base == base && !loose && title.find("loose-") == std::string::npos;
                log << "  applied base " << app.applied_base << ", title \"" << title << "\", inspector "
                    << (loose ? "STILL WITH" : "without") << " the loose file: " << (ok ? "ok" : "WRONG") << "\n";
                done();
            });
        });
    }

    // A text source that throws, as a build that runs out of memory would: the
    // worker's boundary turns it into the slot's status and the hub settles.
    void throwing(std::function<void()> done) {
        log << "a text source that throws std::bad_alloc\n";
        app.pane_viewers->texts().set_source(PaneViewers::kTextSlot, []() -> std::wstring { throw std::bad_alloc(); });
        wait_settled([this, done] {
            const std::string st = str(app.pane_viewers->texts().state(PaneViewers::kTextSlot).status);
            log << "  status \"" << st << "\": "
                << (st == "Not enough memory to show this text" ? "ok" : "WRONG") << "\n";
            done();
        });
    }

    void look(std::function<void()> done) {
        if (app.view_kind == 20) return look_image(std::move(done));
        if (app.view_kind == 21) return look_text(std::move(done));
        log << "  not one of the shell's viewers (kind " << app.view_kind << ")\n";
        shot("other", done);
    }

    void report_image() {
        ImageHub& h = app.pane_viewers->images();
        const cm::ImagePixels px = h.pixels(PaneViewers::kImageSlot);
        log << "  image " << px.width << " x " << px.height << " " << px.format << ", channels " << h.channels(0)
            << ", turns " << h.turns(0) << ", alpha " << (px.valid() && cm::image_has_alpha(px) ? "yes" : "no");
        const std::string st = h.status(0);
        if (!st.empty()) log << ", status \"" << st << "\"";
        log << "\n";
    }
    void look_image(std::function<void()> done) {
        report_image();
        const auto& views = app.ui->global<ImageViews>();
        ImageHub& h = app.pane_viewers->images();
        const bool alpha = h.pixels(0).valid() && cm::image_has_alpha(h.pixels(0));
        shot("image-fit", [this, &views, &h, alpha, done] {
            // Alpha alone for a transparent image, else red alone.
            h.render(0, alpha ? cm::kImageA : cm::kImageR, 0);
            // The buttons read the published frame: it must say what was asked at once,
            // before the worker has drawn it (a second click builds on it).
            {
                const auto f = views.get_frames()->row_data(0);
                const int want = static_cast<int>(alpha ? cm::kImageA : cm::kImageR);
                log << "  published at once: channels " << (f ? f->channels : -1) << ", busy "
                    << (f && f->busy ? "yes" : "no") << ": " << (f && f->channels == want ? "ok" : "WRONG") << "\n";
            }
            wait_settled([this, &views, &h, alpha, done] {
                report_image();
                shot(alpha ? "image-alpha" : "image-red", [this, &views, &h, done] {
                    h.render(0, cm::kImageAll, 1);
                    views.set_background(2);
                    wait_settled([this, &views, &h, done] {
                        report_image();
                        shot("image-white-turned", [this, &views, &h, done] {
                            h.render(0, cm::kImageAll, 0);
                            views.set_background(0);
                            wait_settled(done);
                        });
                    });
                });
            });
        });
    }

    void report_text() {
        TextHub& h = app.pane_viewers->texts();
        const TextState st = h.state(PaneViewers::kTextSlot);
        auto doc = h.document(0);
        log << "  text: language \"" << str(st.language) << "\", can highlight " << (st.can_highlight ? "yes" : "no")
            << ", too large " << (st.too_large ? "yes" : "no") << ", rows " << h.row_count(0) << ", wrap "
            << h.wrap_cols(0) << ", widest " << st.max_cols;
        if (doc) log << ", lines " << doc->line_count() << ", chars " << doc->shown_chars() << " of " << doc->total_chars();
        if (st.note.size()) log << ", note \"" << str(st.note) << "\"";
        if (st.status.size()) log << ", status \"" << str(st.status) << "\"";
        const TextHub::Timing tm = h.timing(0);
        const TextHub::RowStats rs = TextHub::row_stats();
        log << ", rows made " << rs.rows << " (" << rs.runs << " runs, " << static_cast<int>(rs.ms) << " ms)";
        log << ", worker " << static_cast<int>(tm.work_ms) << " ms, then " << static_cast<int>(tm.wait_ms)
            << " ms to the UI thread\n";
    }
    void look_text(std::function<void()> done) {
        report_text();
        const auto& views = app.ui->global<TextViews>();
        shot("text", [this, &views, done] {
            views.set_wrap(true);
            // The component asks for the new width; the hub lays the text out again.
            wait_ms(200, [this, &views, done] {
                wait_settled([this, &views, done] {
                    report_text();
                    shot("text-wrapped", [this, &views, done] {
                        views.set_wrap(false);
                        wait_ms(200, [this, done] { wait_settled(done); });
                    });
                });
            });
        });
    }
};

} // namespace

std::shared_ptr<void> make_views_tour(App& app, const std::string& dir) { return std::make_shared<ViewsTour>(app, dir); }

} // namespace castlemist::shell
