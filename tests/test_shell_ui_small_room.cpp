/// @file
/// @brief Words in little room, drawn headless: the names under the skill bar's keys (src/shell/ui/game_bar.slint)
///        and the hint in a search box (src/shell/ui/widgets.slint).

#include "test_framework.h"

#include "shell_ui/headless.h"
#include "small_room_card.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::test::headless;

namespace {

struct Bar {
    Window<cmroom::BarWindow> window;
    std::shared_ptr<slint::VectorModel<cmroom::GbButton>> buttons = std::make_shared<slint::VectorModel<cmroom::GbButton>>();
    Bar() {
        for (int i = 0; i < 15; ++i) {
            cmroom::GbButton b{};
            b.has_skill = b.live = true;
            buttons->push_back(b);
        }
        window.ui->global<cmroom::GameBar>().set_buttons(buttons);
    }
    void name(size_t at, const char* name, const char* word) {
        auto b = *buttons->row_data(at);
        b.name = name, b.word = word;
        buttons->set_row_data(at, b);
    }
};

/// Drawn darker or brighter by more than a hint of it.
int marks(const Drawing& a, const Drawing& b, int x0, int x1, int y0, int y1) {
    int n = 0;
    for (int y = std::max(y0, 0); y < std::min(y1, a.h); ++y)
        for (int x = std::max(x0, 0); x < std::min(x1, a.w); ++x) n += std::abs(int(a.at(x, y).g) - int(b.at(x, y).g)) > 24;
    return n;
}

} // namespace

// The smallest Skill preview, an ordinary one and a wide one, also at 150 %.
CM_TEST(shell_ui_small_room, each_skill_name_stays_in_its_own_place) {
    static constexpr struct {
        const char *name, *word;
        bool two;
    } kNames[] = {{"Well of Blood", "Blood", true}, {"Summon Bone Fiend", "Summon", true}, {"Blood Is Power", "Blood", true}, {"Flamethrower", "Flamethrower", false}, {"Dusk Strike", "Strike", false}};
    for (const int width : {618, 700, 900})
        for (const float scale : {1.0f, 1.5f}) {
            Bar bar;
            const Drawing none = bar.window.draw(width, 160, scale, "bar-none");
            const float cell = bar.window.ui->get_cell(), left = bar.window.ui->get_left(), right = bar.window.ui->get_right(), top = bar.window.ui->get_names_y();
            for (size_t i = 0; i < 10; ++i) {
                const auto& [name, word, two] = kNames[i % 5];
                bar.name(i, name, word);
                const Changed ink = difference(none, bar.window.draw(width, 160, scale, "bar-one"));
                const float x = i < 5 ? left + float(i) * cell : right + float(i - 5) * cell;
                CHECK(ink.w() > cell * scale * 0.4f);
                CHECK(ink.x0 >= (x + 1) * scale && ink.x1 < (x + cell - 1) * scale);
                CHECK(ink.y0 >= top * scale && ink.y1 < 160 * scale);
                if (two && cell < 60) CHECK(ink.h() > 17 * scale);   // the second line is used
                if (!std::string(name).find("Flame")) CHECK(ink.h() < 13 * scale);   // one word, one line
                bar.name(i, "", "");
            }
            // The key that ends a shroud has the row for itself: two words in one line.
            const auto alone = [&](bool yes) {
                auto b = *bar.buttons->row_data(11);
                b.has_skill = !yes;
                bar.buttons->set_row_data(11, b);
                const Drawing before = bar.window.draw(width, 160, scale, "bar-key-none");
                bar.name(10, "Exit Harbinger", "Harbinger");
                const Changed ink = difference(before, bar.window.draw(width, 160, scale, "bar-key"));
                bar.name(10, "", "");
                return ink;
            };
            CHECK(alone(true).h() < 13 * scale);
            CHECK(alone(false).x1 < (left + cell - 1) * scale);   // the second key is there
            for (size_t i = 0; i < 10; ++i) bar.name(i, kNames[i % 5].name, kNames[i % 5].word);
            bar.window.draw(width, 160, scale, "bar-all");
        }
}

// The model viewer's buttons in a narrow view (the side panel open in a small window): each can be pressed.
CM_TEST(shell_ui_small_room, every_button_over_a_model_stays_in_reach) {
    Window<cmroom::ToolbarWindow> w;
    auto controls = std::make_shared<slint::VectorModel<cmroom::ControlItem>>();
    for (int i = 0; i < 200; ++i) {
        cmroom::ControlItem c{};
        c.applies = c.enabled = true;
        controls->push_back(c);
    }
    w.ui->set_controls(controls);
    w.ui->global<cmroom::ModelPhotoView>().set_ok(true);
    w.ui->global<cmroom::ModelPortraitView>().set_ok(true);
    int photo = 0, portrait = 0, reset = 0;
    w.ui->global<cmroom::ModelPhotoView>().on_open([&] { ++photo; });
    w.ui->global<cmroom::ModelPortraitView>().on_pressed([&] { ++portrait; });
    w.ui->on_reset([&] { ++reset; });
    for (const bool face : {false, true}) {
        w.ui->global<cmroom::ModelPortraitView>().set_shown(face);
        for (const int room : {176, 180, 223, 224, 258, 300, 377, 412, 538, 572, 700, 1000}) {
            w.ui->set_room(static_cast<float>(room));
            w.draw(1000, 200, 1, face ? "toolbar-face" : "toolbar");
            photo = portrait = reset = 0;
            const int high = static_cast<int>(w.ui->get_bar_height());
            for (int y = 10; y < high; y += 17)
                for (int x = 4; x < room; x += 6) {
                    const slint::LogicalPosition at({static_cast<float>(x), static_cast<float>(y)});
                    w.ui->window().dispatch_pointer_move_event(at);
                    w.ui->window().dispatch_pointer_press_event(at, slint::PointerEventButton::Left);
                    w.ui->window().dispatch_pointer_release_event(at, slint::PointerEventButton::Left);
                }
            CHECK(photo >= 4);   // all of its width, not a sliver
            CHECK(reset >= 4);
            CHECK_EQ(portrait >= 4, face);
        }
    }
}

CM_TEST(shell_ui_small_room, a_search_hint_that_does_not_fit_is_a_tip) {
    Window<cmroom::SearchWindow> w;
    const auto hint = [&](float room, const char* name) {
        w.ui->set_room(room);
        w.ui->set_typed("x");
        w.ui->window().dispatch_pointer_move_event(slint::LogicalPosition({390, 5}));
        w.draw(400, 120, 1, "search-typed");
        w.ui->set_typed("");
        return w.draw(400, 120, 1, name);
    };
    const auto ink = [](const Drawing& d, int from, int to) {   // against the box's own colour
        int last = -1;
        const auto plain = d.at(from - 2, 45);
        for (int y = 48; y < 66; ++y)
            for (int x = from; x < to; ++x)
                if (std::abs(int(d.at(x, y).g) - int(plain.g)) > 24) last = std::max(last, x);
        return last;
    };
    // With room all of it is there.
    const Drawing wide = hint(300, "search-wide");
    CHECK(ink(wide, 42, 300) > 170);
    const auto over = [&](float room, const Drawing& before) {
        w.ui->window().dispatch_pointer_move_event(slint::LogicalPosition({10 + room / 2, 57}));
        w.draw(400, 120, 1, "search-tip-coming");
        return marks(before, w.draw(400, 120, 1, "search-tip"), 0, 400, 0, 40);
    };
    CHECK_EQ(over(300, wide), 0);
    // In the smallest Stories it is one word that ends before the box does, and the tip has the rest.
    const Drawing small = hint(109, "search-small");
    const int end = ink(small, 42, 115);
    CHECK(end > 60 && end < 105);
    CHECK(over(109, small) > 100);
    // Not while something is typed.
    w.ui->set_typed("raptor");
    const Drawing typed = w.draw(400, 120, 1, "search-typed-tip");
    CHECK(marks(small, typed, 0, 400, 0, 38) == 0);
    CHECK(w.ui->get_least() > 100 && w.ui->get_least() < 115);   // a row of a window still gives it its room
}
