/// @file
/// @brief The cinematic card's 3D tab (src/shell/ui/cinematic.slint) drawn headless: the four looks can
///        be picked with the mouse and the keyboard at every pane size, the one on is marked, and the
///        time bar and the camera buttons keep their room.

#include "test_framework.h"

#include "cine_card.h"
#include "shell_ui/headless.h"

#include <string>
#include <vector>

namespace {

using castlemist::test::headless::difference;
using castlemist::test::headless::Drawing;

struct Card : castlemist::test::headless::Window<cine_card::CineCardWindow> {
    std::vector<int> picked;
    const cine_card::CineView& view() { return ui->global<cine_card::CineView>(); }
    Card() {
        const auto& v = view();
        v.set_tab(3);
        v.set_stage_ready(true);
        v.set_stage_has_camera(true);
        v.set_stage_time("0:12.3 / 1:52.6");
        v.on_stage_shading_picked([this](int i) {
            picked.push_back(i);
            view().set_stage_shading(i);
        });
    }
    void light() {
        const auto& t = ui->global<cine_card::Theme>();
        const auto rgb = [](uint32_t c) { return slint::Color::from_argb_encoded(0xff000000u | c); };
        t.set_dark(false);
        t.set_bg(rgb(0xf5f6f8));
        t.set_panel(rgb(0xffffff));
        t.set_raised(rgb(0xe9ecf1));
        t.set_hairline(rgb(0xd5d9e2));
        t.set_text(rgb(0x1b1e25));
        t.set_muted(rgb(0x5c6475));
        t.set_accent(rgb(0x2563c9));
    }
    void click(float x, float y) {
        const slint::LogicalPosition at({x, y});
        ui->window().dispatch_pointer_move_event(at);
        ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
        ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
    }
    void key(const char* k) {
        ui->window().dispatch_key_press_event(k);
        ui->window().dispatch_key_release_event(k);
    }
};

} // namespace

CM_TEST(shell_ui_cinematic, every_look_can_be_picked_at_every_pane_size) {
    // 420 is the narrowest the preview pane goes.
    for (const auto& [w, h] : {std::pair{420, 420}, {560, 480}, {1200, 800}})
        for (const bool dark : {true, false}) {
            Card c;
            if (!dark) c.light();
            c.view().set_stage_shading(1);
            const Drawing before = c.draw(w, h, 1, dark ? "cine-dark" : "cine-light");
            // Along the row of looks: it is under the tabs (and the sequence, in a narrow pane).
            const float y = (w < 560 ? 76.0f : 40.0f) + 20.0f;
            c.picked.clear();
            for (int x = 2; x < w; x += 6) c.click(static_cast<float>(x), y);
            std::vector<int> order;
            for (int i : c.picked)
                if (order.empty() || order.back() != i) order.push_back(i);
            CHECK((order == std::vector<int>{0, 1, 2, 3}));
            // The one on is marked, and nothing else on the card moves.
            const auto moved = difference(before, c.draw(w, h, 1, dark ? "cine-ingame-dark" : "cine-ingame-light"));
            CHECK(moved.h() > 10 && moved.h() <= 30);
            CHECK(moved.y0 >= y - 20 && moved.y1 <= y + 20);
        }
}

CM_TEST(shell_ui_cinematic, the_keys_1_to_4_pick_a_look) {
    Card c;
    c.draw(600, 500, 1, "keys");
    int plays = 0;
    c.view().on_stage_play([&] { ++plays; });
    c.click(300, 250);   // on the picture
    for (const char* k : {"4", "1", "3", "2"}) c.key(k);
    CHECK((c.picked == std::vector<int>{3, 0, 2, 1}));
    c.key("5");
    CHECK_EQ(c.picked.size(), size_t{4});
    // The keys go on working after a click on a look.
    c.picked.clear();
    c.click(100, 60);
    CHECK_EQ(c.picked.size(), size_t{1});
    c.key(" ");
    CHECK_EQ(plays, 1);
}

CM_TEST(shell_ui_cinematic, a_look_on_its_way_and_what_it_lacks_are_told) {
    Card c;
    const auto& v = c.view();
    v.set_stage_shading(3);
    const Drawing plain = c.draw(420, 420, 1, "ready");
    v.set_stage_loading(true);
    v.set_stage_phase("Getting the In-game look ready: 120 of 460 models");
    const auto told = difference(plain, c.draw(420, 420, 1, "loading"));
    CHECK(told.w() > 200);
    CHECK(told.x1 < 420);
    v.set_stage_loading(false);
    v.set_stage_missing("Shown as Materials: 1 actor model, 3 map models.");
    const auto line = difference(plain, c.draw(420, 420, 1, "note"));
    CHECK(line.y1 >= 400);
    CHECK(line.w() > 200);
}
