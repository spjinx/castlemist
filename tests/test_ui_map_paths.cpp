/// @file
/// @brief The Map window's paths (detail/map_window_paths.h): what a run without a window is asked for, the words
///        beside a path and its signs on the map.

#include "test_framework.h"

#include "detail/map_window_paths.h"

#include <string>
#include <vector>

using namespace castlemist::ui;
namespace w = castlemist::world;

namespace {

/// Ground 800 wide and as long as asked for; up is -z.
void floor_to(std::vector<float>& t, float x0, float x1, float up) {
    for (const auto& [x, y] : {std::pair{x0, -400.0f}, {x1, -400.0f}, {x1, 400.0f}, {x0, -400.0f}, {x1, 400.0f}, {x0, 400.0f}}) t.insert(t.end(), {x, y, -up});
}

bool says(const std::string& all, const char* what) { return all.find(what) != std::string::npos; }

}  // namespace

CM_TEST(map_paths, the_paths_of_a_run_without_a_window_are_read) {
    const auto all = path_steps("24958 run round 1,2,-3 4,5,-6; 12 7,8,9 ; lines; at:3 ; bench:30; run 1,2,3; 99; 55 nonsense 1,2,3");
    CHECK_EQ(all.size(), size_t{3});
    CHECK(all[0].run && all[0].round && all[0].points.size() == 2 && all[0].points[1][2] == -6.0f);
    CHECK_EQ(all[0].who.name, std::string("Wolf"));
    CHECK(!all[1].run && all[1].who.file == 12 && all[1].points.size() == 1);
    CHECK_EQ(all[2].who.file, 55u);
    CHECK(path_steps("").empty());
}

CM_TEST(map_paths, the_words_say_how_long_it_is_or_what_is_wrong) {
    std::vector<float> t;
    floor_to(t, -500, 500, 0);
    floor_to(t, 500, 1200, -200);
    const auto idx = w::CollisionIndex::from_triangles({}, t);
    w::PathFollower f(&idx);
    const auto of = [&](std::vector<w::PathPoint> points, w::PathEnd end, bool* bad) {
        w::PathRules r;
        r.end = end;
        f.set(std::move(points), r);
        return path_words(f, false, bad);
    };
    bool bad = true;
    CHECK(says(of({}, w::PathEnd::Back, &bad), "first point") && !bad);
    CHECK(says(of({{0, 0, 0}}, w::PathEnd::Back, &bad), "stands") && !bad);
    const std::string good = of({{0, 0, 0}, {400, 0, 0}}, w::PathEnd::Back, &bad);
    CHECK(!bad);
    CHECK(says(good, "2 points, 10 m, it walks there and back"));
    CHECK(says(of({{0, 0, 0}, {400, 0, 0}, {400, 300, 0}}, w::PathEnd::Round, &bad), "round and round") && !bad);
    CHECK(says(of({{0, 0, 0}, {-900, 0, 0}}, w::PathEnd::Back, &bad), "can not get to point 2: there is no ground") && bad);
    CHECK(says(of({{0, 0, 0}, {900, 0, 200}}, w::PathEnd::Back, &bad), "starts again at point 1") && bad);
    CHECK(says(of({{0, 0, 0}, {900, 0, 200}, {900, 300, 200}}, w::PathEnd::Round, &bad), "can not go round") && bad);
}

CM_TEST(map_paths, a_point_it_can_not_reach_has_its_word_on_the_map) {
    std::vector<float> t;
    floor_to(t, -500, 500, 0);
    const auto idx = w::CollisionIndex::from_triangles({}, t);
    w::PathFollower good(&idx), bad(&idx);
    good.set({{0, 0, 0}, {400, 0, 0}}, {});
    bad.set({{0, 0, 0}, {-900, 0, 0}}, {});
    const auto set = path_signs({{&good, true}, {&bad, false}});
    size_t words = 0;
    for (const auto& m : set.markers) words += !m.label.empty();
    CHECK_EQ(words, size_t{1});
    CHECK(set.markers.back().label == L"there is no ground");
    CHECK_NEAR(set.markers.back().pos[0], -900.0f, 0.01f);
    // The way and its two points, the red way, the good point and the bad one, each with a rim.
    CHECK_EQ(set.lines.size(), size_t{10});
    CHECK(path_signs({}).lines.empty());
}
