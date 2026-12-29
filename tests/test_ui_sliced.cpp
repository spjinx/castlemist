/// @file
/// @brief Work done in slices (castlemist/ui/sliced.h): the same result as in one go.

#include "test_framework.h"

#include "castlemist/ui/sliced.h"

#include <stdexcept>
#include <vector>

using castlemist::ui::Sliced;
using std::chrono::milliseconds;

namespace {

Sliced count(int from, int to, std::vector<int>& out) {
    for (int i = from; i < to; ++i) {
        out.push_back(i);
        co_await Sliced::Pause{};
    }
}

Sliced count_in_parts(std::vector<int>& out) {
    co_await count(0, 5, out);
    out.push_back(100);
    co_await Sliced::Pause{};
    co_await count(5, 9, out);
    out.push_back(200);
}

const std::vector<int> kAll = {0, 1, 2, 3, 4, 100, 5, 6, 7, 8, 200};

struct Alive {
    int& n;
    explicit Alive(int& c) : n(c) { ++n; }
    ~Alive() { --n; }
};

Sliced hold(int& alive) {
    Alive a(alive);
    for (;;) co_await Sliced::Pause{};
}

Sliced fail(std::vector<int>& out) {
    co_await count(0, 2, out);
    throw std::runtime_error("no");
}

Sliced fail_in_part(std::vector<int>& out) {
    co_await fail(out);
    out.push_back(300);
}

} // namespace

CM_TEST(sliced, the_result_does_not_depend_on_the_slices) {
    std::vector<int> once, slices;
    count_in_parts(once).finish();
    CHECK(once == kAll);

    Sliced s = count_in_parts(slices);
    int more = 0;
    while (s.run_for(milliseconds(0))) ++more;   // stops at every Pause
    CHECK(slices == kAll);
    CHECK_EQ(more, 10);
    CHECK_FALSE(s.run_for(milliseconds(0)));     // ended: nothing more happens
    CHECK(slices == kAll);
}

CM_TEST(sliced, a_long_slice_does_it_all) {
    std::vector<int> out;
    Sliced s = count_in_parts(out);
    CHECK_FALSE(s.run_for(milliseconds(60000)));
    CHECK(out == kAll);
}

CM_TEST(sliced, dropped_work_lets_go_of_what_it_held) {
    int alive = 0;
    {
        Sliced s = hold(alive);
        CHECK(s.run_for(milliseconds(0)));
        CHECK_EQ(alive, 1);
        s = Sliced();
        CHECK_EQ(alive, 0);
        CHECK_FALSE(s.run_for(milliseconds(0)));
    }
}

CM_TEST(sliced, what_it_throws_comes_out) {
    std::vector<int> out;
    Sliced s = fail(out);
    bool thrown = false;
    try {
        while (s.run_for(milliseconds(0))) {}
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    CHECK(thrown);
    CHECK_FALSE(s.run_for(milliseconds(0)));
    CHECK_EQ(out.size(), size_t{2});

    Sliced whole = fail_in_part(out);
    thrown = false;
    try {
        while (whole.run_for(milliseconds(0))) {}
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    CHECK(thrown);
    CHECK_FALSE(whole.run_for(milliseconds(0)));
    CHECK_EQ(out.size(), size_t{4});
}
