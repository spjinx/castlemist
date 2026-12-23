// castlemist/core/job_progress.h: the line of a running export.
#include "castlemist/core/job_progress.h"

#include "test_framework.h"

using namespace castlemist::core;

CM_TEST(job_progress, steps_and_counts) {
    JobProgress p;
    p.next("Reading");
    CHECK_EQ(job_step_text(p.state()), std::string("Reading"));   // the number of steps is not known
    JobProgress q;
    q.plan(3);
    q.next("Saving the models");
    CHECK_EQ(job_step_text(q.state()), std::string("1 of 3: Saving the models"));
    CHECK(job_fraction(q.state()) < 0);   // nothing counted: no percentage
    q.count(0, 4, "models");
    CHECK_EQ(job_fraction(q.state()), 0.0f);
    q.add_done();
    CHECK_EQ(job_step_text(q.state()), std::string("1 of 3: Saving the models (1 of 4 models)"));
    CHECK_EQ(job_fraction(q.state()), 0.25f);
    for (int i = 0; i < 9; ++i) q.add_done();
    CHECK_EQ(job_fraction(q.state()), 1.0f);
    q.next("Baking the sky");
    CHECK(job_fraction(q.state()) < 0);   // a new step starts without the old count
    q.last("Making the FBX");
    CHECK_EQ(job_step_text(q.state()), std::string("3 of 3: Making the FBX"));
    q.next("One more");
    CHECK_EQ(job_step_text(q.state()), std::string("4 of 4: One more"));   // never "4 of 3"
}

CM_TEST(job_progress, a_plan_counts_from_the_step_on_show) {
    JobProgress p;
    p.next("Opening the game file");
    p.plan(2);
    p.next("Saving the NPC");
    CHECK_EQ(job_step_text(p.state()), std::string("2 of 3: Saving the NPC"));
}

CM_TEST(job_progress, last_skips_steps_that_were_not_needed) {
    JobProgress p;
    p.plan(5);
    p.next("a");
    p.last("z");
    CHECK_EQ(job_step_text(p.state()), std::string("5 of 5: z"));
}

CM_TEST(job_progress, time) {
    CHECK_EQ(job_time_text(-1), std::string("0:00"));
    CHECK_EQ(job_time_text(7.9), std::string("0:07"));
    CHECK_EQ(job_time_text(750), std::string("12:30"));
    CHECK_EQ(job_time_text(3723), std::string("1:02:03"));
}

CM_TEST(job_progress, cancel_uses_the_given_flag) {
    std::atomic<bool> flag{false};
    JobProgress p(&flag);
    CHECK(p.cancel_flag() == &flag);
    p.cancel();
    CHECK(flag.load());
    CHECK(p.cancelled());
    JobProgress own;
    CHECK_FALSE(own.cancelled());
    own.cancel();
    CHECK(own.cancel_flag()->load());
}
