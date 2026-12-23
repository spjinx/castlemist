// castlemist/ui/export_jobs.h: which exports the windows show.
#include "castlemist/ui/export_jobs.h"

#include "test_framework.h"

#include <stdexcept>

using namespace castlemist::ui;

CM_TEST(export_jobs, shown_until_finished) {
    CHECK(export_job_views().empty());
    const ExportJob a = begin_export_job(ExportOwner::Main, "VRChat export: A", true);
    const ExportJob b = begin_export_job(ExportOwner::Npc, "NPC export: B", false);
    a->plan(2);
    a->next("Saving");
    a->count(1, 2, "files");
    auto v = export_job_views();
    CHECK_EQ(v.size(), size_t(2));
    CHECK_EQ(v[0].title, std::string("VRChat export: A"));
    CHECK_EQ(v[0].step, std::string("1 of 2: Saving (1 of 2 files)"));
    CHECK_EQ(v[0].progress, 0.5f);
    CHECK_EQ(v[0].time, std::string("0:00"));
    CHECK(v[0].can_cancel && !v[1].can_cancel);
    CHECK_EQ(export_job_views(ExportOwner::Npc).size(), size_t(1));
    CHECK(export_job_views(ExportOwner::Armor).empty());

    cancel_export_job(v[1].id);   // has no Cancel
    CHECK_FALSE(b->cancelled());
    cancel_export_job(v[0].id);
    CHECK(a->cancelled());
    v = export_job_views(ExportOwner::Main);
    CHECK(v[0].stopping);
    CHECK_EQ(v[0].step, std::string("Stopping..."));
    CHECK(v[0].progress < 0);

    a->finish();
    CHECK_EQ(export_job_views().size(), size_t(1));
    b->finish();
    CHECK(export_job_views().empty());
}

// An export that ends without finish() (it threw, its window closed) leaves no bar.
CM_TEST(export_jobs, a_lost_job_leaves_the_list) {
    try {
        const ExportJob j = begin_export_job(ExportOwner::Main, "x", true);
        CHECK_EQ(export_job_views().size(), size_t(1));
        throw std::runtime_error("disk full");
    } catch (const std::exception&) {
    }
    CHECK(export_job_views().empty());
}
