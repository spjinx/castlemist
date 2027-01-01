/// @file
/// @brief A window on a screen of another scale asks for its pictures again (ScaleWatch in src/shell/ui/theme.slint),
///        as large as they are drawn there (src/shell/drawn_side.h).

#include "test_framework.h"

#include "../src/shell/drawn_side.h"
#include "shell_ui/headless.h"
#include "scale_card.h"

#include <vector>

using namespace castlemist::test::headless;

CM_TEST(shell_ui_scale, another_scale_asks_for_the_pictures_again) {
    Window<cmscale::ScaleWindow> w;
    std::vector<int> sides;
    w.draw(200, 100, 1.0f, "scale");
    w.ui->global<cmscale::Theme>().on_rescaled([&] {
        sides.push_back(castlemist::shell::drawn_side(w.ui, w.ui->global<cmscale::Drawn>().get_row()));
    });
    w.draw(240, 100, 1.0f, "scale");   // only larger: they are the same
    CHECK(sides.empty());
    w.draw(200, 100, 1.5f, "scale");
    CHECK(sides == std::vector<int>{60});
    w.draw(200, 100, 1.25f, "scale");
    CHECK(sides == (std::vector<int>{60, 50}));
}
