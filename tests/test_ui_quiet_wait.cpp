/// @file
/// @brief Tests for the rest a list waits for before new names move its rows (quiet_wait.h).

#include "test_framework.h"

#include "castlemist/ui/quiet_wait.h"

using castlemist::ui::QuietWait;

CM_TEST(quiet_wait, rests_once_nothing_changed_for_a_while) {
    QuietWait w;
    QuietWait::State s;
    CHECK_FALSE(w.rested(s, 1000));
    CHECK_FALSE(w.rested(s, 1000 + QuietWait::kRestMs - 1));
    CHECK(w.rested(s, 1000 + QuietWait::kRestMs));
}

CM_TEST(quiet_wait, a_scroll_a_pick_and_more_names_start_it_again) {
    QuietWait w;
    QuietWait::State s;
    uint64_t now = 1000;
    CHECK_FALSE(w.rested(s, now));
    const auto starts_again = [&] {
        now += QuietWait::kRestMs;
        CHECK_FALSE(w.rested(s, now));
        CHECK_FALSE(w.rested(s, now + QuietWait::kRestMs - 1));
    };
    s.scroll = -200;
    starts_again();
    s.row = 7;
    starts_again();
    ++s.arrivals;
    starts_again();
    CHECK(w.rested(s, now + QuietWait::kRestMs));
}

CM_TEST(quiet_wait, waits_longer_under_the_pointer_and_never_ends_while_busy) {
    QuietWait w;
    QuietWait::State s;
    s.over = true;
    s.x = 10;
    CHECK_FALSE(w.rested(s, 1000));
    CHECK_FALSE(w.rested(s, 1000 + QuietWait::kRestMs));
    CHECK(w.rested(s, 1000 + QuietWait::kRestUnderPointerMs));
    s.busy = true;
    CHECK_FALSE(w.rested(s, 20000));
    CHECK_FALSE(w.rested(s, 90000));
    s.busy = false;
    CHECK_FALSE(w.rested(s, 90001));
    w.reset();
    CHECK_FALSE(w.rested(s, 990001));
}
