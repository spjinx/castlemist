/// @file
/// @brief The hotbar's list, the arrow keys over the start page's cards, and the menus, the
///        hotbar and the start page (src/shell/ui/windows.slint) drawn headless.

#include "test_framework.h"

#include "castlemist/ui/hotbar.h"
#include "shell_ui/headless.h"
#include "windows_card.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

using namespace castlemist::test::headless;
namespace shell = castlemist::ui::shell;
namespace keys = slint::platform::key_codes;

namespace {

using List = std::vector<std::string>;

struct Kept {
    std::string text;
    bool shown = true;
    int writes = 0;
    List unknown;
    shell::HotbarHost host() {
        return {[this] { return text; }, [this](const std::string& s) { text = s, ++writes; }, [this] { return shown; },
                [this](bool on) { shown = on, ++writes; },
                [this](std::string_view id) { return std::find(unknown.begin(), unknown.end(), id) == unknown.end(); }};
    }
};

std::string joined(const List& v) {
    std::string s;
    for (const auto& x : v) s += (s.empty() ? "" : " ") + x;
    return s;
}

} // namespace

// --------------------------------------------------------------- the list --

CM_TEST(shell_hotbar, starts_with_four_and_keeps_changes) {
    Kept k;
    {
        shell::Hotbar b(k.host());
        CHECK(b.items() == shell::Hotbar::first_items());
        CHECK_EQ(b.items().size(), 4u);
        CHECK(b.shown());
        CHECK_EQ(k.writes, 0);   // looking saves nothing
        CHECK(b.add("a"));
        CHECK(!b.add("a"));      // once only
        CHECK(!b.add(""));
        for (const std::string& id : shell::Hotbar::first_items()) CHECK(b.remove(id));
        CHECK(!b.remove("tools.favorites"));
        CHECK(b.add("b") && b.add("c"));
        CHECK_EQ(joined(b.items()), std::string("a b c"));
        CHECK(b.move(0, 2));
        CHECK_EQ(joined(b.items()), std::string("b c a"));
        CHECK(b.move(2, 1));
        CHECK_EQ(joined(b.items()), std::string("b a c"));
        for (const auto [from, to] : {std::pair{0, 0}, {-1, 1}, {0, 3}, {3, 0}, {0, -1}}) CHECK(!b.move(from, to));
        b.show(false);
    }
    shell::Hotbar again(k.host());
    CHECK_EQ(joined(again.items()), std::string("b a c"));
    CHECK(!again.shown());
}

CM_TEST(shell_hotbar, an_emptied_bar_stays_empty) {
    Kept k;
    shell::Hotbar b(k.host());
    for (const std::string& id : shell::Hotbar::first_items()) b.remove(id);
    CHECK(!k.text.empty());
    CHECK(shell::Hotbar(k.host()).items().empty());
}

CM_TEST(shell_hotbar, a_window_of_another_version_is_kept_but_not_shown) {
    Kept k;
    k.text = "a later.one b  a";
    k.unknown = {"later.one"};
    shell::Hotbar b(k.host());
    CHECK_EQ(joined(b.items()), std::string("a b"));
    CHECK(!b.add("later.one"));
    CHECK(b.move(1, 0));
    CHECK_EQ(joined(b.items()), std::string("b a"));
    CHECK_EQ(k.text, std::string("b a later.one"));
    k.unknown.clear();
    CHECK_EQ(shell::Hotbar(k.host()).items().size(), 3u);
}

CM_TEST(shell_hotbar, without_a_host_nothing_is_kept) {
    shell::Hotbar b(shell::HotbarHost{});
    CHECK_EQ(b.items().size(), 4u);
    b.show(false);
    CHECK(b.remove("tools.favorites"));
    CHECK_EQ(shell::Hotbar(shell::HotbarHost{}).items().size(), 4u);
}

CM_TEST(shell_start_page, arrows_go_from_card_to_card) {
    using K = shell::GridKey;
    // 0 1 2 / 3 4   then   5   then   6 7 8 / 9
    const std::vector<int> sizes = {5, 1, 4};
    const auto go = [&](int at, K k, int cols = 3) { return shell::grid_step(sizes, at, k, cols); };
    CHECK_EQ(go(0, K::Left), 0);
    CHECK_EQ(go(4, K::Right), 5);
    CHECK_EQ(go(9, K::Right), 9);
    CHECK_EQ(go(1, K::Down), 4);
    CHECK_EQ(go(2, K::Down), 4);    // the last of a shorter row
    CHECK_EQ(go(4, K::Down), 5);
    CHECK_EQ(go(5, K::Down), 6);
    CHECK_EQ(go(8, K::Down), 9);
    CHECK_EQ(go(9, K::Down), 9);
    CHECK_EQ(go(9, K::Up), 6);
    CHECK_EQ(go(7, K::Up), 5);
    CHECK_EQ(go(5, K::Up), 3);
    CHECK_EQ(go(3, K::Up), 0);
    CHECK_EQ(go(1, K::Up), -1);     // to the search field
    CHECK_EQ(go(7, K::First), 0);
    CHECK_EQ(go(0, K::Last), 9);
    CHECK_EQ(go(3, K::Down, 0), 4); // a window with no width yet
    CHECK_EQ(shell::grid_step({}, 0, K::Down, 3), -1);
    CHECK_EQ(shell::grid_step({2, 0, 3}, 1, K::Down, 2), 3);
    CHECK_EQ(shell::grid_step({2, 0, 3}, 2, K::Up, 2), 0);
    // Every way down ends at the last row and every way up at the search field.
    for (int cols = 1; cols < 8; ++cols)
        for (int start = 0; start < 10; ++start) {
            int at = start, n = 0;
            while (at >= 0 && n++ < 20) at = go(at, K::Up, cols);
            CHECK_EQ(at, -1);
        }
}

// ------------------------------------------------------------- the picture --

namespace {

using cmwindows::WindowGroup;
using cmwindows::WindowItem;
using Items = slint::VectorModel<WindowItem>;

const List kIds = {"a", "b", "c", "d", "e", "f"};

struct Bench {
    slint::ComponentHandle<cmwindows::WindowsWindow> ui;
    Kept kept;
    shell::Hotbar bar;
    std::string log;    // what was asked for
    std::shared_ptr<Items> on_bar = std::make_shared<Items>(), picker = std::make_shared<Items>();
    std::vector<std::shared_ptr<Items>> cards;

    Bench() : ui((use_platform(), cmwindows::WindowsWindow::create())), bar((kept.text = "a b c", kept.host())) {
        const auto& g = global();
        g.set_bar(on_bar);
        g.set_picker(picker);
        std::vector<WindowGroup> groups;
        int at = 0;
        for (const List& ids : {List{"a", "b", "c", "d"}, List{"e", "f"}}) {
            cards.push_back(std::make_shared<Items>());
            for (const std::string& id : ids) {
                cards.back()->push_back(item(id));
                WindowItem it = *cards.back()->row_data(cards.back()->row_count() - 1);
                it.at = at++;
                cards.back()->set_row_data(cards.back()->row_count() - 1, it);
            }
            WindowGroup group{};
            group.name = slint::SharedString("Group " + std::to_string(cards.size()));
            group.items = cards.back();
            groups.push_back(group);
        }
        g.set_groups(std::make_shared<slint::VectorModel<WindowGroup>>(groups));
        fill();
        g.on_open([this](slint::SharedString id) { say("open " + std::string(id)); });
        g.on_run([this](slint::SharedString id) { say("run " + std::string(id)); });
        g.on_enter([this] { say("enter " + std::to_string(global().get_current())); });
        g.on_pin([this](slint::SharedString id, bool on) {
            say((on ? "pin " : "unpin ") + std::string(id));
            on ? bar.add(id) : bar.remove(id);
            fill();
        });
        g.on_bar_move([this](int from, int to) {
            say("move " + std::to_string(from) + " " + std::to_string(to));
            bar.move(from, to);
            fill();
        });
        g.on_bar_menu([this](int i, float, float) { say("menu of " + std::to_string(i)); });
        g.on_pick_asked([this] { say("pick"); });
        g.on_step([](int at, int key, int cols) { return shell::grid_step({4, 2}, at, static_cast<shell::GridKey>(key), cols); });
        ui->on_menu([this](int i) { say("menu " + std::to_string(i)); });
        ui->show();
    }
    const cmwindows::Windows& global() { return ui->global<cmwindows::Windows>(); }
    void say(const std::string& s) { log += (log.empty() ? "" : ", ") + s; }
    std::string said() { return std::exchange(log, {}); }

    WindowItem item(const std::string& id) {
        WindowItem it{};
        it.id = slint::SharedString(id);
        it.name = slint::SharedString("Window " + id);
        it.line = "What it is for, in one plain line of words";
        it.icon = "\uE734";
        it.subject = "Group";
        it.needs = id != "a";
        it.pinned = bar.has(id);
        return it;
    }
    void fill() {
        std::vector<WindowItem> on, off;
        for (const std::string& id : bar.items()) on.push_back(item(id));
        for (const std::string& id : kIds)
            if (!bar.has(id)) off.push_back(item(id));
        on_bar->set_vector(on);
        picker->set_vector(off);
        for (const auto& group : cards)
            for (size_t i = 0; i < group->row_count(); ++i) {
                WindowItem it = *group->row_data(i);
                it.pinned = bar.has(std::string_view(it.id));
                group->set_row_data(i, it);
            }
    }

    Drawing draw(const char* name, int w = 900, int h = 480, float scale = 1) {
        draw_window(ui->window(), w, h, scale, "windows-warm-up");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));   // the fades
        return draw_window(ui->window(), w, h, scale, name);
    }
    std::string press(const slint::SharedString& key, bool ctrl = false) {
        if (ctrl) ui->window().dispatch_key_press_event(keys::Control);
        ui->window().dispatch_key_press_event(key);
        ui->window().dispatch_key_release_event(key);
        if (ctrl) ui->window().dispatch_key_release_event(keys::Control);
        slint::platform::update_timers_and_animations();
        draw_window(ui->window(), 900, 480, 1, "windows-key");   // changed callbacks run with a frame
        return said();
    }
    void down(float x, float y) {
        const slint::LogicalPosition at({x, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
    }
    void move(float x, float y) {
        ui->window().dispatch_pointer_move_event(slint::LogicalPosition({x, y}));
        draw_window(ui->window(), 900, 480, 1, "windows-drag");
    }
    void up(float x, float y, slint::PointerEventButton b = slint::PointerEventButton::Left) {
        ui->window().dispatch_pointer_release_event(slint::LogicalPosition({x, y}), b);
    }
    std::string click(float x, float y) {
        down(x, y), up(x, y);
        return said();
    }
    /// What clicks along y ask for, each once, from the left.
    std::string along(float y, float x0 = 2, float x1 = 890) {
        std::string out, last;
        for (float x = x0; x < x1; x += 5) {
            const std::string s = click(x, y);
            if (global().get_picker_open()) global().set_picker_open(false);
            if (s.empty() || s == last) continue;
            out += (out.empty() ? "" : ", ") + s;
            last = s;
        }
        return out;
    }
    /// The middle of the hotbar's window @p id.
    float bar_x(const std::string& id) {
        float from = -1, to = -1;
        for (float x = 60; x < 890; x += 3)
            if (click(x, 47) == "open " + id) from = from < 0 ? x : from, to = x;
        return (from + to) / 2;
    }
};

bool same(slint::Rgb8Pixel a, slint::Rgb8Pixel b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

} // namespace

CM_TEST(shell_ui_windows, eight_menus_or_one_button) {
    Bench b;
    b.draw("windows-menus");
    CHECK(b.ui->get_menus_w() > 300 && b.ui->get_menus_w() < 700);
    CHECK_EQ(b.along(14), std::string("menu 0, menu 1, menu 2, menu 3, menu 4, menu 5, menu 6, menu 7"));
    b.ui->invoke_focus_menus();
    CHECK_EQ(b.press(keys::Return), std::string("menu 0"));
    b.press(keys::RightArrow), b.press(keys::RightArrow);
    CHECK_EQ(b.press(keys::DownArrow), std::string("menu 2"));
    b.press(keys::LeftArrow), b.press(keys::LeftArrow), b.press(keys::LeftArrow);
    CHECK_EQ(b.press(" "), std::string("menu 7"));
    b.ui->set_folded(true);
    b.draw("windows-menus-folded", 560);
    CHECK(b.ui->get_menus_w() < 100);
    CHECK_EQ(b.along(14), std::string("menu -1"));
    CHECK_EQ(b.press(keys::Return), std::string("menu -1"));
}

CM_TEST(shell_ui_windows, the_hotbar_opens_adds_and_goes_away) {
    Bench b;
    b.draw("windows-bar");
    CHECK_EQ(b.along(47), std::string("open a, open b, open c, pick"));
    b.global().set_bar_on(false);
    b.draw("windows-no-bar");
    CHECK_EQ(b.ui->get_bar_h(), 0.f);
    CHECK(b.along(47).find("pick") == std::string::npos);
}

CM_TEST(shell_ui_windows, the_hotbar_by_keyboard) {
    Bench b;
    b.draw("windows-bar-keys");
    b.ui->invoke_focus_bar();
    CHECK_EQ(b.press(keys::Return), std::string("open a"));
    b.press(keys::RightArrow);
    CHECK_EQ(b.press(" "), std::string("open b"));
    CHECK_EQ(b.press(keys::RightArrow, true), std::string("move 1 2"));
    CHECK_EQ(b.press(keys::Return), std::string("open b"));    // the keys went with it
    CHECK_EQ(b.press(keys::RightArrow, true), std::string());  // the end
    CHECK_EQ(b.press(keys::LeftArrow, true), std::string("move 2 1"));
    CHECK_EQ(b.press(keys::Menu), std::string("menu of 1"));
    CHECK_EQ(b.press(keys::Delete), std::string("unpin b"));
    CHECK_EQ(joined(b.bar.items()), std::string("a c"));
    b.press(keys::End);
    CHECK_EQ(b.press(keys::Return), std::string("pick"));
    CHECK(b.global().get_picker_open());
}

CM_TEST(shell_ui_windows, a_drag_sorts_and_opens_nothing) {
    Bench b;
    b.draw("windows-bar-drag");
    const float a = b.bar_x("a"), c = b.bar_x("c");
    CHECK(a > 0 && c > a + 100);
    b.said();
    b.down(a, 47);
    b.move(a + 3, 47);
    b.up(a + 3, 47);
    CHECK_EQ(b.said(), std::string("open a"));   // a small shake is a click
    b.down(a, 47);
    for (float x = a; x < c; x += 10) b.move(x, 47);
    b.move(c, 47);
    b.up(c, 47);
    CHECK_EQ(b.said(), std::string("move 0 2"));
    CHECK_EQ(joined(b.bar.items()), std::string("b c a"));
    // Back where it came from: nothing.
    b.draw("windows-bar-dragged");
    b.down(a, 47), b.move(a + 40, 47), b.move(c, 47), b.move(a + 20, 47), b.up(a + 20, 47);
    CHECK_EQ(b.said(), std::string());
    // The right button asks for the menu.
    const slint::LogicalPosition at({c, 47});
    b.ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Right);
    b.up(c, 47, slint::PointerEventButton::Right);
    CHECK_EQ(b.said(), std::string("menu of 2"));
}

CM_TEST(shell_ui_windows, a_long_hotbar_scrolls_to_the_one_with_the_keys) {
    Bench b;
    for (const char* id : {"d", "e", "f"}) b.bar.add(id);
    b.fill();
    b.draw("windows-bar-long", 620);
    b.ui->invoke_focus_bar();
    const Drawing first = b.draw("windows-bar-long-start", 620);
    for (int i = 0; i < 5; ++i) {
        b.ui->window().dispatch_key_press_event(keys::RightArrow);
        b.ui->window().dispatch_key_release_event(keys::RightArrow);
        b.draw("windows-bar-long-step", 620);
    }
    const Drawing last = b.draw("windows-bar-long-end", 620);
    CHECK(difference(first, last).w() > 300);
    CHECK(b.along(47, 14, 510).find("open f") != std::string::npos);
    CHECK(b.along(47, 400, 615).find("pick") != std::string::npos);   // the "+" is always there
}

CM_TEST(shell_ui_windows, the_list_adds_a_window) {
    Bench b;
    b.global().set_picker_open(true);
    b.draw("windows-picker");
    CHECK_EQ(b.press(keys::Return), std::string("pin d"));
    CHECK(!b.global().get_picker_open());
    CHECK_EQ(joined(b.bar.items()), std::string("a b c d"));
    b.global().set_picker_open(true);
    b.draw("windows-picker-2");
    b.press(keys::DownArrow), b.press(keys::DownArrow);
    CHECK_EQ(b.press(keys::Return), std::string("pin f"));
    b.global().set_picker_open(true);
    b.draw("windows-picker-3");
    b.press(keys::Escape);
    CHECK(!b.global().get_picker_open());
}

CM_TEST(shell_ui_windows, cards_open_and_pin) {
    Bench b;
    b.draw("windows-page");
    // 900 wide: three cards in a row.
    const std::string row = b.along(196, 20, 880);
    for (const char* id : {"a", "b", "c"}) {
        CHECK(row.find(std::string("open ") + id) != std::string::npos);
        CHECK(row.find(std::string("pin ") + id) != std::string::npos);
    }
    CHECK(row.find("open d") == std::string::npos);
}

CM_TEST(shell_ui_windows, the_page_by_keyboard) {
    Bench b;
    b.global().set_page_focus(1);     // Help > All windows: the search field has the keys
    b.draw("windows-page-keys");
    CHECK_EQ(b.press(keys::Return), std::string());
    b.press(keys::DownArrow);
    CHECK_EQ(b.press(keys::Return), std::string("enter 0"));
    b.press(keys::RightArrow);
    CHECK_EQ(b.press(" "), std::string("unpin b"));
    CHECK_EQ(b.press(" "), std::string("pin b"));
    b.press(keys::DownArrow);         // the second row has one card
    CHECK_EQ(b.press(keys::Return), std::string("enter 3"));
    b.press(keys::End);
    CHECK_EQ(b.press(keys::Return), std::string("enter 5"));
    b.press(keys::Home), b.press(keys::UpArrow);
    b.press("x");                     // back in the search field
    CHECK(b.global().get_query() == slint::SharedString("x"));
    CHECK_EQ(b.press(keys::Return), std::string("enter 0"));
}

CM_TEST(shell_ui_windows, esc_leaves_a_page_over_a_file_only) {
    Bench b;
    b.global().set_page_asked(true);
    b.global().set_page_focus(1);
    b.draw("windows-page-asked");
    b.press(keys::Escape);
    CHECK(b.global().get_page_asked());
    b.ui->set_closable(true);
    b.draw("windows-page-closable");
    b.press("x");
    b.press(keys::Escape);            // first the search
    CHECK(b.global().get_page_asked() && b.global().get_query().empty());
    b.press(keys::Escape);
    CHECK(!b.global().get_page_asked());
}

CM_TEST(shell_ui_windows, without_a_game_file_the_page_says_what_to_do) {
    Bench b;
    const Drawing with = b.draw("windows-page-dat");
    b.global().set_archive(false);
    const Drawing without = b.draw("windows-page-no-dat");
    CHECK(difference(with, without).h() > 200);
    std::string asked;
    for (float y = 120; y < 200; y += 6) asked += b.along(y, 20, 400);
    CHECK(asked.find("run file.open") != std::string::npos);
    CHECK(asked.find("run tools.setup") != std::string::npos);
}

CM_TEST(shell_ui_windows, all_sizes_themes_and_the_own_accent) {
    Bench b;
    b.global().set_archive(false);
    const auto& theme = b.ui->global<cmwindows::Theme>();
    const auto rgb = [](int r, int g, int bl) { return slint::Color::from_rgb_uint8(static_cast<uint8_t>(r), static_cast<uint8_t>(g), static_cast<uint8_t>(bl)); };
    for (const char* look : {"dark", "light", "accent"}) {
        const bool light = std::string(look) == "light";
        if (light) {
            theme.set_dark(false);
            theme.set_bg(rgb(0xf5, 0xf6, 0xf8)), theme.set_panel(rgb(255, 255, 255)), theme.set_raised(rgb(255, 255, 255));
            theme.set_hairline(rgb(0xd8, 0xdc, 0xe4)), theme.set_text(rgb(0x1c, 0x1f, 0x26)), theme.set_muted(rgb(0x5a, 0x62, 0x75));
        }
        const auto drawn = [&](int w, int h, float scale) { return b.draw((std::string("windows-") + look).c_str(), w, h, scale); };
        const Drawing d = drawn(900, 480, 1);
        for (const auto [w, h, scale] : {std::tuple{420, 420, 1.f}, {700, 420, 1.5f}, {900, 480, 2.f}, {1500, 800, 1.f}}) {
            const Drawing o = drawn(w, h, scale);
            CHECK(same(o.at(o.w - 2, o.h / 2), d.at(d.w - 2, d.h / 2)));   // nothing sticks out at the right
        }
        if (std::string(look) == "accent") break;
        theme.set_accent(rgb(0xe8, 0x8a, 0x2a));
        const Changed c = difference(d, drawn(900, 480, 1));
        CHECK(c.w() > 400 && c.h() > 200);   // the icons, pins and headings take the accent
        theme.set_accent(rgb(0x66, 0x66, 0xe6));
    }
}
