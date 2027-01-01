/// @file
/// @brief The shell's buttons and lists with the keyboard (TabStop, SideStop and RowStop of
///        src/shell/ui/widgets.slint, and the popup's combo), drawn headless.

#include "test_framework.h"

#include "keys_card.h"
#include "shell_ui/headless.h"

#include <string>

using namespace castlemist::test::headless;

namespace {

namespace keys = slint::platform::key_codes;

struct Bench {
    slint::ComponentHandle<cmkeys::KeysWindow> ui;
    Bench() : ui((use_platform(), cmkeys::KeysWindow::create())) {
        ui->show();
        draw("keys");
        ui->window().dispatch_window_active_changed_event(true);
        ui->invoke_to_view();
    }
    Drawing draw(const char* name, float scale = 1) { return draw_window(ui->window(), 380, 260, scale, name); }
    void press(const slint::SharedString& key) {
        ui->window().dispatch_key_press_event(key);
        ui->window().dispatch_key_release_event(key);
        slint::platform::update_timers_and_animations();
    }
    void tab(int times = 1) {
        while (times-- > 0) press(keys::Tab);
    }
    void click(float x, float y) {
        const slint::LogicalPosition at({x, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_move_event(slint::LogicalPosition({375, 255}));
    }
    // What was pressed since the last time.
    std::string said() {
        const std::string s(ui->get_said());
        ui->set_said("");
        return s;
    }
    std::string passed() {
        const std::string s(ui->get_passed());
        ui->set_passed("");
        return s;
    }
};

} // namespace

CM_TEST(shell_ui_keys, a_click_leaves_the_keys_where_they_were) {
    Bench b;
    const Drawing before = b.draw("keys-before");
    b.click(50, 25);
    b.click(295, 25);
    b.click(20, 65);
    CHECK_EQ(b.said(), std::string("first icon check "));
    CHECK(b.ui->get_view_has_keys());
    b.press(" ");
    b.press(keys::DownArrow);
    b.press(keys::Escape);
    b.press("m");
    CHECK_EQ(b.passed(), std::string("space down esc m "));
    CHECK_EQ(b.said(), std::string());
    b.draw("keys-fading");
    CHECK(difference(before, b.draw("keys-clicked")).w() <= 0);   // and no ring
    b.ui->invoke_to_list();
    b.click(50, 25);
    CHECK_EQ(b.said(), std::string("first "));
    CHECK(b.ui->get_list_has_keys());
}

CM_TEST(shell_ui_keys, a_button_takes_space_and_enter_only) {
    Bench b;
    b.tab();
    CHECK(!b.ui->get_view_has_keys());
    b.press(" ");
    b.press(keys::Return);
    CHECK_EQ(b.said(), std::string("first first "));
    CHECK_EQ(b.passed(), std::string());
    b.press(keys::DownArrow);
    b.press(keys::Escape);
    b.press("m");
    CHECK_EQ(b.passed(), std::string("down esc m "));
    b.ui->window().dispatch_key_press_event(keys::Control);
    b.press(" ");
    b.ui->window().dispatch_key_release_event(keys::Control);
    CHECK_EQ(b.said(), std::string());
}

CM_TEST(shell_ui_keys, tab_goes_past_what_is_off_or_hidden_and_through_no_list) {
    Bench b;
    // First, icon, check, combo, the picked kind, one tile, last.
    b.tab(2);
    b.press(" ");
    b.tab();
    b.press(" ");
    CHECK_EQ(b.said(), std::string("icon check "));
    b.tab(3);
    b.press(" ");
    b.tab();
    b.press(" ");
    CHECK_EQ(b.said(), std::string("tile0 last "));
    b.ui->set_with_hidden(true);
    b.ui->invoke_to_view();
    b.tab(2);
    b.press(" ");
    CHECK_EQ(b.said(), std::string("hidden "));
}

CM_TEST(shell_ui_keys, the_ring_is_around_the_button_and_goes_with_the_keys) {
    Bench b;
    for (const float scale : {1.0f, 1.5f}) {
        b.draw("keys-ring-still", scale);
        const Drawing none = b.draw("keys-ring-none", scale);
        b.tab();
        const Changed ring = difference(none, b.draw("keys-ring", scale));
        const auto near = [&](int px, float at) { return px >= at * scale - 1.5f && px <= at * scale + 1.5f; };
        CHECK(near(ring.x0, 8) && near(ring.x1 + 1, 92));   // the button is 10 to 90, 10 to 40
        CHECK(near(ring.y0, 8) && near(ring.y1 + 1, 42));
        b.ui->invoke_to_view();
        CHECK(difference(none, b.draw("keys-ring-gone", scale)).w() <= 0);
    }
}

CM_TEST(shell_ui_keys, a_combo_opens_picks_and_closes) {
    Bench b;
    b.tab(4);
    const Drawing shut = b.draw("keys-combo-shut");
    b.press(" ");
    CHECK(difference(shut, b.draw("keys-combo-open")).h() > 50);
    b.press(keys::DownArrow);
    b.press(keys::DownArrow);
    b.press(keys::DownArrow);   // the last one stays
    b.press(keys::UpArrow);
    b.press(keys::Return);
    CHECK_EQ(b.said(), std::string("chose "));
    CHECK_EQ(b.ui->get_choice(), 1);
    b.press(keys::Return);   // the keys are back on it
    b.press(keys::End);
    b.press(keys::Escape);
    CHECK_EQ(b.said(), std::string());
    CHECK_EQ(b.ui->get_choice(), 1);
    CHECK_EQ(b.passed(), std::string());   // Esc closed the list, not the window
    b.press(keys::Escape);
    CHECK_EQ(b.passed(), std::string("esc "));
}

CM_TEST(shell_ui_keys, tab_goes_to_the_picked_picture_of_a_wall) {
    Bench b;
    b.ui->set_tile(4);
    b.draw("keys-wall");
    b.tab(6);
    b.press(" ");
    b.press(keys::LeftArrow);
    b.press(" ");
    CHECK_EQ(b.said(), std::string("tile4 tile3 "));
}

CM_TEST(shell_ui_keys, the_arrows_go_along_a_list_and_a_wall) {
    Bench b;
    b.tab(5);
    b.press(keys::UpArrow);   // the first one
    CHECK_EQ(b.ui->get_kind(), 0);
    b.press(keys::DownArrow);
    b.press(keys::DownArrow);
    CHECK_EQ(b.ui->get_kind(), 2);
    CHECK_EQ(b.passed(), std::string());
    b.tab();   // on to the wall, not through the rest of the list
    b.press(keys::RightArrow);
    b.press(keys::DownArrow);
    b.press(keys::DownArrow);   // nothing below
    b.press(keys::Return);
    b.press(keys::LeftArrow);
    b.press(" ");
    CHECK_EQ(b.said(), std::string("tile4 tile3 "));
    b.tab();
    b.press(" ");
    CHECK_EQ(b.said(), std::string("last "));
}
