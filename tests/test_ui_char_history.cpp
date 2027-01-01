// The steps undo and redo go through (castlemist/ui/char_history.h).

#include "test_framework.h"

#include "castlemist/ui/char_history.h"

#include <string>

namespace {

using History = castlemist::ui::char_editor::History<int>;

struct Steps {
    History h;
    explicit Steps(int first) { edit(first, ""); }
    bool edit(int next, const std::string& what, bool held = false) {
        return h.edit(next, what, held, [](int a, int b) { return a == b; });
    }
};

} // namespace

CM_TEST(char_history, steps_back_and_on) {
    Steps s(0);
    CHECK_EQ(s.h.undos(), size_t{0});
    CHECK_EQ(s.h.undo_what(), std::string());
    s.edit(1, "Chest armor");
    s.edit(2, "Dyes");
    s.edit(3, "Boots");
    CHECK_EQ(s.h.undo_what(), std::string("Boots"));
    CHECK_EQ(s.h.undo_what(-1), std::string("Dyes"));
    CHECK_EQ(s.h.redo_what(), std::string());
    CHECK_EQ(s.h.at(-2), 1);
    CHECK_EQ(s.h.what(-2), std::string("Dyes"));   // the last of the two that go
    s.h.go(-2);
    CHECK_EQ(s.h.now(), 1);
    CHECK_EQ(s.h.undo_what(), std::string("Chest armor"));
    CHECK_EQ(s.h.redo_what(), std::string("Dyes"));
    CHECK_EQ(s.h.what(2), std::string("Boots"));
    CHECK_EQ(s.h.redos(), size_t{2});
    s.h.go(1);
    CHECK_EQ(s.h.now(), 2);
    s.h.go(9);
    CHECK_EQ(s.h.now(), 3);
    s.h.go(-9);
    CHECK_EQ(s.h.now(), 0);
}

CM_TEST(char_history, a_new_change_drops_what_was_undone) {
    Steps s(0);
    s.edit(1, "Chest armor");
    s.edit(2, "Dyes");
    s.h.go(-1);
    s.edit(5, "Boots");
    CHECK_EQ(s.h.redos(), size_t{0});
    CHECK_EQ(s.h.undos(), size_t{2});
    s.h.go(-1);
    CHECK_EQ(s.h.now(), 1);
}

CM_TEST(char_history, nothing_changed_is_no_step) {
    Steps s(4);
    CHECK_FALSE(s.edit(4, "Skin tone"));
    CHECK_EQ(s.h.undos(), size_t{0});
    s.edit(5, "Skin tone");
    s.h.go(-1);
    CHECK_FALSE(s.edit(4, "Skin tone"));   // and what was undone can still come again
    CHECK_EQ(s.h.redos(), size_t{1});
}

CM_TEST(char_history, a_slider_drag_is_one_step) {
    Steps s(50);
    for (int v = 51; v <= 80; ++v) s.edit(v, "Nose: Width", true);
    s.edit(80, "Nose: Width");   // let go
    CHECK_EQ(s.h.undos(), size_t{1});
    CHECK_EQ(s.h.now(), 80);
    // The same one again is another step.
    s.edit(70, "Nose: Width", true);
    s.edit(60, "Nose: Width");
    CHECK_EQ(s.h.undos(), size_t{2});
    CHECK_EQ(s.h.at(-1), 80);
    // Another one is its own step, also when the last was never let go.
    s.edit(65, "Nose: Width", true);
    s.edit(100, "Eyes: Size", true);
    CHECK_EQ(s.h.undos(), size_t{4});
    s.edit(100, "Eyes: Size");
    // Back to where it began: no step. On again without letting go: one.
    s.edit(120, "Eyes: Size", true);
    s.edit(100, "Eyes: Size", true);
    CHECK_EQ(s.h.undos(), size_t{4});
    s.edit(130, "Eyes: Size", true);
    s.edit(140, "Eyes: Size", true);
    s.edit(140, "Eyes: Size");
    CHECK_EQ(s.h.undos(), size_t{5});
    CHECK_EQ(s.h.at(-1), 100);
    // An undo ends a drag.
    s.edit(150, "Eyes: Size", true);
    s.h.go(-1);
    s.edit(160, "Eyes: Size", true);
    CHECK_EQ(s.h.at(-1), 140);
}

CM_TEST(char_history, the_oldest_steps_go) {
    Steps s(0);
    for (int i = 1; i <= 200; ++i) s.edit(i, std::to_string(i));
    CHECK_EQ(s.h.undos(), History::kSteps);
    s.h.go(-1000);
    CHECK_EQ(s.h.now(), 200 - static_cast<int>(History::kSteps));
    CHECK_EQ(s.h.redo_what(), std::to_string(201 - static_cast<int>(History::kSteps)));
    CHECK_EQ(s.h.undo_what(), std::string());
}
