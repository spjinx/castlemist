/// @file
/// @brief The window of Tools > All chat links (tool_windows.h): ui/chat_links.slint over the
///        model of castlemist/ui/shell_chat_links.h.

#include "tool_windows.h"

#include "drawn_side.h"
#include "shell_app.h"
#include "shell_content_tree.h"
#include "shell_tools.h"
#include "shell_win32.h"
#include "shown_text.h"
#include "star_join.h"
#include "wiki_hook.h"
#include "tooltip_card.h"

#include "chat_links.h"  // generated from ui/chat_links.slint, in namespace cmchatlinks

#include "castlemist/format/chat_link.h"
#include "castlemist/ui/frame_pacer.h"
#include "castlemist/ui/shell_chat_links.h"

#include <chrono>
#include <cstring>
#include <memory>
#include <optional>

namespace castlemist::shell {
namespace {

namespace cui = cmchatlinks;
using std::chrono::milliseconds;
using Tool = cm::ChatLinkTool;

slint::SharedString ss(std::string_view s) { return castlemist::shell::shown_text(s); }
std::string str(const slint::SharedString& s) { return std::string(std::string_view(s)); }

slint::Image to_image(int w, int h, const std::vector<uint8_t>& px) {
    const size_t bytes = w > 0 && h > 0 ? static_cast<size_t>(w) * static_cast<size_t>(h) * 4 : 0;
    if (!bytes || px.size() < bytes) return {};
    slint::SharedPixelBuffer<slint::Rgba8Pixel> buf(static_cast<uint32_t>(w), static_cast<uint32_t>(h));
    std::memcpy(buf.begin(), px.data(), bytes);
    return slint::Image(buf);
}

// While a row has no picture, by kind (Segoe Fluent Icons): a shop, a bolt, a list, a palette,
// a star, a pin, a tag, a person.
constexpr const char* kGlyphs[castlemist::chat::kLinkKinds] = {"\xEE\x9C\x99", "\xEE\xA5\x85", "\xEE\xA3\xBD", "\xEE\x9E\x90",
                                                               "\xEE\x9C\xB4", "\xEE\x9C\x87", "\xEE\xA3\xAC", "\xEE\x9D\xBB"};
// The badge's colour by mark (Theme.cat-color): green, sky, amber, neutral, rose.
constexpr int kTones[castlemist::chat::kLinkMarks] = {4, 7, 3, 0, 5};

const char* mark_name(int mark) { return castlemist::chat::link_mark_name(static_cast<castlemist::chat::LinkMark>(mark)); }

// The rows, made when Slint asks for them: it asks only for those on show.
class LinkRows : public slint::Model<cui::ClLink> {
public:
    std::function<size_t()> count;
    std::function<cui::ClLink(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<cui::ClLink> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
    void changed(size_t i) {
        if (i < row_count()) this->notify_row_changed(i);
    }
};

// The lines of a link without a list, made the same way.
class PartRows : public slint::Model<cui::ClPart> {
public:
    std::function<size_t()> count;
    std::function<cui::ClPart(size_t)> make;
    size_t row_count() const override { return count ? count() : 0; }
    std::optional<cui::ClPart> row_data(size_t i) const override {
        if (!make || i >= row_count()) return std::nullopt;
        return make(i);
    }
    void reset() { this->notify_reset(); }
};

std::optional<RECT> g_place;   // where the tour wants it: left, top, width, height

struct ChatLinksWin {
    App& app;
    slint::ComponentHandle<cui::ChatLinksWindow> ui = cui::ChatLinksWindow::create();
    WikiHook<cui::Wiki> wiki;
    StarJoin<cui::Star> star;
    std::shared_ptr<LinkRows> rows = std::make_shared<LinkRows>();
    std::shared_ptr<PartRows> parts = std::make_shared<PartRows>();
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    slint::Timer open_timer, theme_timer, search_timer, build_timer, copied_timer;
    cm::Palette palette{};
    HWND top = nullptr;
    castlemist::ui::char_editor::RecentCache<slint::Image> images{512};   ///< by Tool::Row::key
    TooltipPane<cui::TipView, cui::TipLine> tooltip{[this]() -> const cui::TipView& { return ui->global<cui::TipView>(); }, [this] { return ui->window().scale_factor(); }, [this] { return top; }};
    std::unique_ptr<Tool> tool;   // last: it calls into the rest

    explicit ChatLinksWin(App& a) : app(a) {}
    ~ChatLinksWin() { *alive = false; }

    // Runs @p fn on the tool on the next turn of the event loop, never inside a Slint callback.
    void act(std::function<void(Tool&)> fn) {
        slint::invoke_from_event_loop([this, weak = std::weak_ptr<bool>(alive), fn = std::move(fn)] {
            if (weak.lock() && tool) fn(*tool);
        });
    }

    void colours() {
        palette = cm::palette();
        apply_theme(ui->global<cui::Theme>(), palette, icon_font_family());
        if (top) cm::apply_titlebar(top);
    }

    cui::ClLink make(size_t i) {
        const Tool::Row t = tool->row(i);
        cui::ClLink r{};
        r.name = ss(t.name);
        r.kind = ss(castlemist::chat::link_kinds()[static_cast<size_t>(t.kind)].name);
        r.glyph = ss(kGlyphs[t.kind]);
        r.about = ss(t.about);
        r.id = ss(t.id);
        r.link = ss(t.link);
        r.users = ss(t.users);
        r.mark = ss(mark_name(t.mark));
        r.tone = kTones[t.mark];
        if (const slint::Image* there = images.find(t.key)) {
            r.icon = *there;
            r.has_icon = true;
        } else if (const Tool::Icon* icon = tool->icon(i, drawn_side(ui, ui->global<cui::Drawn>().get_icon())); icon && !icon->rgba.empty()) {
            r.icon = to_image(icon->width, icon->height, icon->rgba);
            r.has_icon = true;
            images.put(t.key, r.icon);
        }
        return r;
    }

    cui::ClPart make_part(size_t i) {
        const Tool::Icon* icon = tool->part_icon(i, drawn_side(ui, ui->global<cui::Drawn>().get_icon()));   // before part(): it gives the picture its key
        const Tool::Part t = tool->part(i);
        cui::ClPart r{};
        r.label = ss(t.label);
        r.value = ss(t.value);
        r.empty = t.empty;
        r.hidden = t.hidden;
        r.can_change = t.can_change;
        r.depth = t.depth;
        if (const slint::Image* there = t.key ? images.find(t.key) : nullptr) {
            r.icon = *there;
            r.has_icon = true;
        } else if (icon && !icon->rgba.empty()) {
            r.icon = to_image(icon->width, icon->height, icon->rgba);
            r.has_icon = true;
            images.put(t.key, r.icon);
        }
        auto dyes = std::make_shared<slint::VectorModel<cui::ClDye>>();
        std::string names;
        for (const Tool::Part::Dye& d : t.dyes) {
            cui::ClDye m{};
            m.name = ss(d.name);
            m.known = d.rgb.has_value();
            m.colour = slint::Color::from_argb_encoded(0xff000000u | d.rgb.value_or(0));
            dyes->push_back(m);
            names += (names.empty() ? "" : ", ") + d.name;
        }
        r.dyes = dyes;
        r.dye_names = ss(names);
        return r;
    }

    void show_top() {
        auto kinds = std::make_shared<slint::VectorModel<cui::ClKind>>();
        for (const Tool::Kind& k : tool->kinds()) {
            cui::ClKind m{};
            m.kind = k.kind;
            m.label = ss(k.label);
            m.count = ss(cm::format_count(k.count));
            kinds->push_back(m);
        }
        ui->set_kinds(kinds);
        auto marks = std::make_shared<slint::VectorModel<cui::ClMark>>();
        for (const Tool::Mark& k : tool->marks()) {
            cui::ClMark m{};
            m.mark = k.mark;
            m.label = ss(k.label);
            m.count = ss(cm::format_count(k.count));
            marks->push_back(m);
        }
        ui->set_marks(marks);
    }

    void show_picked() {
        const Tool::Picked& p = tool->picked();
        ui->set_picked_title(ss(p.title));
        ui->set_picked_line(ss(p.line));
        ui->set_picked_about(ss(p.about));
        ui->set_picked_mark(ss(mark_name(p.mark)));
        ui->set_picked_tone(kTones[p.mark]);
        ui->set_picked_meaning(ss(p.meaning));
        ui->set_picked_used_by(ss(p.used_by));
        ui->set_picked_link(ss(p.link));
        ui->set_picked_parts(ss(p.parts));
        ui->set_picked_wrong(ss(p.wrong));
        ui->set_picked_notes(ss(p.notes));
        ui->set_other(p.other);
        const Tool::Edit e = tool->edit();
        ui->set_part_at(tool->picked_part());
        ui->set_edit_label(ss(e.label));
        ui->set_edit_hint(ss(e.hint));
        ui->set_edit_dyes(e.dyes);
        ui->set_edit_can_hide(e.can_hide);
        ui->set_edit_shown(e.shown);
        ui->set_picked_item(p.item);
        ui->set_can_model(p.can_model);
        ui->set_can_picture(p.can_picture);
        ui->set_can_map(p.can_map);
        ui->set_can_look(p.can_look);
        const auto& drawn = ui->global<cui::Drawn>();
        ui->set_picture(p.state == Tool::PictureState::Ready ? fitted_image(ui, drawn.get_preview_w(), drawn.get_preview_h(), p.picture.w, p.picture.h, p.picture.px) : slint::Image());
        ui->set_picture_state(static_cast<int>(p.state));
        ui->set_link_at(tool->picked_row());
        ui->set_picked(p.any);
        if (const auto o = tool->picked_object()) tooltip.show(this, o->type, o->id);
        else tooltip.hide(this);
        wiki.pick(p.wiki);
        star.refresh();
    }

    void changed(unsigned c) {
        if (c & Tool::Top) {
            ui->set_kind(tool->kind());
            ui->set_mark(tool->mark());
            ui->set_column(static_cast<int>(tool->column()));
            ui->set_ascending(tool->ascending());
        }
        if (c & Tool::Rows) {
            if (tool->row_count() == 0) images = decltype(images){images.limit()};   // perhaps of another archive
            rows->reset();
            show_top();
        }
        if (c & Tool::Parts) parts->reset();
        if (c & (Tool::Rows | Tool::Detail | Tool::Parts)) show_picked();
        if (c & Tool::Typed) {
            search_timer.stop();   // what was typed is taken by now
            ui->set_search_text(ss(tool->typed()));
        }
        if ((c & Tool::Reveal) && tool->picked_row() >= 0) ui->invoke_reveal(tool->picked_row());
        if (c & Tool::Boxes) {
            const Tool::Build& b = tool->build();
            build_timer.stop();   // what was typed was for the link before
            ui->set_quantity(ss(b.quantity));
            ui->set_skin(ss(b.skin));
            ui->set_upgrade1(ss(b.upgrade1));
            ui->set_upgrade2(ss(b.upgrade2));
            ui->set_edit_text("");
            ui->set_edit_dye_names(ss(tool->edit().dye_names));
            ui->set_copied(false);
        }
        if (c & (Tool::Rows | Tool::Status)) {
            ui->set_empty_text(ss(tool->empty_text()));
            ui->set_status(ss(tool->status()));
            ui->set_progress(tool->progress());
            ui->set_busy(tool->busy());
        }
    }

    void take_build() {
        build_timer.stop();
        if (tool) tool->set_build({str(ui->get_quantity()), str(ui->get_skin()), str(ui->get_upgrade1()), str(ui->get_upgrade2())});
    }

    void copy() {
        take_build();   // what was just typed counts
        const std::string& link = tool->picked().link;
        if (link.empty() || !copy_text(top, std::wstring(link.begin(), link.end()))) return;   // a link is ASCII
        ui->set_copied(true);
        copied_timer.start(slint::TimerMode::SingleShot, milliseconds(1500), [this] { ui->set_copied(false); });
    }

    void wire() {
        wiki.join(ui->global<cui::Wiki>());
        star.join(ui->global<cui::Star>(), [this] { return tool ? tool->picked_thing() : std::nullopt; },
                  [this](const std::string& words) { ui->set_status(ss(words)); });
        rows->count = [this] { return tool ? tool->row_count() : size_t(0); };
        rows->make = [this](size_t i) { return make(i); };
        ui->set_links(rows);
        parts->count = [this] { return tool ? tool->part_count() : size_t(0); };
        parts->make = [this](size_t i) { return make_part(i); };
        ui->set_parts(parts);
        auto starts = std::make_shared<slint::VectorModel<slint::SharedString>>();
        for (const std::string& s : Tool::starts()) starts->push_back(ss(s));
        ui->set_starts(starts);
        ui->on_start_picked([this](int start) { act([start](Tool& t) { t.start_link(static_cast<size_t>(start)); }); });
        ui->on_part_picked([this](int part) { act([part](Tool& t) { t.pick_part(part); }); });
        ui->on_part_changed([this] { act([this](Tool& t) { t.change_all(str(ui->get_edit_text()), str(ui->get_edit_dye_names())); }); });
        ui->on_part_shown([this](bool shown) { act([shown](Tool& t) { t.show_part(shown); }); });
        ui->on_kind_picked([this](int kind) {
            act([this, kind](Tool& t) {
                t.pick_kind(kind);
                ui->invoke_to_top();
            });
        });
        ui->on_mark_picked([this](int mark) {
            act([this, mark](Tool& t) {
                t.pick_mark(mark);
                ui->invoke_to_top();
            });
        });
        ui->on_sorted([this](int column) {
            act([this, column](Tool& t) {
                t.sort_by(static_cast<cm::LinkColumn>(column));
                ui->invoke_to_top();
            });
        });
        // Not on every key: a search looks at every link.
        ui->on_search_edited([this](slint::SharedString text) {
            search_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this, text] {
                if (!tool) return;
                take_build_link(str(text));   // the Builds window shows it, its lines are here
                tool->search(str(text));
                ui->invoke_to_top();
            });
        });
        ui->on_link_picked([this](int row) { act([row](Tool& t) { t.pick(row); }); });
        ui->on_link_copied([this](int row) {
            act([this, row](Tool& t) {
                if (row != t.picked_row()) t.pick(row);
                copy();
            });
        });
        ui->on_build_edited([this] { build_timer.start(slint::TimerMode::SingleShot, milliseconds(200), [this] { take_build(); }); });
        ui->on_copy_link([this] { act([this](Tool&) { copy(); }); });
        ui->on_show_model([this] { act([](Tool& t) { t.open_model(); }); });
        ui->on_show_picture([this] { act([](Tool& t) { t.open_picture(); }); });
        ui->on_show_object([this] { act([](Tool& t) { t.open_object(); }); });
        ui->on_show_map([this] { act([](Tool& t) { t.open_map(); }); });
        ui->on_show_look([this] { act([](Tool& t) { t.open_look(); }); });
        ui->global<cui::Theme>().on_rescaled([this] { act([this](Tool&) { images = decltype(images){images.limit()}, rows->reset(), parts->reset(), show_picked(), tooltip.rescaled(); }); });
        ui->on_close_window([] { slint::invoke_from_event_loop([] { close_chat_links_window(); }); });
        ui->window().on_close_requested([] {
            slint::invoke_from_event_loop([] { close_chat_links_window(); });
            return slint::CloseRequestResponse::KeepWindowShown;
        });
    }

    void open() {
        wire();
        Tool::Host host = Tool::app_host();
        host.file_kind = [this](uint32_t file) {
            const uint32_t base = cm::base_of_file_id(file);
            if (!base || !app.cat) return Tool::FileKind::None;
            const auto row = app.cat->row_of_base.find(base);
            if (row == app.cat->row_of_base.end()) return Tool::FileKind::None;
            const auto kind = app.cat->kind_of_row(row->second);
            if (cm::is_mesh_kind(kind)) return Tool::FileKind::Model;
            return cm::kind_def(kind).tone == cm::kTextures ? Tool::FileKind::Picture : Tool::FileKind::Other;
        };
        host.open_object = [this](const castlemist::cschema::ContentObjectId& id) {
            if (app.content_tree) app.content_tree->show_object(id);
        };
        tool = std::make_unique<Tool>(std::move(host));
        tool->on_change = [this](unsigned c) { changed(c); };
        tool->on_row = [this](size_t row) { rows->changed(row); };
        colours();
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
            if (g_place) place_chat_links_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        });
        // View > Theme changes the palette under the open window.
        theme_timer.start(slint::TimerMode::Repeated, milliseconds(500), [this] {
            if (!same_palette(cm::palette(), palette)) colours();
        });
    }

    void close() {
        *alive = false;
        for (slint::Timer* t : {&open_timer, &theme_timer, &search_timer, &build_timer, &copied_timer}) t->stop();
        tooltip.shutdown();
        tool.reset();
        ui->hide();
    }
};

App* g_app_shell = nullptr;
std::unique_ptr<ChatLinksWin> g_links;

} // namespace

void install_chat_links_window(App& app) { g_app_shell = &app; }

void open_chat_links_window() {
    if (!g_app_shell || g_app_shell->quitting) return;
    if (!g_links) {
        g_links = std::make_unique<ChatLinksWin>(*g_app_shell);
        if (g_place) place_chat_links_window(g_place->left, g_place->top, g_place->right, g_place->bottom);
        g_links->open();
    } else if (g_links->top) {
        raise_tool_window(g_links->top);
    }
}

void show_skill_link(uint32_t skill) {
    open_chat_links_window();
    cm::ChatLinkTool* tool = chat_links_tool();
    if (!tool) return;
    const std::string link = castlemist::chat::encode_id(castlemist::chat::kSkillLink, skill);
    chat_links_search_box(link);
    tool->search(link);
}

void close_chat_links_window() {
    if (!g_links) return;
    g_links->close();
    g_links.reset();
}

HWND chat_links_top() { return g_links ? g_links->top : nullptr; }
cm::ChatLinkTool* chat_links_tool() { return g_links ? g_links->tool.get() : nullptr; }

void place_chat_links_window(int x, int y, int w, int h) {
    g_place = RECT{x, y, w, h};
    if (!g_links) return;
    g_links->ui->window().set_position(slint::PhysicalPosition({x, y}));
    g_links->ui->window().set_size(slint::PhysicalSize({static_cast<uint32_t>(w), static_cast<uint32_t>(h)}));
}

void scroll_chat_links(size_t row) {
    if (g_links) g_links->ui->set_list_y(-26.0f * static_cast<float>(row));
}

void chat_links_search_box(const std::string& text) {
    if (g_links) g_links->ui->set_search_text(ss(text));
}

} // namespace castlemist::shell
