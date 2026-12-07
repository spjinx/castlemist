/// @file
/// @brief File > Build Index DB's texts and decisions: the status bar through every
///        phase, the close prompt and the recovery offer.

#include "test_framework.h"

#include "detail/index_build.h"

#include <string>

using namespace castlemist::ui;
using castlemist::db::BuildPhase;
using castlemist::db::BuildProgress;
using castlemist::db::PendingIndex;

namespace {

bool has(const std::wstring& s, const wchar_t* part) { return s.find(part) != std::wstring::npos; }

BuildProgress at(BuildPhase phase, size_t done = 0, size_t total = 0) {
    BuildProgress p;
    p.phase = phase;
    p.loading_mft = phase == BuildPhase::LoadingMft;
    p.publishing = phase >= BuildPhase::Checking;
    p.total = 820774;
    p.processed = phase == BuildPhase::Reading ? done : p.total;
    p.step = done;
    p.steps = total;
    return p;
}

} // namespace

// The report: the status bar stayed on "100%" after the last entry while the build was
// still checking and publishing. Each phase now has its own words.
CM_TEST(index_build_ui, the_status_bar_names_every_phase) {
    const std::wstring loading = index_progress_text(at(BuildPhase::LoadingMft));
    CHECK(has(loading, L"loading the archive"));
    const std::wstring reading = index_progress_text(at(BuildPhase::Reading, 410387));
    CHECK(has(reading, L"reading entries 410387 / 820774 (50%)"));
    CHECK(has(reading, L"to cancel"));

    // All entries read is not the end: it says so, with the check's own count.
    const std::wstring checking = index_progress_text(at(BuildPhase::Checking, 500, 2000));
    CHECK(has(checking, L"all entries read"));
    CHECK(has(checking, L"checking the index 500 / 2000 (25%)"));
    CHECK_FALSE(has(checking, L"820774"));
    CHECK(has(index_progress_text(at(BuildPhase::Checking)), L"checking the index..."));

    CHECK(has(index_progress_text(at(BuildPhase::Finalizing)), L"finishing the index file"));
    CHECK(has(index_progress_text(at(BuildPhase::Publishing)), L"publishing the new index"));
    // Past the rename's cutoff a cancel is not offered as if it were the scan.
    CHECK_FALSE(has(index_progress_text(at(BuildPhase::Publishing)), L"to cancel"));
}

CM_TEST(index_build_ui, the_latest_progress_is_what_the_window_reads) {
    set_index_progress(at(BuildPhase::Checking, 7, 9));
    const BuildProgress p = index_progress();
    CHECK(p.phase == BuildPhase::Checking);
    CHECK_EQ(p.step, size_t{7});
    CHECK_EQ(p.steps, size_t{9});
    set_index_progress(BuildProgress{});
}

CM_TEST(index_build_ui, closing_during_a_build_says_when_it_stops_and_how_to_resume) {
    const std::wstring db = L"C:\\castlemist\\dumps\\index\\gw2_index.db";
    for (BuildPhase phase : {BuildPhase::LoadingMft, BuildPhase::Reading, BuildPhase::Checking,
                             BuildPhase::Finalizing, BuildPhase::Publishing}) {
        const auto question = index_close_question(phase, db);
        CHECK(has(question, L"safe point"));
        CHECK(has(question, L"gw2_index.db.working"));
        CHECK(has(question, L"File > Build Index DB"));
    }
}

CM_TEST(index_build_ui, the_publish_offer_names_the_candidate_destination_and_archive) {
    PendingIndex p;
    p.kind = PendingIndex::Kind::Complete;
    p.working_path = "E:\\x\\gw2_index.db.working";
    p.dat_path = "E:\\game\\Gw2.dat";
    const std::wstring q = index_publish_offer(p, L"E:\\x\\gw2_index.db");
    CHECK(has(q, L"E:\\x\\gw2_index.db.working"));
    CHECK(has(q, L"Publish it as\nE:\\x\\gw2_index.db"));
    CHECK(has(q, L"E:\\game\\Gw2.dat"));
    CHECK(has(q, L"checks the archive's file table"));
}
