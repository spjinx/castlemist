/// @file
/// @brief The Wiki button and its tip (src/shell/ui/wiki.slint) drawn headless: nothing shows and
///        nothing can be clicked without a page, and nothing beside the button moves when it comes.

#include "test_framework.h"

#include "wiki_card.h"
#include "shell_ui/headless.h"

#include <string>

using namespace castlemist::test::headless;

namespace {

struct Bench {
    slint::ComponentHandle<cmwiki::WikiWindow> ui;
    int opened = 0;
    Bench() : ui((use_platform(), cmwiki::WikiWindow::create())) {
        ui->show();
        global().on_open([this] { ++opened; });
    }
    const cmwiki::Wiki& global() { return ui->global<cmwiki::Wiki>(); }
    Drawing draw(const char* name) { return draw_window(ui->window(), 360, 140, 1, name); }
    void point(float x, float y) { ui->window().dispatch_pointer_move_event(slint::LogicalPosition({x, y})); }
    int click(float x, float y) {
        opened = 0;
        const slint::LogicalPosition at({x, y});
        point(x, y);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
        return opened;
    }
};

} // namespace

CM_TEST(shell_ui_wiki, the_button_comes_with_the_page_and_moves_nothing) {
    Bench b;
    const Drawing none = b.draw("wiki-none");
    const float x = b.ui->get_button_x();
    CHECK(x > 60);
    CHECK_EQ(b.click(x + 20, 75), 0);
    b.point(350, 5);
    b.global().set_page("Sunrise");
    const Changed came = difference(none, b.draw("wiki"));
    // Only its own 62 by 30: the buttons beside it stay as they are.
    CHECK_EQ(b.ui->get_button_x(), x);
    CHECK(came.x0 >= static_cast<int>(x) && came.x1 < static_cast<int>(x) + 62);
    CHECK(came.y0 >= 60 && came.y1 < 90);
    CHECK(came.w() > 50 && came.h() > 20);
    CHECK_EQ(b.click(x + 20, 75), 1);
    CHECK_EQ(b.click(20, 75), 0);
    b.point(350, 5);
    b.global().set_page("");
    CHECK(difference(none, b.draw("wiki-gone")).w() <= 0);
}

CM_TEST(shell_ui_wiki, not_wanted_is_no_button) {
    Bench b;
    b.ui->set_wanted(false);
    const Drawing none = b.draw("wiki-unwanted-none");
    b.global().set_page("Queensdale");
    CHECK(difference(none, b.draw("wiki-unwanted")).w() <= 0);
    CHECK_EQ(b.click(b.ui->get_button_x() + 20, 75), 0);
}

CM_TEST(shell_ui_wiki, the_tip_has_the_name_and_stays_in_the_window) {
    Bench b;
    b.global().set_page("Sunrise");
    const Drawing before = b.draw("wiki-tip-before");
    const float x = b.ui->get_button_x();
    b.point(x + 20, 75);
    b.draw("wiki-tip-coming");
    const Changed tip = difference(before, b.draw("wiki-tip"));
    CHECK(tip.y0 >= 28 && tip.y0 < 34);   // over the button
    CHECK(tip.x1 < 352);
    // A long name is cut at the window's edge.
    b.global().set_page(slint::SharedString(std::string(300, 'W')));
    const Drawing wide = b.draw("wiki-tip-long");
    const Changed cut = difference(before, wide);
    CHECK(cut.x0 >= 8 && cut.x1 < 352);
    // Off it, or without its page, the tip goes.
    b.global().set_page("Sunrise");
    b.point(350, 5);
    b.draw("wiki-tip-going");
    const Changed left = difference(before, b.draw("wiki-tip-gone"));
    CHECK(left.w() <= 0 || left.y0 >= 60);   // the button itself may still be fading back
}

CM_TEST(shell_ui_wiki, at_the_top_of_a_window_the_tip_is_under_the_button) {
    Bench b;
    b.ui->set_row_y(5);
    b.global().set_page("Queensdale");
    const Drawing before = b.draw("wiki-top-before");
    b.point(b.ui->get_button_x() + 20, 20);
    b.draw("wiki-top-coming");
    const Changed tip = difference(before, b.draw("wiki-top"));
    CHECK(tip.y1 > 55 && tip.y1 < 66);
}
