/// @file
/// @brief The shell's search for similar models (castlemist/ui/shell_similar.h), without an index.

#include "test_framework.h"

#include "castlemist/ui/shell_similar.h"

#include <chrono>
#include <thread>

namespace cm = castlemist::ui::shell;
using castlemist::extract::SimilarAnswer;
using castlemist::extract::SimilarKind;

CM_TEST(shell_similar, the_title_counts_alike_models_and_skeletons_apart) {
    SimilarAnswer a;
    a.state = SimilarAnswer::OldIndex;
    a.why = "Update it.";
    CHECK(cm::similar_title(a) == "Update it.");
    a.state = SimilarAnswer::Ready;
    CHECK(cm::similar_title(a) == "No other model looks like this one.");
    a.models.resize(1);
    a.found[static_cast<size_t>(SimilarKind::Recolour)] = a.total = 1;
    CHECK(cm::similar_title(a) == "1 similar model.");
    a.found[static_cast<size_t>(SimilarKind::SameSkeleton)] = 1200;
    a.total = 1201;
    a.models.resize(500);
    CHECK(cm::similar_title(a) == "1 similar model. 1,200 more have the same skeleton. The closest 500 are listed.");
    a.found[static_cast<size_t>(SimilarKind::Recolour)] = 0;
    a.found[static_cast<size_t>(SimilarKind::SameSkeleton)] = a.total = 1;
    a.models.resize(1);
    CHECK(cm::similar_title(a) == "No other model looks like this one. 1 has the same skeleton.");
}

CM_TEST(shell_similar, the_list_comes_into_view_for_the_model_that_was_asked_for) {
    cm::SimilarJump j;
    CHECK_FALSE(j.arrived(1));
    CHECK_FALSE(j.ask(1, 1));   // on show already
    CHECK_FALSE(j.arrived(2));
    CHECK(j.arrived(1));
    CHECK_FALSE(j.arrived(1));   // once
    // 1 is on show and 2 loads when 1 is asked for: 1 is opened again, and what 2 still
    // reports does not end the jump.
    CHECK(j.ask(1, 2));
    CHECK_FALSE(j.arrived(1));   // the old list of 1
    j.entry_opened(2);
    j.entry_opened(1);
    CHECK(j.arrived(1));
    // The user goes on to 3 before 1 has loaded.
    CHECK(j.ask(1, 2));
    j.entry_opened(1);
    j.entry_opened(3);
    CHECK_FALSE(j.arrived(1));
    // A loose file, or another archive.
    CHECK(j.ask(1, 0));
    j.entry_opened(0);
    CHECK_FALSE(j.arrived(1));
}

CM_TEST(shell_similar, only_the_last_model_asked_for_is_answered) {
    cm::SimilarSearch s;
    CHECK_FALSE(s.take());
    for (uint32_t base = 1; base <= 50; ++base) s.ask(base);
    std::optional<cm::SimilarFound> f;
    for (int i = 0; i < 1000 && !(f = s.take()); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    CHECK(f && f->base_id == 50);
    CHECK(f && f->answer.state == SimilarAnswer::NoIndex && !f->answer.why.empty());   // no index is open here
    CHECK_FALSE(s.take());
    s.ask(0);   // nothing on show
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CHECK_FALSE(s.take());
}
