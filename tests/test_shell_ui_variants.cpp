/// @file
/// @brief A model's Variants (src/shell/ui/variants.slint) drawn headless: a click picks the look under the
///        mouse, a heading is no choice, and the one that is on is lit.

#include "test_framework.h"

#include "shell_ui/headless.h"
#include "variants_card.h"

#include <memory>
#include <vector>

using namespace castlemist::test::headless;

CM_TEST(shell_ui_variants, a_click_picks_a_look) {
    use_platform();
    auto ui = cmvariants::VariantsWindow::create();
    ui->show();
    const auto& v = ui->global<cmvariants::VariantsView>();
    int picked = -1, all = 0;
    v.on_picked([&](int i) { picked = i; });
    v.on_show_all([&] { ++all; });
    const auto line = [](const char* text, int at, bool chosen) {
        cmvariants::VariantItem i{};
        i.text = text;
        i.tip = text;
        i.at = at;
        i.chosen = chosen;
        return i;
    };
    const auto rows = [&](int chosen) {
        std::vector<cmvariants::VariantItem> r;
        r.push_back(line("As it is", 0, chosen == 0));
        cmvariants::VariantItem head{};
        head.head = true;
        head.text = "Parts";
        r.push_back(head);
        r.push_back(line("Red", 1, chosen == 1));
        r.push_back(line("Green", 2, chosen == 2));
        cmvariants::VariantItem more{};
        more.more = true;
        more.text = "Show all 22";
        r.push_back(more);
        v.set_rows(std::make_shared<slint::VectorModel<cmvariants::VariantItem>>(std::move(r)));
    };
    const auto click = [&](float y) {
        picked = -1;
        const slint::LogicalPosition at({100, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
        return picked;
    };
    rows(0);
    const Drawing plain = draw_window(ui->window(), 320, 200, 1, "variants-first");
    CHECK_NEAR(ui->get_box_height(), 24 + 20 + 24 + 24 + 24 + 8, 0.5f);
    CHECK_EQ(click(12), 0);
    CHECK_EQ(click(34), -1);   // the heading
    CHECK_EQ(click(56), 1);
    CHECK_EQ(click(80), 2);
    CHECK_EQ(click(104), -1);
    CHECK_EQ(all, 1);
    rows(2);
    const Changed lit = difference(plain, draw_window(ui->window(), 320, 200, 1, "variants-green"));
    CHECK(lit.y0 < 24 && lit.y1 > 68 && lit.y1 <= 116);   // the first is out, the third is on
    v.set_note("Loading the materials...");
    draw_window(ui->window(), 320, 200, 1, "variants-busy");
    CHECK(ui->get_box_height() > 130);
}
