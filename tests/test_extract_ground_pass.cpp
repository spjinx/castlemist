/// @file
/// @brief The ground that passes under a body that walks in place (castlemist/extract/ground_pass.h).

#include "test_framework.h"

#include "castlemist/extract/ground_pass.h"

using castlemist::extract::ground_under;
using castlemist::extract::GroundPass;
using Way = std::array<float, 2>;

CM_TEST(ground_pass, the_name_says_the_way) {
    CHECK(ground_under("wgmrun    f ", 210) == (Way{0, 210}));
    CHECK(ground_under("wgmrun    b ", 105) == (Way{0, -105}));
    CHECK(ground_under("ugmwalk   l ", 100) == (Way{-100, 0}));
    CHECK(ground_under("ugmwalk   r", 100) == (Way{100, 0}));
    CHECK(ground_under("uwmswim   f ", 180) == (Way{0, 180}));
    CHECK(ground_under("ummsprintaf ", 900) == (Way{0, 900}));
    CHECK(ground_under("ugmrun", 210) == (Way{0, 210}));
    CHECK_NEAR(ground_under("ugmrun    q ", 100)[0], -70.7f, 0.1f);
    CHECK_NEAR(ground_under("ugmrun    c ", 100)[1], -70.7f, 0.1f);
    CHECK(ground_under("BoundWalkB", 105) == (Way{0, -105}));
    // A turn, a landing, a step into a run, a scene, a clip without a speed: nothing is said.
    for (const char* other : {"ummturn   r ", "ummleanrunr ", "ummland   bs", "ugtidlerunf ", "cineADlimp", "BoundTurnR", "Trot", "", "ugm"})
        CHECK(ground_under(other, 100) == Way{});
    CHECK(ground_under("wgmrun    f ", 0) == Way{});
}

CM_TEST(ground_pass, a_clip_and_a_mix_add_up) {
    std::vector<castlemist::granny::Anim> clips(3);
    clips[0].name = "ugmidle     ", clips[1].name = "ugmrun    f ", clips[2].name = "ugmrun    r ";
    GroundPass g;
    g.set_model(clips, {0, 200});   // the last one has no speed
    g.play(0, 0.1), g.play(2, 0.1);
    CHECK(g.take() == Way{});
    g.play(1, 0.1), g.play(1, 0.1);
    CHECK_NEAR(g.by_clips()[1], 40.f, 0.01f);
    CHECK_NEAR(g.take()[1], 40.f, 0.01f);
    CHECK_EQ(g.take()[1], 0.f);
    g.play(7, 0.1), g.play(-1, 0.1), g.play(1, 0);
    CHECK_EQ(g.take()[1], 0.f);
    // The mix says where the ground is by now; back at its start is no way.
    g.come(3, 4), g.come(5, 4);
    CHECK_NEAR(g.take()[0], 5.f, 1e-4f);
    g.come(0, 0);
    CHECK_EQ(g.take()[0], 0.f);
    g.come(5000, 0);
    CHECK_EQ(g.take()[0], 0.f);
    g.set_model({}, {});
    CHECK_EQ(g.by_clips()[1], 0.f);
}
