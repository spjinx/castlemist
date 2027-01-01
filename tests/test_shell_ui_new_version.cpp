/// @file
/// @brief The new-version line and the Settings card (src/shell/ui/new_version.slint) drawn
///        headless: what shows, and that each click asks for its own thing and no other.

#include "test_framework.h"

#include "new_version_card.h"
#include "shell_ui/headless.h"

#include <chrono>
#include <thread>

using namespace castlemist::test::headless;

namespace {

struct Clicks {
    int see = 0, dismiss = 0, toggle = 0, check = 0, wiki = 0, names = 0, closed = 0;
    bool operator==(const Clicks&) const = default;
};

struct Bench {
    slint::ComponentHandle<cmnewversion::NewVersionWindow> ui;
    Clicks n;
    Bench() : ui((use_platform(), cmnewversion::NewVersionWindow::create())) {
        ui->show();
        const auto& g = global();
        g.on_see_it([this] { ++n.see; });
        g.on_dismiss([this] { ++n.dismiss; });
        g.on_switch_asked([this] { ++n.toggle; });
        g.on_check_now([this] { ++n.check; });
        g.on_names_asked([this] { ++n.names; });
        ui->global<cmnewversion::Wiki>().on_switch_asked([this] { ++n.wiki; });
        ui->on_closed([this] { ++n.closed; });
    }
    const cmnewversion::NewVersion& global() { return ui->global<cmnewversion::NewVersion>(); }
    Drawing draw(const char* name) { return draw_window(ui->window(), 480, 480, 1, name); }
    /// What a click at (x, y) asked for.
    Clicks click(float x, float y) {
        n = {};
        const slint::LogicalPosition at({x, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
        return n;
    }
};

} // namespace

CM_TEST(shell_ui_new_version, the_line_opens_the_page_and_closes_with_the_x) {
    Bench b;
    const Drawing none = b.draw("line-none");
    b.global().set_version("0.6.4");
    const Drawing line = b.draw("line");
    const Changed drawn = difference(none, line);
    const float w = b.ui->get_line_width();
    CHECK(drawn.w() > 200 && drawn.w() <= w);
    CHECK(drawn.y1 < 28);   // one line of the status bar
    CHECK(b.click(20, 14) == Clicks{});            // the words do nothing
    CHECK(b.click(w - 60, 14) == (Clicks{.see = 1}));
    CHECK(b.click(w - 9, 14) == (Clicks{.dismiss = 1}));
    b.ui->set_short(true);
    b.draw("line-short");
    CHECK(b.ui->get_line_width() < w - 40);
    b.global().set_version("");
    CHECK(difference(none, b.draw("line-gone")).w() <= 0);
}

CM_TEST(shell_ui_new_version, the_settings_card_switches_and_checks) {
    Bench b;
    b.global().set_settings_open(true);
    b.draw("settings");
    // Down the card's left side: the switch, then the button, then the switches for the wiki and the names.
    const auto down = [&] {
        Clicks all;
        for (int y = 42; y < 470; y += 3) {
            const Clicks c = b.click(30, static_cast<float>(y));
            all.see += c.see, all.dismiss += c.dismiss, all.toggle += c.toggle, all.check += c.check, all.wiki += c.wiki, all.names += c.names;
        }
        return all;
    };
    // Close, at the card's lower right corner.
    Clicks corner;
    for (int y = 42; y < 470; y += 3) {
        const Clicks c = b.click(410, static_cast<float>(y));
        corner.closed += c.closed, corner.check += c.check, corner.see += c.see, corner.dismiss += c.dismiss;
    }
    CHECK(corner.closed > 5 && corner.check == 0 && corner.see == 0 && corner.dismiss == 0);
    const Clicks on = down();
    CHECK(on.toggle > 5 && on.check > 5 && on.wiki > 5 && on.names > 5 && on.see == 0 && on.dismiss == 0);
    const Drawing looks = b.draw("settings-wiki-on");
    b.ui->global<cmnewversion::Wiki>().set_on(false);
    CHECK(difference(looks, b.draw("settings-wiki-off")).w() > 0);
    // Off, or while an answer is awaited, Check now does nothing.
    b.global().set_on(false);
    b.draw("settings-off");
    CHECK(down().check == 0 && down().toggle > 5);
    b.global().set_on(true);
    b.global().set_checking(true);
    b.draw("settings-checking");
    CHECK_EQ(down().check, 0);
    b.global().set_checking(false);
    // The switches clicked above still fade: they must be still before two drawings are compared.
    Drawing before = b.draw("settings-before");
    for (int same = 0, i = 0; same < 3 && i < 100; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        Drawing next = b.draw("settings-before");
        same = difference(before, next).w() <= 0 ? same + 1 : 0;
        before = std::move(next);
    }
    b.global().set_answer("0.6.4 is out.");
    b.global().set_answer_newer(true);
    const Changed answer = difference(before, b.draw("settings-newer"));
    CHECK(answer.w() > 120);
    // Its last words, beside the button.
    CHECK(b.click(static_cast<float>(answer.x1 - 10), static_cast<float>(answer.y1 - 12)) == (Clicks{.see = 1}));
}
