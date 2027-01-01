/// @file
/// @brief A gadget's States (src/shell/ui/gadget_states.slint) drawn headless: a click picks the state
///        under the mouse, the one on show is lit, and a long list stays small and scrolls.

#include "test_framework.h"

#include "gadget_card.h"
#include "shell_ui/headless.h"

#include <memory>
#include <vector>

using namespace castlemist::test::headless;

CM_TEST(shell_ui_gadget, a_click_picks_a_state) {
    use_platform();
    auto ui = cmgadget::GadgetWindow::create();
    ui->show();
    const auto& g = ui->global<cmgadget::GadgetStatesView>();
    int picked = -1;
    g.on_picked([&](int i) { picked = i; });
    const auto rows = [&](std::vector<const char*> names) {
        std::vector<cmgadget::GadgetStateItem> v;
        for (const char* n : names) {
            cmgadget::GadgetStateItem row{};
            row.text = n;
            row.name = "file name";
            row.tip = n;
            v.push_back(row);
        }
        g.set_states(std::make_shared<slint::VectorModel<cmgadget::GadgetStateItem>>(std::move(v)));
    };
    const auto click = [&](float x, float y) {
        picked = -1;
        const slint::LogicalPosition at({x, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
        return picked;
    };
    g.set_label("Gadget: container");
    rows({"Closed", "Open", "Looted"});
    const Drawing plain = draw_window(ui->window(), 320, 300, 1, "gadget-three");
    const float three = ui->get_box_height();
    CHECK(three > 60 && three < 100);   // a title and two lines
    const float top = three - 8 - 2 * 28;
    CHECK_EQ(click(60, top + 12), 0);
    CHECK_EQ(click(240, top + 12), 1);
    CHECK_EQ(click(60, top + 40), 2);
    CHECK_EQ(click(240, top + 40), -1);   // no fourth one
    g.set_current(1);
    const Changed lit = difference(plain, draw_window(ui->window(), 320, 300, 1, "gadget-open"));
    CHECK(lit.x0 > 150 && lit.y1 < top + 28);   // only that button
    rows(std::vector<const char*>(40, "State"));
    draw_window(ui->window(), 320, 300, 1, "gadget-forty");
    CHECK(ui->get_box_height() < 240);

    // A capture point has its ring below them: the team, and how much of it is theirs.
    rows({"White", "Blue"});
    draw_window(ui->window(), 320, 300, 1, "gadget-two");
    const float two = ui->get_box_height();
    int team = -1, taken = -1;
    g.on_ring_set([&](int t, int k) { team = t; taken = k; });
    g.set_ring(true);
    draw_window(ui->window(), 320, 300, 1, "gadget-ring-none");
    const float ring = ui->get_box_height();
    CHECK(ring > two + 60 && ring < two + 100);
    CHECK_EQ(click(75, ring - 8 - 24 - 14), -1);
    CHECK(team == 1 && taken == 100);
    team = -1;
    click(200, ring - 8 - 11);   // no team, nothing to set
    CHECK_EQ(team, -1);
    g.set_team(1);
    g.set_taken(40);
    draw_window(ui->window(), 320, 300, 1, "gadget-ring-blue");
    click(180, ring - 8 - 11);
    CHECK(team == 1 && taken > 30 && taken < 70);
    ui->hide();
}
