/// @file
/// @brief File > Build Index DB's texts and decisions: the status bar through every
///        phase, the close prompt and the recovery offer.

#include "test_framework.h"

#include "detail/index_build.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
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

// The status bar once stayed on "100%" after the last entry while the build was still checking
// and publishing. It speaks of the whole time now.
CM_TEST(index_build_ui, the_status_bar_names_every_phase) {
    const IndexClock none;
    const auto text = [&](BuildPhase phase, bool update = true, bool hint = false) {
        return index_progress_text(at(phase), none, update, hint);
    };
    CHECK(text(BuildPhase::LoadingMft) == L"Updating the index: getting ready...");
    CHECK(text(BuildPhase::Preparing) == L"Updating the index: getting ready...");
    CHECK(text(BuildPhase::Reading) == L"Updating the index: reading the game's files...");
    CHECK(text(BuildPhase::Checking, false) == L"Building the index: checking it...");
    CHECK(text(BuildPhase::Publishing) == L"Updating the index: putting the new one in its place...");
    // The classic window has no Stop button, so it says how. Not when it is too late to stop.
    CHECK(has(text(BuildPhase::Reading, false, true), L"File > Build Index to stop"));
    CHECK_FALSE(has(text(BuildPhase::Publishing, false, true), L"to stop"));
}

// 10 s to get ready, 60 s of reading, then 12 s to check and publish.
CM_TEST(index_build_ui, the_time_left_covers_the_steps_after_the_reading) {
    IndexClock c;
    c.start(100);
    BuildProgress p = at(BuildPhase::LoadingMft);
    p.total = 1000;
    c.heard(p, 101);
    p.phase = BuildPhase::Preparing;
    c.heard(p, 104);
    CHECK(c.part() < 0);
    CHECK(c.seconds_left() < 0);
    p.phase = BuildPhase::Reading;
    p.work_total = 6000;
    c.heard(p, 110);
    p.work = 100;
    c.heard(p, 111);
    CHECK(c.part() < 0);   // too early to tell
    p.work = 3000;
    c.heard(p, 140);
    CHECK_EQ(std::lround(c.seconds_left()), 42L);
    CHECK_EQ(std::lround(c.part() * 100), 49L);   // 40 of 82 s
    CHECK(index_progress_text(p, c, true, false) == L"Updating the index: 48%, less than a minute left");
    // Slower for a while: the bar does not go back.
    const float was = c.part();
    p.work = 3001;
    c.heard(p, 150);
    CHECK(c.part() >= was);
    // Every file is read, and it is not at the end.
    p.phase = BuildPhase::Checking;
    c.heard(p, 170);
    CHECK_EQ(std::lround(c.seconds_left()), 12L);
    CHECK(c.part() < 0.9f);
    // The last steps take longer than thought: never done, never back.
    c.heard(p, 190);
    CHECK_EQ(std::lround(c.seconds_left()), 1L);
    CHECK(c.part() <= 0.99f);
    p.phase = BuildPhase::Publishing;
    c.heard(p, 200);
    CHECK(c.part() <= 0.99f);
    CHECK(c.part() >= was);
}

// Nothing changed in the game: it goes from getting ready to checking.
CM_TEST(index_build_ui, the_time_left_is_known_without_any_reading) {
    IndexClock c;
    c.start(0);
    BuildProgress p = at(BuildPhase::Checking);
    p.total = 1000;
    c.heard(p, 10);
    CHECK_EQ(std::lround(c.seconds_left()), 12L);
    // Ready at once, as after a stop: the check of a whole archive takes its time all the same.
    c.start(0);
    p.total = 800000;
    c.heard(p, 1);
    CHECK_EQ(std::lround(c.seconds_left()), 24L);
}

CM_TEST(index_build_ui, the_time_left_reads_as_people_say_it) {
    CHECK(time_left_text(5) == L"less than a minute left");
    CHECK(time_left_text(60) == L"about a minute left");
    CHECK(time_left_text(89) == L"about a minute left");
    CHECK(time_left_text(170) == L"about 3 minutes left");
}

// Where the index cannot be replaced in its place, the save window comes and says why.
CM_TEST(index_build_ui, an_update_knows_when_its_place_cannot_be_written) {
    const std::filesystem::path dir = std::filesystem::absolute("cm_index_place");
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::filesystem::path db = dir / "gw2_index.db";
    std::ofstream(db) << "index";
    CHECK(index_place_trouble(db.wstring()).empty());
    // The try leaves nothing behind.
    CHECK_EQ(std::distance(std::filesystem::directory_iterator(dir), std::filesystem::directory_iterator()), std::ptrdiff_t{1});
    CHECK(has(index_place_trouble((dir / "gone" / "gw2_index.db").wstring()), L"cannot write in the folder of your index"));
    CHECK(SetFileAttributesW(db.c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(has(index_place_trouble(db.wstring()), L"read-only"));
    SetFileAttributesW(db.c_str(), FILE_ATTRIBUTE_NORMAL);
    std::filesystem::remove_all(dir);
}

CM_TEST(index_build_ui, an_update_says_how_much_room_it_needs) {
    CHECK(index_room_trouble(L"E:\\x\\gw2_index.db", 1000, 1000).empty());
    const std::wstring s = index_room_trouble(L"E:\\x\\gw2_index.db", 1'050'000'000, 300'000'000);
    CHECK(has(s, L"needs 1.1 GB of free space on E:, and there is 0.3 GB"));
    CHECK(has(s, L"Your index stays as it is"));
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
