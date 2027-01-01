/// @file
/// @brief The window of Tools > Builds (tool_windows.h): ui/builds.slint over the model of
///        castlemist/ui/shell_builds.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "tooltip_card.h"
#include "wiki_hook.h"

#include "builds.h"  // generated from ui/builds.slint, in namespace cmbuilds

#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_builds.h"
#include "castlemist/ui/shell_skills.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>

namespace castlemist::shell {
namespace {

namespace bui = cmbuilds;
using std::chrono::milliseconds;
using Tool = cm::BuildTool;

constexpr size_t kMostPasted = 1 << 20;   // letters
constexpr float kGroupHead = 32, kCellRow = 88, kGroupGap = 10;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(const Tool::Picture& p) {
    const size_t bytes = p.w > 0 && p.h > 0 ? static_cast<size_t>(p.w) * static_cast<size_t>(p.h) * 4 : 0;
    if (!bytes || p.px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(p.w), static_cast<uint32_t>(p.h));
    std::memcpy(buf.begin(), p.px.data(), bytes);
    return slint::Image(buf);
}

/// The clipboard's text; nothing when it has none.
std::string clipboard_text(HWND owner) {
    std::string out;
    if (!OpenClipboard(owner)) return out;
    if (const HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        const size_t most = std::min(kMostPasted, GlobalSize(h) / sizeof(wchar_t));
        if (const auto* w = static_cast<const wchar_t*>(GlobalLock(h))) {
            out = to_utf8(std::wstring(w, wcsnlen(w, most)));
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct BuildsWin {
    App& app;
    slint::ComponentHandle<bui::BuildsWindow> ui = bui::BuildsWindow::create();
    WikiHook<bui::Wiki> wiki;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, type_timer, copied_timer, picture_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    std::unordered_map<uint64_t, slint::Image> images;   ///< by file and size
    std::vector<Tool::Group> groups;                     ///< as the window has them
    std::vector<Tool::Choice> choices;
    std::string choices_of;
    TooltipPane<bui::TipView, bui::TipLine> tooltip{[this]() -> const bui::TipView& { return ui->global<bui::TipView>(); }, [this] { return ui->window().scale_factor(); }, [this] { return top; }};
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit BuildsWin(App& a) : app(a) {}
    ~BuildsWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<bui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    const bui::Drawn& drawn() const { return ui->global<bui::Drawn>(); }
    const bui::FaceSides& faces() const { return ui->global<bui::FaceSides>(); }
    /// The picture, or none yet: then it is asked for. @p points: how large the window draws it; 0 for a background.
    slint::Image image(uint32_t file, float points) {
        if (!file) return {};
        const int side = points > 0 ? drawn_side(ui, points) : Tool::kBackground;
        if (const auto it = images.find(castlemist::ui::sized_key(file, side)); it != images.end()) return it->second;
        tool->want(file, side);
        return {};
    }

    bui::BdCell cell(const Tool::Cell& from, float points) {
        bui::BdCell c{};
        c.name = ss(from.name);
        c.label = ss(from.label);
        c.icon = image(from.icon, points);
        c.empty = from.name.empty();
        c.can = from.thing.kind != Tool::Thing::Kind::None || (tool->changing() && from.place.kind != Tool::Place::Kind::None);
        c.on = from.on;
        c.picked = from.picked;
        c.blank = from.blank;
        return c;
    }
    std::shared_ptr<slint::VectorModel<bui::BdCell>> cells(const std::vector<Tool::Cell>& from, float points) {
        auto out = std::make_shared<slint::VectorModel<bui::BdCell>>();
        for (const Tool::Cell& c : from) out->push_back(cell(c, points));
        return out;
    }

    void show_professions() {
        auto out = std::make_shared<slint::VectorModel<bui::BdProfession>>();
        for (const Tool::Profession& from : tool->professions()) {
            bui::BdProfession p{};
            p.id = from.id;
            p.name = ss(from.name);
            p.icon = image(from.icon, drawn().get_profession());
            p.current = from.current;
            out->push_back(p);
        }
        ui->set_professions(out);
    }

    void show_build() {
        show_professions();
        ui->set_has_build(tool->build().has_value());
        ui->set_build_title(ss(tool->title()));
        ui->set_changing(tool->changing());
        ui->set_can_undo(tool->can_undo());
        ui->set_doubt(ss(tool->doubt()));
        auto lines = std::make_shared<slint::VectorModel<bui::BdLine>>();
        for (const Tool::SpecLine& from : tool->lines()) {
            bui::BdLine l{};
            l.spec = cell(from.spec, faces().get_spec());
            l.elite = from.elite;
            l.background = image(from.background, 0);
            l.minors = cells(from.minors, faces().get_minor());
            l.majors = cells(from.majors, faces().get_major());
            lines->push_back(l);
        }
        ui->set_lines(lines);
        groups = tool->groups();
        auto out = std::make_shared<slint::VectorModel<bui::BdGroup>>();
        float y = 0, row_h = 0;
        for (size_t i = 0; i < groups.size(); ++i) {
            const Tool::Group& from = groups[i];
            bui::BdGroup g{};
            g.title = ss(from.title);
            g.note = ss(from.note);
            g.cells = cells(from.cells, drawn().get_slot());
            g.cols = static_cast<int>(from.cols);
            g.left = i % 2 == 0;
            if (g.left) y += row_h, row_h = 0;
            g.y = y;
            g.height = kGroupHead + kCellRow * static_cast<float>((from.cells.size() + from.cols - 1) / from.cols) + kGroupGap;
            row_h = std::max(row_h, g.height);
            g.weapon = from.weapon;
            out->push_back(g);
        }
        ui->set_groups(out);
        ui->set_groups_h(y + row_h);
        show_choices();
    }

    void show_choices() {
        choices = tool->choices();
        const std::string title = tool->choices_title();
        auto out = std::make_shared<slint::VectorModel<bui::BdChoice>>();
        for (const Tool::Choice& from : choices) {
            bui::BdChoice c{};
            c.name = ss(from.name);
            c.note = ss(from.note);
            c.icon = image(from.icon, drawn().get_choice());
            c.has_icon = from.icon != 0;
            c.on = from.on;
            out->push_back(c);
        }
        ui->set_choices(out);
        ui->set_choices_title(ss(title));
        if (title != choices_of) ui->invoke_choices_to_top();
        choices_of = title;
    }

    void show_detail() {
        const Tool::About& d = tool->detail();
        ui->set_picked(d.thing.kind != Tool::Thing::Kind::None && !d.title.empty());
        ui->set_picked_title(ss(d.title));
        ui->set_picked_kind(ss(d.kind));
        ui->set_picked_text(ss(d.text));
        ui->set_picked_web(ss(d.web));
        ui->set_picked_icon(image(d.icon, drawn().get_picked()));
        ui->set_can_watch(d.can_watch);
        if (const auto at = tool->detail_object()) tooltip.show(this, d.thing.kind == Tool::Thing::Kind::Trait ? tooltip::kTrait : tooltip::kSkill, *at);
        else tooltip.hide(this);
        wiki.pick(d.wiki);
    }

    void changed(unsigned c) {
        if (!tool) return;
        if (c & Tool::Archive) images.clear();
        if (c & Tool::Build) show_build();
        if (c & Tool::Detail) show_detail();
        if (c & Tool::Field) {
            type_timer.stop();   // what was typed is taken by now
            ui->set_link_text(ss(tool->link()));
            ui->set_copied(false);
        }
        ui->set_wrong(ss(tool->wrong()));
        ui->set_empty_text(ss(tool->empty_text()));
        ui->set_status(ss(tool->status()));
        ui->set_busy(tool->busy());
    }

    void copy() {
        const std::string link = tool->link();
        if (link.empty() || !copy_text(top, std::wstring(link.begin(), link.end()))) return;   // a link is ASCII
        ui->set_copied(true);
        copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(false); });
    }

    void wire() {
        wiki.join(ui->global<bui::Wiki>());
        ui->on_link_edited([this](slint::SharedString) {
            type_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this] {
                if (tool) tool->type(str(ui->get_link_text()));
            });
        });
        ui->on_paste([this] {
            act([this](Tool& t) {
                t.paste(clipboard_text(top));
                ui->invoke_to_top();
            });
        });
        ui->on_example([this] {
            act([this](Tool& t) {
                t.example();
                ui->invoke_to_top();
            });
        });
        ui->on_copy_link([this] { act([this](Tool&) { copy(); }); });
        ui->on_profession_picked([this](int p) {
            act([this, p](Tool& t) {
                t.start_new(static_cast<uint8_t>(p));
                ui->invoke_to_top();
            });
        });
        ui->on_change_toggled([this] { act([](Tool& t) { t.change(!t.changing()); }); });
        ui->on_undo([this] { act([](Tool& t) { t.undo(); }); });
        ui->on_add_weapon([this] { act([](Tool& t) { t.pick_weapons(); }); });
        ui->on_spec_clicked([this](int line) {
            act([line](Tool& t) {
                if (const auto all = t.lines(); line >= 0 && static_cast<size_t>(line) < all.size()) t.click(all[static_cast<size_t>(line)].spec);
            });
        });
        ui->on_trait_clicked([this](int line, int at, bool minor) {
            act([line, at, minor](Tool& t) { t.click_trait(static_cast<size_t>(line), static_cast<size_t>(at), minor); });
        });
        ui->on_cell_clicked([this](int group, int at) {
            act([this, group, at](Tool& t) {
                if (static_cast<size_t>(group) >= groups.size() || static_cast<size_t>(at) >= groups[static_cast<size_t>(group)].cells.size()) return;
                const Tool::Cell c = groups[static_cast<size_t>(group)].cells[static_cast<size_t>(at)];
                t.click(c);
            });
        });
        ui->on_weapon_removed([this](int at) { act([at](Tool& t) { t.remove_weapon(at); }); });
        ui->on_choice_picked([this](int at) {
            act([this, at](Tool& t) {
                if (static_cast<size_t>(at) < choices.size()) t.choose(choices[static_cast<size_t>(at)].value);
            });
        });
        ui->on_watch([this] { act([](Tool& t) { t.watch(); }); });
        ui->global<bui::Theme>().on_rescaled([this] { act([this](Tool&) { show_build(), show_detail(), tooltip.rescaled(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_builds_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_builds_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open(const std::string& link) {
        wire();
        Tool::Host host = Tool::app_host();
        host.watch = [](uint32_t skill) {
            open_skill_preview_window();
            if (cm::SkillTool* preview = skill_preview_tool()) preview->pick_skill(skill);
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_picture = [this](uint32_t file, int side, const Tool::Picture& p) {
            images[castlemist::ui::sized_key(file, side)] = to_image(p);
            // Several come at once: one new look for all of them.
            if (!picture_timer.running())
                picture_timer.start(slint::TimerMode::SingleShot, milliseconds(30), [this] {
                    show_build();
                    show_detail();
                });
        };
        colours();
        if (!link.empty()) tool->paste(link);
        changed(~0u);
        ui->show();
        tool->start();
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
            if (g_place) place_builds_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &type_timer, &copied_timer, &picture_timer}) t->stop();
        tooltip.shutdown();
        wiki.leave();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<BuildsWin> g_builds;

void open_with(const std::string& link) {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_builds) {
        g_builds = std::make_unique<BuildsWin>(*g_app_shell);
        if (g_place) place_builds_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_builds->open(link);
        return;
    }
    if (g_builds->top) raise_tool_window(g_builds->top);
    if (link.empty()) return;
    g_builds->tool->paste(link);
    g_builds->ui->invoke_to_top();
}

} // namespace

void install_builds_window(App& app) { g_app_shell = &app; }
void open_builds_window() { open_with({}); }

bool take_build_link(const std::string& text) {
    if (!castlemist::build::is_build_link(text)) return false;
    slint::invoke_from_event_loop([text] { open_with(text); });
    return true;
}

void close_builds_window() {
    if (!g_builds) return;
    const std::unique_ptr<BuildsWin> gone = std::move(g_builds);
    gone->close();
}

HWND builds_top() { return g_builds ? g_builds->top : nullptr; }
cm::BuildTool* build_tool() { return g_builds ? g_builds->tool.get() : nullptr; }
size_t builds_pictures() {
    return g_builds ? static_cast<size_t>(std::ranges::count_if(g_builds->images, [](const auto& i) { return i.second.size().width > 0; })) : 0;
}

bool builds_reading() { return g_builds && g_builds->ui->global<bui::TipView>().get_state() == static_cast<int>(cm::TooltipCard::State::Loading); }

void place_builds_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_builds) return;
    g_builds->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_builds->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void scroll_builds(float y) {
    if (g_builds) g_builds->ui->invoke_scroll_to(y);
}

} // namespace castlemist::shell
