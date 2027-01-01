/// @file
/// @brief The window of Tools > Compare (tool_windows.h): ui/file_compare.slint over the model of
///        castlemist/ui/shell_compare.h. The two 3D pictures are native children laid over their
///        places before every frame, as in print_window.cpp; they turn and zoom together.

#include "tool_windows.h"

#include "shell_app.h"
#include "shell_swap.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"

#include "file_compare.h"  // generated from ui/file_compare.slint, in namespace cmcompare

#include "castlemist/format/picture_compare.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/model_surface.h"
#include "castlemist/ui/shell_catalog.h"
#include "castlemist/ui/shell_compare.h"

#include <commctrl.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace gui = cmcompare;
namespace ex = castlemist::extract;
using castlemist::ui::ModelSurface;
using std::chrono::milliseconds;
using Tool = cm::CompareTool;

constexpr UINT_PTR kSubclassId = 0x4332;  // 'C2'
constexpr UINT_PTR kSyncTimer = 0x4332;
constexpr size_t kMostThings = 300;   // of one list beside the models

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

LRESULT CALLBACK compare_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR sync) {
    switch (msg) {
    case WM_TIMER:
        if (wp != kSyncTimer) break;
        if (const auto* fn = reinterpret_cast<const std::function<void()>*>(sync); fn && *fn) (*fn)();
        return 0;
    case WM_LBUTTONDOWN:
        if (GetFocus() != h) SetFocus(h);   // back from a native picture
        break;
    case WM_NCDESTROY: RemoveWindowSubclass(h, compare_proc, id); break;
    default: break;
    }
    return DefSubclassProc(h, msg, wp, lp);
}

int state_of(ex::FieldState s, bool moved) {
    switch (s) {
    case ex::FieldState::Changed: return moved ? 4 : 1;
    case ex::FieldState::OnlyLeft: return 2;
    case ex::FieldState::OnlyRight: return 3;
    default: return 0;
    }
}

/// The picture without its alpha, or its alpha as grey.
slint::Image to_image(const std::vector<uint8_t>& rgba, int w, int h, bool alpha) {
    if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t>(w) * h * 4) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    auto* out = reinterpret_cast<uint8_t*>(buf.begin());
    const uint8_t* in = rgba.data();
    for (size_t i = 0, n = static_cast<size_t>(w) * h; i < n; ++i, in += 4, out += 4) {
        out[0] = alpha ? in[3] : in[0];
        out[1] = alpha ? in[3] : in[1];
        out[2] = alpha ? in[3] : in[2];
        out[3] = 255;
    }
    return slint::Image(buf);
}

std::string hex_at(size_t at) {
    char b[24];
    std::snprintf(b, sizeof b, "%08zX", at);
    return b;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct CompareWin {
    App& app;
    slint::ComponentHandle<gui::CompareWindow> ui = gui::CompareWindow::create();
    std::shared_ptr<slint::VectorModel<gui::FcField>> fields = std::make_shared<slint::VectorModel<gui::FcField>>();
    std::shared_ptr<slint::VectorModel<gui::FcBytes>> bytes = std::make_shared<slint::VectorModel<gui::FcBytes>>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, tick;
    std::function<void()> on_sync;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unique_ptr<ModelSurface> views[2];
    std::shared_ptr<const ModelPreview> shown_model[2];
    ModelSurface::Mode mode = ModelSurface::Mode::Full;
    std::string playing;                       ///< the clip both play, "" at rest
    const void* shown_pictures = nullptr;      ///< the result the pictures are of
    int channel = 0, boost = 1;
    std::vector<std::string> clip_of;          ///< by click number
    std::vector<uint32_t> file_of;             ///< by click number, a texture's
    std::unique_ptr<Tool> tool;                // last: it calls into the rest

    explicit CompareWin(App& a) : app(a) {}
    ~CompareWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<gui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    // ---- the models

    void place_views() {
        const float k = ui->window().scale_factor();
        const auto px = [k](float v) { return static_cast<LONG>(std::lround(v * k)); };
        const bool on = ui->get_models_on() && top && !IsIconic(top);
        for (int i = 0; i < 2; ++i) {
            if (!views[i]) continue;
            const float x = ui->get_view_x() + static_cast<float>(i) * (ui->get_view_w() + 4);
            const RECT r{px(x), px(ui->get_view_y()), px(x + ui->get_view_w()), px(ui->get_view_y() + ui->get_view_h())};
            if (!on || !views[i]->has_model() || r.right - r.left < 8 || r.bottom - r.top < 8) views[i]->hide();
            else views[i]->place(r);
        }
    }

    /// Both from as far away as the larger one needs, so that sizes can be compared.
    void home() {
        for (auto& v : views) v->reset_view();
        const auto a = views[0]->camera(), b = views[1]->camera();
        if (a.distance >= b.distance) views[1]->set_camera(a);
        else views[0]->set_camera(b);
    }

    void show_models() {
        const ex::FileCompare* r = tool->result();
        const bool models = r && r->view == Tool::View::Model;
        if (models && !views[0] && top)
            for (int i = 0; i < 2; ++i) {
                views[i] = ModelSurface::create(top);
                if (!views[i]) return views[0].reset();
                views[i]->on_view = [this, i](bool reset) {
                    if (reset) home();
                    else views[1 - i]->set_camera(views[i]->camera());
                };
            }
        if (!views[0] || !views[1]) return;
        bool other = false;
        for (int i = 0; i < 2; ++i) {
            const std::shared_ptr<const ModelPreview> m = models && tool->file(i) ? tool->file(i)->model : nullptr;
            if (m == shown_model[i]) continue;
            shown_model[i] = m;
            views[i]->set_model(m);
            other = true;
        }
        if (other) {
            playing.clear();
            if (models) {
                pick_mode(mode);
                place_views();   // the home view goes by their size
                home();
            }
        }
        ui->set_playing(ss(playing));
    }

    void pick_mode(ModelSurface::Mode m) {
        const bool shaders = views[0] && views[1] && views[0]->shader_available() && views[1]->shader_available();
        if (m == ModelSurface::Mode::Shader && !shaders) m = ModelSurface::Mode::Full;
        mode = m;
        for (auto& v : views)
            if (v) v->set_mode(m);
        ui->set_shader_ok(shaders);
        ui->set_mode(static_cast<int>(m));
    }

    /// The same clip on both, from its start; one without it stands still.
    void play(const std::string& clip) {
        if (!views[0] || !views[1]) return;
        playing = clip == playing ? "" : clip;
        for (int i = 0; i < 2; ++i) {
            int at = -1;
            if (!playing.empty() && tool->file(i)) {
                const std::vector<std::string>& clips = tool->file(i)->facts.clips;
                const auto it = std::ranges::find(clips, playing);
                if (it != clips.end()) at = static_cast<int>(it - clips.begin());
            }
            views[i]->play_clip(at);
        }
        ui->set_playing(ss(playing));
        show_facts();
    }

    // ---- the pictures

    void show_pictures() {
        const ex::FileCompare* r = tool->result();
        const auto& c = ui->global<gui::CompareUi>();
        if (!r || !r->picture) {
            shown_pictures = nullptr;
            c.set_game({}), c.set_ours({}), c.set_difference({});
            return;
        }
        const int wanted = c.get_boost();
        if (shown_pictures == r && wanted == boost) return;
        const ex::PictureDiff& d = *r->picture;
        const ex::ComparePicture &a = tool->file(0)->picture, &b = tool->file(1)->picture;
        const bool fresh = shown_pictures != r;
        shown_pictures = r;
        boost = wanted;
        if (fresh) {
            gui::CompareState s{};
            s.on = true, s.pair = 1, s.ready = true;
            s.aspect = d.height ? static_cast<float>(d.width) / static_cast<float>(d.height) : 1.0f;
            s.scale = static_cast<float>(std::max(a.width, b.width));
            c.set_s(s);
            c.set_drag_pans(true);
            c.set_first_name("Left");
            c.set_second_name("Right");
            c.invoke_whole();
            if (a.rgba) c.set_game(to_image(*a.rgba, a.width, a.height, channel == 1));
            if (b.rgba) c.set_ours(to_image(*b.rgba, b.width, b.height, channel == 1));
        }
        if (d.width) {
            if (channel == 1) {
                std::vector<uint8_t> off(d.left->size(), 255);
                for (size_t i = 0; i < off.size(); i += 4)
                    off[i] = off[i + 1] = off[i + 2] = static_cast<uint8_t>(std::min(255, std::abs(int((*d.left)[i + 3]) - int((*d.right)[i + 3])) * boost));
                c.set_difference(to_image(off, d.width, d.height, false));
            } else {
                const std::vector<uint8_t> off =
                    castlemist::img::difference_picture({d.width, d.height, d.left->data()}, {d.width, d.height, d.right->data()}, boost);
                c.set_difference(to_image(off, d.width, d.height, false));
            }
        }
        std::string note;
        if (d.resized)
            note = "The sizes differ: " + std::to_string(a.width) + " \u00D7 " + std::to_string(a.height) + " and " + std::to_string(b.width) + " \u00D7 " +
                   std::to_string(b.height) + ". Compared at " + std::to_string(d.width) + " \u00D7 " + std::to_string(d.height) + ".";
        ui->set_pictures_note(ss(note));
    }

    // ---- the facts

    void show_facts() {
        const auto facts = std::make_shared<slint::VectorModel<gui::FcFact>>();
        const auto things = std::make_shared<slint::VectorModel<gui::FcThing>>();
        clip_of.clear(), file_of.clear();
        const ex::FileCompare* r = tool->result();
        if (r) {
            for (const ex::CompareFact& f : r->facts) {
                gui::FcFact c{};
                c.name = ss(f.name), c.left = ss(f.left), c.right = ss(f.right), c.differs = f.differs;
                facts->push_back(c);
            }
            const auto click = [&](std::string clip, uint32_t file) {
                clip_of.push_back(std::move(clip));
                file_of.push_back(file);
                return static_cast<int>(clip_of.size()) - 1;
            };
            const auto list = [&](const char* name, const std::vector<ex::SideItem>& items, bool clips) {
                if (items.empty()) return;
                const size_t left = static_cast<size_t>(std::ranges::count_if(items, [](const auto& i) { return i.left && !i.right; }));
                const size_t right = static_cast<size_t>(std::ranges::count_if(items, [](const auto& i) { return i.right && !i.left; }));
                std::string head = name;
                if (!left && !right) head += ": the same " + cm::format_count(items.size());
                else head += ": " + cm::format_count(left) + " only left, " + cm::format_count(right) + " only right";
                gui::FcThing h{};
                h.heading = true, h.click = -1, h.name = ss(head);
                things->push_back(h);
                for (size_t i = 0; i < items.size(); ++i) {
                    gui::FcThing t{};
                    t.click = -1;
                    if (i >= kMostThings) {
                        t.name = ss("and " + cm::format_count(items.size() - i) + " more");
                        things->push_back(t);
                        break;
                    }
                    const ex::SideItem& s = items[i];
                    t.name = ss(s.name);
                    t.state = s.left && s.right ? 0 : s.left ? 2 : 3;
                    if (clips) t.click = click(s.name, 0), t.active = !playing.empty() && s.name == playing;
                    else if (s.file_id) t.click = click({}, s.file_id);
                    things->push_back(t);
                }
            };
            if (r->model) {
                list("Clips", r->model->clips, true);
                list("Textures", r->model->textures, false);
                list("Bones", r->model->bones, false);
            }
        }
        ui->set_facts(facts);
        ui->set_things(things);
    }

    // ---- the lists

    gui::FcField field(size_t at) {
        const ex::FieldRows& f = *tool->fields();
        const ex::FieldRows::Row& r = f.row(at);
        const ex::FieldRows::Text t = f.text(at);
        gui::FcField c{};
        c.at = static_cast<int>(at);
        c.depth = r.depth;
        c.kind = static_cast<int>(r.kind);
        c.state = r.kind == ex::FieldRows::Row::Kind::Pair ? state_of(r.state, r.moved) : 0;
        c.opens = r.opens, c.open = r.open;
        c.name = ss(t.name), c.left = ss(t.left), c.right = ss(t.right), c.note = ss(t.note);
        return c;
    }

    gui::FcBytes byte_row(size_t at) {
        const ex::ByteRows& b = *tool->bytes();
        const ex::ByteRows::Row r = b.row(at);
        gui::FcBytes c{};
        c.at = static_cast<int>(at);
        c.state = r.kind == ex::BytePiece::Kind::OnlyLeft ? 2 : r.kind == ex::BytePiece::Kind::OnlyRight ? 3 : r.changed ? 1 : 0;
        const auto side = [](std::span<const uint8_t> all, size_t from, size_t n, slint::SharedString& place, slint::SharedString& hex, slint::SharedString& text) {
            if (!n) return;
            static const char kDigits[] = "0123456789ABCDEF";
            std::string h, t;
            for (const uint8_t v : all.subspan(from, n)) {
                h += kDigits[v >> 4], h += kDigits[v & 15], h += ' ';
                t += v >= 32 && v < 127 ? static_cast<char>(v) : '.';
            }
            place = ss(hex_at(from)), hex = ss(h), text = ss(t);
        };
        side(b.left(), r.left, r.left_size, c.left_at, c.left, c.left_text);
        side(b.right(), r.right, r.right_size, c.right_at, c.right, c.right_text);
        const auto marks = std::make_shared<slint::VectorModel<gui::FcMark>>();
        for (int i = 0; i < 16; ++i) {
            if (!(r.changed >> i & 1)) continue;
            gui::FcMark m{};
            m.at = i;
            while (i < 16 && (r.changed >> i & 1)) ++i;
            m.count = i - m.at;
            marks->push_back(m);
        }
        c.marks = marks;
        return c;
    }

    /// Fills the rows on show; the others do not exist.
    template <class Row, class Make>
    void fill(slint::VectorModel<Row>& model, size_t count, Make make) {
        const size_t from = std::min(count, static_cast<size_t>(std::max(0, ui->get_first())));
        const size_t n = std::min(count - from, static_cast<size_t>(std::max(0, ui->get_shown())));
        while (model.row_count() > n) model.erase(model.row_count() - 1);
        for (size_t i = 0; i < n; ++i) {
            if (i < model.row_count()) model.set_row_data(i, make(from + i));
            else model.push_back(make(from + i));
        }
    }

    void fill_rows() {
        const bool f = tool->tab() == Tool::Tab::Fields && tool->fields(), b = tool->tab() == Tool::Tab::Bytes && tool->bytes();
        ui->set_field_count(f ? static_cast<int>(tool->fields()->size()) : 0);
        ui->set_byte_count(b ? static_cast<int>(tool->bytes()->size()) : 0);
        fill(*fields, f ? tool->fields()->size() : 0, [this](size_t at) { return field(at); });
        fill(*bytes, b ? tool->bytes()->size() : 0, [this](size_t at) { return byte_row(at); });
    }

    // ---- all

    void show_side(int i) {
        gui::FcSide s{};
        s.any = tool->base(i) != 0;
        s.title = ss(tool->title(i));
        s.about = ss(tool->about(i));
        s.failed = tool->failed(i);
        i ? ui->set_right(s) : ui->set_left(s);
    }

    void show_hits(int side) {
        const auto rows = std::make_shared<slint::VectorModel<gui::FcHit>>();
        for (const Tool::Hit& h : tool->hits(side)) {
            gui::FcHit c{};
            c.title = ss(h.title), c.note = ss(h.note);
            rows->push_back(c);
        }
        if (side) ui->set_right_hits(rows), ui->set_right_note(ss(tool->hits_note(side)));
        else ui->set_left_hits(rows), ui->set_left_note(ss(tool->hits_note(side)));
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Sides)
            for (int i : {0, 1}) show_side(i);
        if (c & Tool::Hits)
            for (int i : {0, 1}) show_hits(i);
        const ex::FileCompare* r = tool->result();
        if (c & (Tool::Result | Tool::Status)) {
            ui->set_ready(r != nullptr);
            const std::string words = tool->words();
            ui->set_words(ss(words.empty() ? tool->status() : words));
            const bool same = r && (r->same_bytes || words.starts_with("Same bytes"));
            const bool known = r && (!r->words.empty() || (r->view == Tool::View::Fields ? tool->fields() != nullptr : tool->bytes() != nullptr));
            ui->set_verdict(!known ? 0 : same ? 1 : 2);
        }
        if (c & Tool::Result) {
            ui->set_look_name(tool->has_tab(Tool::Tab::Look) ? r->view == Tool::View::Model ? "3D" : "Picture" : "");
            ui->set_pictures(r && r->view == Tool::View::Picture);
            ui->set_has_fields(tool->has_tab(Tool::Tab::Fields));
            ui->set_tab(static_cast<int>(tool->tab()));
            show_models();
            show_pictures();
            show_facts();
        }
        if (c & (Tool::Rows | Tool::Result)) {
            const std::string fields_note = tool->fields_note(), bytes_note = tool->bytes_note();
            ui->set_fields_note(ss(fields_note));
            ui->set_bytes_note(ss(bytes_note));
            ui->set_changes_only(tool->changes_only());
            const int before = ui->get_current();
            ui->set_current(tool->current());
            ui->set_field_count(tool->fields() ? static_cast<int>(tool->fields()->size()) : 0);
            ui->set_byte_count(tool->bytes() ? static_cast<int>(tool->bytes()->size()) : 0);
            if (c & Tool::Result) ui->invoke_to_top();
            if (before != tool->current()) ui->invoke_reveal(tool->current());
            fill_rows();
        }
        const std::string status = tool->status(), words = tool->words();
        ui->set_status(ss(words.empty() || status == words ? "" : status));   // the line on top says it already
        ui->set_busy(tool->busy());
        ui->set_progress(tool->progress());
        ui->set_stopped(tool->stopped());
        place_views();
    }

    void wire() {
        ui->set_fields(fields);
        ui->set_bytes(bytes);
        ui->on_searched([this](int side, slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, side] { look(side); });
        });
        ui->on_accepted([this](int side) {
            act([this, side](Tool& t) {
                if (search_timer.running()) search_timer.stop();
                if (t.hits(side).empty()) look(side);
                take(side, 0);
            });
        });
        ui->on_hit_picked([this](int side, int i) { act([this, side, i](Tool&) { take(side, static_cast<size_t>(i)); }); });
        ui->on_hits_closed([this] {
            act([](Tool& t) {
                t.close_hits(0);
                t.close_hits(1);
            });
        });
        ui->on_show_file([this](int side) { act([side](Tool& t) { t.open_file(side); }); });
        ui->on_swap([this] { act([](Tool& t) { t.swap(); }); });
        ui->on_tab_picked([this](int tab) {
            act([this, tab](Tool& t) {
                t.set_tab(static_cast<Tool::Tab>(tab));
                ui->invoke_focus_list();
            });
        });
        ui->on_mode_picked([this](int m) { act([this, m](Tool&) { pick_mode(static_cast<ModelSurface::Mode>(m)); }); });
        ui->on_reset_view([this] {
            act([this](Tool&) {
                if (views[0] && views[1]) home();
            });
        });
        ui->on_stop_clip([this] { act([this](Tool&) { play(playing); }); });
        ui->on_thing_clicked([this](int n) {
            act([this, n](Tool&) {
                if (n < 0 || static_cast<size_t>(n) >= clip_of.size()) return;
                if (const uint32_t file = file_of[static_cast<size_t>(n)]) {
                    if (const uint32_t base = cm::base_of_file_id(file)) app.open_base(base);
                } else {
                    play(std::string(clip_of[static_cast<size_t>(n)]));
                }
            });
        });
        ui->on_channel_picked([this](int c) {
            act([this, c](Tool&) {
                channel = c;
                ui->set_channel(c);
                const auto& g = ui->global<gui::CompareUi>();
                const float zoom = g.get_zoom(), cx = g.get_cx(), cy = g.get_cy();
                shown_pictures = nullptr;
                show_pictures();
                g.set_zoom(zoom), g.set_cx(cx), g.set_cy(cy);
            });
        });
        ui->on_changes_only_toggled([this] { act([](Tool& t) { t.set_changes_only(!t.changes_only()); }); });
        ui->on_go([this](bool forward) { act([forward](Tool& t) { t.go(forward); }); });
        ui->on_rows_moved([this] { act([this](Tool&) { fill_rows(); }); });
        ui->on_row_picked([this](int at, bool clicked) {
            act([at, clicked](Tool& t) {
                const ex::FieldRows* f = t.tab() == Tool::Tab::Fields ? t.fields() : nullptr;
                if (clicked && f && at >= 0 && static_cast<size_t>(at) < f->size() &&
                    (f->row(static_cast<size_t>(at)).opens || f->row(static_cast<size_t>(at)).kind == ex::FieldRows::Row::Kind::More))
                    t.toggle(at);
                else t.pick_row(at);
            });
        });
        ui->on_row_opened([this](int at, bool open) {
            act([at, open](Tool& t) {
                const ex::FieldRows* f = t.fields();
                if (!f || at < 0 || static_cast<size_t>(at) >= f->size()) return;
                const ex::FieldRows::Row& r = f->row(static_cast<size_t>(at));
                if (r.kind == ex::FieldRows::Row::Kind::More ? open : r.opens && r.open != open) return t.toggle(at);
                if (open) return t.pick_row(std::min(at + 1, static_cast<int>(f->size()) - 1));
                int up = at;   // to what it is in
                while (up > 0 && f->row(static_cast<size_t>(up)).depth >= r.depth) --up;
                t.pick_row(up);
            });
        });
        ui->on_stop([this] { act([](Tool& t) { t.stop(); }); });
        ui->on_again([this] { act([](Tool& t) { t.again(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_compare_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_compare_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void look(int side) { tool->find(side, str(side ? ui->get_right_text() : ui->get_left_text())); }

    void take(int side, size_t hit) {
        if (hit >= tool->hits(side).size()) return;
        side ? ui->set_right_text({}) : ui->set_left_text({});
        tool->pick(side, hit);
    }

    void open() {
        wire();
        tool = std::make_unique<Tool>(Tool::app_host());
        tool->on_change = [this](unsigned c) { changed(c); };
        colours();
        changed(~0u);
        on_sync = [this] { place_views(); };
        const auto error = ui->window().set_rendering_notifier([this](slint::RenderingState state, slint::GraphicsAPI) {
            swap_without_waiting(state);
            if (state == slint::RenderingState::BeforeRendering) place_views();
        });
        const bool notifier = !error.has_value();
        ui->show();
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this, notifier] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            SetWindowLongPtrW(top, GWL_STYLE, GetWindowLongPtrW(top, GWL_STYLE) | WS_CLIPCHILDREN);
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_compare_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            SetWindowSubclass(top, compare_proc, kSubclassId, reinterpret_cast<DWORD_PTR>(&on_sync));
            SetTimer(top, kSyncTimer, notifier ? 100 : 16, nullptr);
            show_models();   // a result may have come before the window
            place_views();
        });
        tick.start(slint::TimerMode::Repeated, milliseconds(100), [this] {
            if (tool->busy()) ui->set_progress(tool->progress());
            const auto& c = ui->global<gui::CompareUi>();
            if (shown_pictures && c.get_boost() != boost) show_pictures();
        });
        // View > Theme changes the palette, and File > Open the archive, under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
            tool->refresh();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &tick}) t->stop();
        if (top && IsWindow(top)) {
            KillTimer(top, kSyncTimer);
            RemoveWindowSubclass(top, compare_proc, kSubclassId);
        }
        for (auto& v : views) v.reset();   // the native pictures go before their window
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<CompareWin> g_compare;
uint32_t g_first = 0;       // picked with "Compare with..."
uint64_t g_first_of = 0;    // in this archive

} // namespace

void install_compare_window(App& app) { g_app_shell = &app; }

void open_compare_window(uint32_t left, uint32_t right) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_compare) {
        g_compare = std::make_unique<CompareWin>(*g_app_shell);
        if (g_place) place_compare_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_compare->open();
    } else if (g_compare->top) {
        raise_tool_window(g_compare->top);
    }
    if (left) g_compare->tool->set(0, left);
    if (right) g_compare->tool->set(1, right);
}

void close_compare_window() {
    if (!g_compare) return;
    const std::unique_ptr<CompareWin> gone = std::move(g_compare);
    gone->close();
}

uint32_t compare_first() { return g_first_of == cm::archive_generation() ? g_first : 0; }
void set_compare_first(uint32_t base) {
    g_first = base;
    g_first_of = cm::archive_generation();
}

HWND compare_top() { return g_compare ? g_compare->top : nullptr; }
cm::CompareTool* compare_tool() { return g_compare ? g_compare->tool.get() : nullptr; }
castlemist::ui::ModelSurface* compare_view(int side) { return g_compare ? g_compare->views[side].get() : nullptr; }

void place_compare_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_compare) return;
    g_compare->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_compare->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void compare_search_box(int side, const std::string& text) {
    if (!g_compare) return;
    side ? g_compare->ui->set_right_text(ss(text)) : g_compare->ui->set_left_text(ss(text));
    g_compare->look(side);
}

void compare_picture_view(int view, int channel, float zoom, float x, float y) {
    if (!g_compare) return;
    g_compare->ui->invoke_channel_picked(channel);
    const auto& c = g_compare->ui->global<gui::CompareUi>();
    c.set_view(view);
    c.set_zoom(zoom), c.set_cx(x), c.set_cy(y);
}

void compare_play(const std::string& clip) {
    if (g_compare) g_compare->play(clip);
}

} // namespace castlemist::shell
