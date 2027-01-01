/// @file
/// @brief The window of Tools > Emotes and finishers (tool_windows.h): ui/emotes.slint over the model of
///        castlemist/ui/shell_emotes.h.

#include "tool_windows.h"

#include "export_strip.h"
#include "drawn_side.h"
#include "shell_app.h"
#include "shell_swap.h"
#include "shell_ticker.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"

#include "emotes.h"  // generated from ui/emotes.slint, in namespace cmemotes

#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_character.h"
#include "castlemist/ui/shell_emotes.h"
#include "castlemist/ui/shell_tools.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace eui = cmemotes;
namespace fx = castlemist::skillfx;
using std::chrono::milliseconds;
using Tool = cm::EmoteTool;

constexpr float kMostWidth = 1920.0f;   // physical px drawn; a wider pane scales it up
constexpr float kTurn = 0.0075f;        // radians a pixel of drag
constexpr std::array<float, 6> kSpeeds = {0.1f, 0.25f, 0.5f, 1.0f, 1.5f, 2.0f};
constexpr std::array<const char*, 6> kSpeedNames = {"0.1x", "0.25x", "0.5x", "1x", "1.5x", "2x"};

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(int w, int h, const std::vector<uint8_t>& px) {
    const size_t bytes = w > 0 && h > 0 ? static_cast<size_t>(w) * static_cast<size_t>(h) * 4 : 0;
    if (!bytes || px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    std::memcpy(buf.begin(), px.data(), bytes);
    return slint::Image(buf);
}

std::shared_ptr<slint::Model<slint::SharedString>> strings(const std::vector<std::string>& all) {
    auto out = std::make_shared<slint::VectorModel<slint::SharedString>>();
    for (const std::string& s : all) out->push_back(ss(s));
    return out;
}

// The list's rows, made when Slint asks for them: it asks only for those on show.
class EmoteRows : public slint::Model<eui::EmRow> {
public:
    std::function<size_t()> count;
    std::function<eui::EmRow(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<eui::EmRow> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
};

/// Who is open in Character Creation.
std::vector<Tool::Who> open_characters() {
    std::vector<Tool::Who> out;
    if (const auto* t = char_tool(); t && t->editor().race() >= 0) {
        Tool::Who w;
        t->editor().composed(w.caster.manifest, w.caster.look);
        w.label = w.caster.manifest.name + " (Character Creation)";
        out.push_back(std::move(w));
    }
    return out;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height
bool g_mute = false;           // the tour makes no sound
int g_unheard = 0;             // but counts them

struct EmoteWin {
    App& app;
    slint::ComponentHandle<eui::EmotesWindow> ui = eui::EmotesWindow::create();
    WikiHook<eui::Wiki> wiki;
    StarJoin<eui::Star> star;
    ExportStripFeed<eui::ExportJobRow> exports;
    std::shared_ptr<EmoteRows> rows = std::make_shared<EmoteRows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, rest_timer;
    ShellTicker ticker{[this] { tick(); }};
    std::chrono::steady_clock::time_point last;
    cm::Palette palette{};
    HWND top = nullptr;
    float width = 0, height = 0;   ///< of the picture, as Slint has it
    bool was_front = false;
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit EmoteWin(App& a) : app(a) {}
    ~EmoteWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<eui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    eui::EmRow make(size_t i) {
        const Tool::Row t = tool->row(i);
        eui::EmRow r{};
        r.name = ss(t.name);
        r.about = ss(t.about);
        r.finisher = t.finisher;
        r.tag = ss(!t.finisher && t.effects ? "Effects" : "");
        if (const Tool::Icon* icon = tool->icon(i, drawn_side(ui, ui->global<eui::Drawn>().get_row())); icon && !icon->px.empty()) {
            r.icon = to_image(icon->w, icon->h, icon->px);
            r.has_icon = true;
        }
        return r;
    }

    void wake() {
        if (!tool || !top || ticker.running()) return;
        last = std::chrono::steady_clock::now();
        ticker.run(top);
    }
    void tick() {
        const auto now = std::chrono::steady_clock::now();
        const double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        if (!tool) return ticker.stop();
        // Nobody says that a minimized window is back: it goes on asking (frame_pacer.h).
        if (top && IsIconic(top)) return;
        if (!tool->tick(dt)) ticker.stop();
    }

    void show_time() {
        const cm::SkillClock& c = tool->clock();
        const double total = tool->bar_total(), at = std::min(tool->bar_at(), total);
        ui->set_at(total > 0 ? static_cast<float>(at / total) : 0.0f);
        ui->set_time_text(ss(cm::skill_seconds(at) + " / " + cm::skill_seconds(total)));
        ui->set_playing(c.playing);
        ui->set_can_stop(tool->can_stop());
        for (size_t i = 0; i < kSpeeds.size(); ++i)
            if (kSpeeds[i] == c.speed) ui->set_speed(static_cast<int>(i));
    }

    void show_marks() {
        auto marks = std::make_shared<slint::VectorModel<eui::EmMark>>();
        const auto act = tool->act();
        const double total = tool->bar_total();
        const auto add = [&](double at, fx::MarkKind kind) {
            eui::EmMark m{};
            m.at = static_cast<float>(act->to_bar(at) / total);
            m.kind = static_cast<int>(kind);
            marks->push_back(m);
        };
        if (act && total > 0) {
            double at = 0;   // of the bar: one round
            for (const fx::ActClip& c : act->clips) {
                if (at > 0) add(act->from_bar(at), fx::MarkKind::CastEnd);
                at += c.kind == fx::ActClip::Lies ? fx::kLiesBefore : c.seconds;
            }
            for (const fx::SkillMark& m : act->show.marks) add(m.at, m.kind);
        }
        ui->set_marks(marks);
        ui->set_goes_on(act && act->loops);
    }

    void show_detail() {
        const Tool::Info& d = tool->detail();
        ui->set_picked(d.any);
        ui->set_picked_finisher(d.finisher);
        ui->set_name(ss(d.name));
        ui->set_about(ss(d.about));
        ui->set_bodies(ss(d.bodies));
        ui->set_numbers(ss(d.numbers));
        ui->set_notes(strings(d.notes));
        auto parts = std::make_shared<slint::VectorModel<eui::EmPart>>();
        for (const Tool::Part& p : d.parts) {
            eui::EmPart r{};
            r.time = ss(p.time);
            r.what = ss(p.what);
            r.can_open = p.file != 0;
            r.shown = p.shown;
            r.plays = p.plays;
            parts->push_back(r);
        }
        ui->set_parts(parts);
        wiki.pick(d.wiki);
        star.refresh();
        show_marks();
    }

    void show_options() {
        ui->set_people(strings(tool->who_names()));
        ui->set_person(tool->who());
        ui->set_sound(tool->sound());
        ui->set_volume(static_cast<float>(tool->volume()) / 100.0f);
    }

    void show_kinds() {
        const auto counted = [](const std::string& what, size_t n) { return n ? what + " (" + cm::format_count(n) + ")" : what; };
        ui->set_finishers(tool->finishers());
        ui->set_emotes_word(ss(counted("Emotes", tool->count(false))));
        ui->set_finishers_word(ss(counted("Finishers", tool->count(true))));
        std::vector<std::string> filters;
        for (size_t f = 0; f < cm::kEmoteFilters; ++f)
            filters.push_back(counted(cm::emote_filter_name(static_cast<cm::EmoteFilter>(f)), tool->count_of(static_cast<cm::EmoteFilter>(f))));
        ui->set_filter_items(strings(filters));
        ui->set_filter(static_cast<int>(tool->filter()));
        if (str(ui->get_search_text()) != tool->typed()) ui->set_search_text(ss(tool->typed()));
    }

    void changed(unsigned c) {
        if (c & (Tool::Kinds | Tool::Rows)) show_kinds();
        if (c & Tool::Rows) {
            rows->reset();
            ui->set_current(tool->picked_row());
            const size_t n = tool->row_count();
            ui->set_count_text(ss(!tool->count(tool->finishers()) ? std::string() : cm::format_count(n) + (tool->finishers() ? n == 1 ? " finisher" : " finishers" : n == 1 ? " emote" : " emotes")));
        }
        if (c & Tool::Reveal) {
            if (tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
            else ui->invoke_to_top();
        }
        if (c & Tool::Detail) show_detail();
        if (c & (Tool::Options | Tool::Detail)) show_options();
        if (c & (Tool::Stage | Tool::Status | Tool::Rows)) {
            const cm::SkillStageState& s = tool->stage();
            ui->set_ready(s.ready && s.error.empty());
            ui->set_error(ss(s.error));
            ui->set_look(static_cast<int>(s.look));
            ui->set_status(ss(tool->count(false) ? tool->status() : std::string()));
            ui->set_busy(tool->reading() || s.loading);
            ui->set_empty_text(ss(tool->empty_text()));
            ui->set_can_save(tool->can_save());
            if (!s.ready && !s.loading) ui->set_has_picture(false);
        }
        if (c & Tool::Stage) show_marks();
        if (c & (Tool::Clock | Tool::Stage)) {
            show_time();
            wake();
        }
    }

    /// The choosers run messages: the window may be gone when they come back.
    void save(bool fbx) {
        if (!tool || !tool->can_save()) return;
        const std::weak_ptr<bool> here = alive;
        const std::wstring name = to_wide(tool->save_name());
        const std::optional<std::wstring> path =
            fbx ? cm::pick_folder(top, L"Pick a folder. The export makes one of its own in it.")
                : cm::pick_save_file(top, L"Export the model", L"glTF Binary (*.glb)\0*.glb\0All files\0*.*\0", L"glb", name + L".glb");
        if (path && here.lock() && tool) tool->save(fbx, to_utf8(*path));
    }

    void wire() {
        wiki.join(ui->global<eui::Wiki>());
        star.join(ui->global<eui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        exports.start(ui, castlemist::ui::ExportOwner::Emotes);
        rows->count = [this] { return tool ? tool->row_count() : size_t(0); };
        rows->make = [this](size_t i) { return make(i); };
        ui->set_rows(rows);
        ui->set_speed_items(strings({kSpeedNames.begin(), kSpeedNames.end()}));
        ui->on_kind_picked([this](bool finishers) { act([finishers](Tool& t) { t.set_finishers(finishers); }); });
        ui->on_filter_picked([this](int i) { act([i](Tool& t) { t.set_filter(static_cast<cm::EmoteFilter>(std::clamp(i, 0, static_cast<int>(cm::kEmoteFilters) - 1))); }); });
        ui->on_search_edited([this](slint::SharedString) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this] {
                if (tool) tool->search(str(ui->get_search_text()));
            });
        });
        ui->on_row_picked([this](int row) {
            ui->set_current(row);
            // Not every row a held arrow key passes.
            rest_timer.start(slint::TimerMode::SingleShot, milliseconds(120), [this, row] {
                if (tool) tool->pick(row);
            });
        });
        ui->on_resized([this](float w, float h) {
            width = w;
            height = h;
            act([this](Tool&) { size(); });
        });
        ui->on_turned([this](float dx, float dy) { act([dx, dy](Tool& t) { t.turn(dx * kTurn, dy * kTurn); }); });
        ui->on_zoomed([this](float dy) { act([dy](Tool& t) { t.zoom(dy > 0 ? 0.88f : 1.136f); }); });
        ui->on_camera_reset([this] { act([](Tool& t) { t.reset_camera(); }); });
        ui->on_play_pressed([this] { act([](Tool& t) { t.play(!t.clock().playing); }); });
        ui->on_again_pressed([this] { act([](Tool& t) { t.again(); }); });
        ui->on_stop_pressed([this] { act([](Tool& t) { t.stop(); }); });
        ui->on_sought([this](float at) { act([at](Tool& t) { t.seek(static_cast<double>(at) * t.bar_total()); }); });
        ui->on_speed_picked([this](int i) {
            act([i](Tool& t) {
                if (i >= 0 && static_cast<size_t>(i) < kSpeeds.size()) t.set_speed(kSpeeds[static_cast<size_t>(i)]);
            });
        });
        ui->on_look_picked([this](int look) { act([look](Tool& t) { t.set_look(static_cast<castlemist::render::WorldShading>(std::clamp(look, 0, 3))); }); });
        ui->on_sound_toggled([this] { act([](Tool& t) { t.set_sound(!t.sound()); }); });
        ui->on_volume_changed([this](float v) { act([v](Tool& t) { t.set_volume(static_cast<int>(v * 100.0f + 0.5f)); }); });
        ui->on_person_picked([this](int who) { act([who](Tool& t) { t.set_who(who); }); });
        ui->on_part_opened([this](int i) { act([i](Tool& t) { t.open_part(static_cast<size_t>(i)); }); });
        ui->on_open_model([this] { act([](Tool& t) { t.open_model(); }); });
        ui->on_save_glb([this] { act([this](Tool&) { save(false); }); });
        ui->on_save_fbx([this] { act([this](Tool&) { save(true); }); });
        ui->global<eui::Theme>().on_rescaled([this] { act([this](Tool&) { rows->reset(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_emotes_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_emotes_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void size() {
        const float scale = std::max(0.25f, ui->window().scale_factor());
        const float k = std::min(1.0f, kMostWidth / std::max(1.0f, width * scale));
        if (tool) tool->resize(static_cast<int>(width * scale * k), static_cast<int>(height * scale * k));
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.post = [weak = std::weak_ptr<bool>(alive)](std::function<void()> f) {
            slint::invoke_from_event_loop([weak, f = std::move(f)] {
                if (weak.lock()) f();
            });
        };
        host.characters = open_characters;
        if (g_mute) host.sounds.play = [](castlemist::snd::Pcm&&) { ++g_unheard; };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_row = [this](size_t row) { rows->changed(row); };
        tool->on_picture = [this](cm::StagePicture p) {
            ui->set_picture(to_image(p.width, p.height, p.rgba));
            ui->set_has_picture(true);
        };
        colours();
        (void)ui->window().set_rendering_notifier([](slint::RenderingState state, slint::GraphicsAPI) { swap_without_waiting(state); });
        ui->show();
        tool->start();
        changed(~0u);
        // The native window exists once the event loop has made it.
        open_timer.start(slint::TimerMode::Repeated, milliseconds(10), [this] {
            const HWND h = reinterpret_cast<HWND>(ui->window().win32_hwnd());
            if (!h) return;
            open_timer.stop();
            top = h;
            make_window_opaque(top);
            castlemist::ui::pace_paints(top);
            if (app.top && app.top != top) SetWindowLongPtrW(top, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(app.top));
            dress_tool_window(top, app.top);
            if (g_place) place_emotes_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
            size();
        });
        // View > Theme changes the palette under the open window; the character may be another one when it comes back.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
            const bool front = GetForegroundWindow() == top;
            if (front && !was_front) tool->refresh_who();
            was_front = front;
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &rest_timer}) t->stop();
        ticker.stop();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<EmoteWin> g_emotes;

} // namespace

void install_emotes_window(App& app) { g_app_shell = &app; }

void open_emotes_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_emotes) {
        g_emotes = std::make_unique<EmoteWin>(*g_app_shell);
        if (g_place) place_emotes_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_emotes->open();
    } else if (g_emotes->top) {
        raise_tool_window(g_emotes->top);
    }
}

void play_finisher(uint32_t id) {
    open_emotes_window();
    if (g_emotes && g_emotes->tool) g_emotes->tool->show(true, id);
}

void close_emotes_window() {
    if (!g_emotes) return;
    g_emotes->close();
    g_emotes.reset();
    // The program may end now: no thread of the picture outlives it.
    if (g_app_shell && g_app_shell->quitting)
        for (int i = 0; i < 2000 && !cm::SkillStage::idle(); ++i) Sleep(10);
}

HWND emotes_top() { return g_emotes ? g_emotes->top : nullptr; }
cm::EmoteTool* emote_tool() { return g_emotes ? g_emotes->tool.get() : nullptr; }
void mute_emotes() { g_mute = true; }
int emote_sounds() { return g_unheard; }

void place_emotes_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_emotes) return;
    g_emotes->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_emotes->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

} // namespace castlemist::shell
