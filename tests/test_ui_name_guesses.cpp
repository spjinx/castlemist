/// @file
/// @brief The guessed-name worker and store (detail/name_guess_worker.h), review R23
///        H2, M3, M4, M5 and M6: lifetime, publication, notification and the bounded
///        cache, driven through the worker's seams. No sleeps decide an outcome:
///        every wait is on a condition with a timeout, and a timeout fails the check.

#include "test_framework.h"

#include "detail/name_guess_worker.h"
#include "name_guess_fixture.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

using namespace castlemist::ui::guess;
namespace tg = castlemist::test_guess;

namespace {

constexpr auto kWait = std::chrono::seconds(10);

// A one-way flag a thread can wait for.
class Latch {
public:
    void open() {
        std::lock_guard<std::mutex> l(m_);
        open_ = true;
        cv_.notify_all();
    }
    bool wait() {
        std::unique_lock<std::mutex> l(m_);
        return cv_.wait_for(l, kWait, [&] { return open_; });
    }
    bool is_open() {
        std::lock_guard<std::mutex> l(m_);
        return open_;
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    bool open_ = false;
};

// Counts posts and lets a test wait for the n-th.
class Posts {
public:
    explicit Posts(int fail_first = 0) : fail_first_(fail_first) {}
    GuessWorker::Notify notify() {
        return [this] {
            std::lock_guard<std::mutex> l(m_);
            ++calls_;
            cv_.notify_all();
            return calls_ > fail_first_;
        };
    }
    bool wait_calls(int n) {
        std::unique_lock<std::mutex> l(m_);
        return cv_.wait_for(l, kWait, [&] { return calls_ >= n; });
    }
    int calls() {
        std::lock_guard<std::mutex> l(m_);
        return calls_;
    }

private:
    std::mutex m_;
    std::condition_variable cv_;
    int calls_ = 0;
    int fail_first_;
};

GuessJob job(uint32_t base_id, uint64_t gen = 1) {
    GuessJob j;
    j.base_id = base_id;
    j.generation = gen;
    return j;
}

GuessResult ok_result(const GuessJob& j, const char* text) {
    GuessResult r;
    r.base_id = j.base_id;
    r.status = castlemist::extract::GuessRead::Ok;
    r.guess.source = castlemist::extract::GuessSource::ArtistLabel;
    r.guess.text = text;
    return r;
}

// Waits until take() has returned `n` results in all (or the time is up).
std::vector<GuessResult> take_n(GuessWorker& w, Posts& posts, size_t n) {
    std::vector<GuessResult> all;
    for (int round = 1; all.size() < n && round < 1000; ++round) {
        if (!posts.wait_calls(round)) break;
        for (GuessResult& r : w.take()) all.push_back(std::move(r));
    }
    return all;
}

} // namespace

// ---- H2: lifetime

CM_TEST(name_guess_worker, close_during_a_blocked_read_cancels_and_joins) {
    Latch entered, saw_cancel;
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>& cancel) {
        entered.open();
        // A read that only ends when told to (the bounded read checks between steps).
        for (auto until = std::chrono::steady_clock::now() + kWait; std::chrono::steady_clock::now() < until;)
            if (cancel.load()) {
                saw_cancel.open();
                break;
            }
        GuessResult r = ok_result(j, "late");
        r.status = castlemist::extract::GuessRead::Cancelled;
        return r;
    });
    Posts posts;
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    CHECK(w.submit(job(1), dropped));
    CHECK(w.submit(job(2), dropped));  // still queued when the window closes
    CHECK(entered.wait());
    w.shutdown();                       // returns only once the thread has ended
    CHECK(saw_cancel.is_open());
    CHECK(!w.thread_alive());
    CHECK_EQ(w.queued(), size_t(0));
    CHECK(w.take().empty());            // the cancelled read was not published
    CHECK_EQ(posts.calls(), 0);         // and nothing was posted to the closed window
    CHECK(!w.submit(job(3), dropped));  // no work after shutdown
    w.shutdown();                       // idempotent
}

CM_TEST(name_guess_worker, archive_replaced_while_a_result_is_being_published) {
    Latch read_done;
    GuessWorker* wp = nullptr;
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>&) { return ok_result(j, "old archive"); });
    wp = &w;
    // The archive changes between the read and its publication.
    w.before_publish = [&] {
        wp->invalidate(2);
        read_done.open();
    };
    Posts posts;
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    CHECK(w.submit(job(7, 1), dropped));
    CHECK(read_done.wait());
    w.shutdown();
    CHECK(w.take().empty());
    CHECK_EQ(posts.calls(), 0);
}

CM_TEST(name_guess_worker, archive_replaced_after_publication_drops_the_pending_result) {
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>&) { return ok_result(j, "old"); });
    Posts posts;
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    CHECK(w.submit(job(7, 1), dropped));
    CHECK(posts.wait_calls(1));
    w.invalidate(2);
    CHECK(w.take().empty());
    // The new epoch's result is still posted: the reset posted flag does not swallow it.
    CHECK(w.submit(job(8, 2), dropped));
    CHECK(posts.wait_calls(2));
    std::vector<GuessResult> r = w.take();
    CHECK_EQ(r.size(), size_t(1));
    if (!r.empty()) CHECK_EQ(r[0].base_id, uint32_t(8));
    w.shutdown();
}

CM_TEST(name_guess_worker, a_read_that_throws_is_a_failed_result_not_a_crash) {
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>&) -> GuessResult {
        if (j.base_id == 1) throw std::runtime_error("boom");
        if (j.base_id == 2) throw 42;
        return ok_result(j, "fine");
    });
    Posts posts;
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    CHECK(w.submit(job(1), dropped));
    std::vector<GuessResult> r = take_n(w, posts, 1);
    CHECK(w.submit(job(2), dropped));
    for (GuessResult& x : take_n(w, posts, 1)) r.push_back(std::move(x));
    CHECK(w.submit(job(3), dropped));
    for (GuessResult& x : take_n(w, posts, 1)) r.push_back(std::move(x));
    CHECK_EQ(r.size(), size_t(3));
    for (const GuessResult& x : r) {
        if (x.base_id == 3)
            CHECK(x.status == castlemist::extract::GuessRead::Ok);
        else
            CHECK(x.status == castlemist::extract::GuessRead::ReadFailed);
    }
    w.shutdown();
}

CM_TEST(name_guess_worker, thread_creation_failure_rolls_back) {
    bool fail = true;
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>&) { return ok_result(j, "x"); }, {},
                  [&](std::function<void()> f) -> std::thread {
                      if (fail) throw std::system_error(std::make_error_code(std::errc::resource_unavailable_try_again));
                      return std::thread(std::move(f));
                  });
    Posts posts;
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    CHECK(!w.submit(job(1), dropped));
    CHECK_EQ(w.queued(), size_t(0));
    CHECK(!w.thread_alive());
    fail = false;
    CHECK(w.submit(job(2), dropped));
    std::vector<GuessResult> r = take_n(w, posts, 1);
    CHECK_EQ(r.size(), size_t(1));
    if (!r.empty()) CHECK_EQ(r[0].base_id, uint32_t(2));
    w.shutdown();
}

// ---- M3: notification and pending results

CM_TEST(name_guess_worker, a_failed_post_is_retried) {
    GuessWorker::Limits lim;
    lim.retry = std::chrono::milliseconds(5);
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>&) { return ok_result(j, "x"); }, lim);
    Posts posts(3);  // the first three posts fail (a full message queue)
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    CHECK(w.submit(job(1), dropped));
    CHECK(posts.wait_calls(4));  // retried without any new result to trigger it
    std::vector<GuessResult> r = w.take();
    CHECK_EQ(r.size(), size_t(1));
    w.shutdown();
}

CM_TEST(name_guess_worker, pending_results_are_bounded) {
    GuessWorker::Limits lim;
    lim.max_results = 2;
    std::mutex m;
    std::condition_variable cv;
    int reads = 0;
    GuessWorker w(
        [&](const GuessJob& j, const std::atomic<bool>&) {
            std::lock_guard<std::mutex> l(m);
            ++reads;
            cv.notify_all();
            return ok_result(j, "x");
        },
        lim);
    Posts posts;
    w.set_notify(posts.notify());
    std::vector<GuessJob> dropped;
    for (uint32_t i = 1; i <= 5; ++i) CHECK(w.submit(job(i), dropped));
    {
        std::unique_lock<std::mutex> l(m);
        CHECK(cv.wait_for(l, kWait, [&] { return reads >= 2; }));
        // With 2 results waiting, the thread holds still: no third read.
        CHECK(!cv.wait_for(l, std::chrono::milliseconds(200), [&] { return reads > 2; }));
    }
    std::vector<GuessResult> all = w.take();
    CHECK_EQ(all.size(), size_t(2));
    for (int round = 0; all.size() < 5 && round < 100; ++round) {
        std::unique_lock<std::mutex> l(m);
        cv.wait_for(l, std::chrono::milliseconds(50), [&] { return reads >= 5; });
        l.unlock();
        for (GuessResult& r : w.take()) all.push_back(std::move(r));
    }
    CHECK_EQ(all.size(), size_t(5));
    w.shutdown();
}

CM_TEST(name_guess_worker, a_full_queue_drops_the_oldest_and_says_which) {
    GuessWorker::Limits lim;
    lim.max_jobs = 2;
    Latch entered, release;
    GuessWorker w(
        [&](const GuessJob& j, const std::atomic<bool>&) {
            entered.open();
            release.wait();
            return ok_result(j, "x");
        },
        lim);
    std::vector<GuessJob> dropped;
    CHECK(w.submit(job(1), dropped));  // taken by the thread
    CHECK(entered.wait());
    for (uint32_t i = 2; i <= 5; ++i) CHECK(w.submit(job(i), dropped));
    CHECK_EQ(dropped.size(), size_t(2));
    if (dropped.size() == 2) {
        CHECK_EQ(dropped[0].base_id, uint32_t(2));
        CHECK_EQ(dropped[1].base_id, uint32_t(3));
    }
    release.open();
    w.shutdown();
}

CM_TEST(name_guess_worker, notify_target_cleared_means_no_post) {
    GuessWorker w([&](const GuessJob& j, const std::atomic<bool>&) { return ok_result(j, "x"); });
    Posts posts;
    w.set_notify(posts.notify());
    w.set_notify(nullptr);
    std::vector<GuessJob> dropped;
    Latch published;
    w.before_publish = [&] { published.open(); };
    CHECK(w.submit(job(1), dropped));
    CHECK(published.wait());
    w.shutdown();
    CHECK_EQ(posts.calls(), 0);
}

// ---- M4: the store

CM_TEST(name_guess_store, bounded_and_first_in_first_out) {
    GuessStore s(3, 10, 10);
    for (uint32_t i = 1; i <= 5; ++i) s.mark_queued(i);
    CHECK_EQ(s.size(), size_t(3));
    CHECK(s.find(1) == nullptr);
    CHECK(s.find(2) == nullptr);
    CHECK(s.find(5) != nullptr);
    // A result for an evicted row is not stored (the row asks again when drawn).
    GuessResult r;
    r.base_id = 1;
    r.status = castlemist::extract::GuessRead::Ok;
    r.guess.text = "crate";
    CHECK(!s.finish(r, {}));
    CHECK(s.find(1) == nullptr);
    // Failed reads are remembered as done (no retry storm), with no text.
    r.base_id = 5;
    r.status = castlemist::extract::GuessRead::Malformed;
    CHECK(s.finish(r, {}));
    CHECK(s.find(5)->done);
    CHECK(s.find(5)->text.empty());
    // Many re-stores of the same rows keep the bookkeeping bounded too.
    for (int k = 0; k < 1000; ++k) s.mark_queued(3 + (k % 3));
    CHECK_EQ(s.size(), size_t(3));
}

CM_TEST(name_guess_store, a_rig_updates_only_the_pieces_waiting_for_it) {
    GuessStore s;
    std::vector<uint32_t> wanted;
    auto want = [&](uint32_t rig) { wanted.push_back(rig); };
    auto piece = [](uint32_t base_id, uint32_t rig) {
        GuessResult r;
        r.base_id = base_id;
        r.status = castlemist::extract::GuessRead::Ok;
        r.shape.known = true;
        r.shape.meshes = 1;
        r.shape.external_rig = rig;
        castlemist::extract::NameClues c;
        c.shape = r.shape;
        r.guess = castlemist::extract::guess_model_name(c);
        return r;
    };
    s.mark_queued(10);
    s.mark_queued(11);
    s.mark_queued(12);
    CHECK(s.finish(piece(10, 500), want));
    CHECK(s.finish(piece(11, 600), want));
    GuessResult labelled;
    labelled.base_id = 12;
    labelled.status = castlemist::extract::GuessRead::Ok;
    labelled.guess.text = "Lantern";
    labelled.guess.source = castlemist::extract::GuessSource::ArtistLabel;
    CHECK(s.finish(labelled, want));
    CHECK(wanted == std::vector<uint32_t>({500, 600}));
    CHECK_EQ(s.waiters(), size_t(2));
    CHECK_EQ(s.find(10)->text, std::string("worn piece"));
    CHECK_EQ(s.rig_done(500, "female body"), size_t(1));
    CHECK_EQ(s.find(10)->text, std::string("worn piece (female body rig)"));
    CHECK_EQ(s.find(11)->text, std::string("worn piece"));  // another rig: untouched
    CHECK_EQ(s.find(12)->text, std::string("Lantern"));
    CHECK_EQ(s.waiters(), size_t(1));
    // A piece finishing after its rig is known gets the trait at once, no waiter.
    s.mark_queued(13);
    CHECK(s.finish(piece(13, 500), want));
    CHECK_EQ(s.find(13)->text, std::string("worn piece (female body rig)"));
    CHECK_EQ(s.waiters(), size_t(1));
    s.clear();
    CHECK_EQ(s.size(), size_t(0));
    CHECK_EQ(s.waiters(), size_t(0));
    CHECK(s.rig_trait(500) == nullptr);
}

namespace {
namespace ex = castlemist::extract;

// A worn piece's result, as guess_from_bytes() gives it (no trait).
GuessResult worn_piece(uint32_t base_id, uint32_t rig) {
    GuessResult r;
    r.base_id = base_id;
    r.status = ex::GuessRead::Ok;
    r.shape.known = true;
    r.shape.meshes = 1;
    r.shape.external_rig = rig;
    r.guess = with_rig_trait(r.shape, "");
    return r;
}
} // namespace

CM_TEST(name_guess_store, the_selection_wins_over_a_late_worker_result) {
    GuessStore s;
    s.mark_queued(9);
    s.rig_done(500, "male body");
    CHECK(s.select(worn_piece(9, 500), {}));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (male body rig)"));
    CHECK(!s.finish(worn_piece(9, 500), {}));  // the worker's result for the row, late
    CHECK_EQ(s.find(9)->text, std::string("worn piece (male body rig)"));
    // A dropped job of the row does not take the selection's guess with it.
    s.forget(9);
    CHECK(s.find(9) != nullptr);
}

// The selection comes first, its rig is not read yet: the row waits for the rig
// like a worker result, and gets the trait when it lands.
CM_TEST(name_guess_store, selection_first_then_the_rig_lands) {
    GuessStore s;
    std::vector<uint32_t> wanted;
    CHECK(s.select(worn_piece(9, 500), [&](uint32_t rig) { wanted.push_back(rig); }));
    CHECK(wanted == std::vector<uint32_t>({500}));
    CHECK_EQ(s.find(9)->text, std::string("worn piece"));
    CHECK_EQ(s.waiters(), size_t(1));
    CHECK_EQ(s.rig_done(500, "female body"), size_t(1));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (female body rig)"));
    // Selected again (another preview of it): the known trait applies at once.
    CHECK(!s.select(worn_piece(9, 500), {}));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (female body rig)"));
}

// The row already has the trait (its rig was read, then the rig cache let it go),
// the selection cannot have it yet: the row keeps it.
CM_TEST(name_guess_store, a_selection_without_the_trait_keeps_the_rows) {
    GuessStore s(8192, 2048, 1);  // one rig: reading a second forgets the first
    s.mark_queued(9);
    s.rig_done(500, "female body");
    CHECK(s.finish(worn_piece(9, 500), {}));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (female body rig)"));
    s.rig_done(600, "male body");
    CHECK(s.rig_trait(500) == nullptr);
    std::vector<uint32_t> wanted;
    CHECK(!s.select(worn_piece(9, 500), [&](uint32_t rig) { wanted.push_back(rig); }));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (female body rig)"));
    CHECK(wanted == std::vector<uint32_t>({500}));  // the rig is still asked for
    // A failed read of the selection changes nothing either.
    GuessResult bad = worn_piece(9, 500);
    bad.status = ex::GuessRead::Malformed;
    CHECK(!s.select(bad, {}));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (female body rig)"));
}

// The row waits for its rig, whose job was dropped from the queue: selecting the
// row keeps its guess and asks for the rig again.
CM_TEST(name_guess_store, selecting_a_waiting_row_asks_for_its_rig_again) {
    GuessStore s;
    std::vector<uint32_t> wanted;
    auto want = [&](uint32_t rig) { wanted.push_back(rig); };
    s.mark_queued(9);
    CHECK(s.finish(worn_piece(9, 500), want));
    s.set_rig_pending(500, true);
    s.set_rig_pending(500, false);  // the rig job was dropped
    CHECK(!s.select(worn_piece(9, 500), want));
    CHECK(wanted == std::vector<uint32_t>({500, 500}));
    CHECK_EQ(s.find(9)->text, std::string("worn piece"));
    CHECK_EQ(s.rig_done(500, "female body"), size_t(1));
    CHECK_EQ(s.find(9)->text, std::string("worn piece (female body rig)"));
}

// ---- M5: the worker and the selection read the same clues

CM_TEST(name_guess_worker, worker_and_selection_agree_on_shared_and_absent_slots) {
    tg::ModelSpec m;
    auto mesh = [](const char* name, const char* material, uint32_t slot) {
        tg::MeshSpec s;
        s.mesh_name = name;
        s.material_name = material;
        s.material_index = slot;
        return s;
    };
    // Shared slot: the first label of slot 0 is generic, the second names the thing.
    m.meshes = {mesh("polysurface", "AmatShader1", 0), mesh("polysurface", "KiteCityBoat_02:Plank", 0)};
    std::vector<uint8_t> shared = tg::ModlBuilder::build(m);
    // Absent slot: a named mesh whose material slot the model does not have.
    m.meshes = {mesh("polysurface", "AmatShader1", 0), mesh("ballooncrate", "", 7)};
    std::vector<uint8_t> absent = tg::ModlBuilder::build(m);
    // A worn piece: its trait comes from the rig's read, for both paths.
    m.meshes = {mesh("polysurface", "AmatShader2", 0)};
    m.skel = true;
    m.external_rig = 21551;
    std::vector<uint8_t> worn = tg::ModlBuilder::build(m);
    // The rig itself, read the way the worker reads a rig job.
    tg::ModelSpec rig;
    rig.meshes = {mesh("body", "", 0)};
    rig.skel = true;
    rig.bones = {"bone:Pelvis", "bone:Beard01"};
    const std::vector<uint8_t> rig_bytes = tg::ModlBuilder::build(rig);
    // A weapon: the trait comes from the model's own attach points, in the same read.
    tg::ModelSpec w;
    w.meshes = {mesh("polysurface", "AmatShader1", 0)};
    w.skel = true;
    w.bones = {"actionpoint:FXTip", "actionpoint:RGripHand", "actionpoint:LStowHip", "actionpoint:RStowHip"};
    std::vector<uint8_t> weapon = tg::ModlBuilder::build(w);
    // A weapon with a poor label, which outranks the shape: the trait stands beside it.
    w.meshes = {mesh("replace", "AmatShader1", 0)};
    std::vector<uint8_t> labelled_weapon = tg::ModlBuilder::build(w);
    // A back item: CStowBack alone.
    w.meshes = {mesh("polysurface", "AmatShader1", 0)};
    w.bones = {"actionpoint:FXTip", "actionpoint:CStowBack"};
    std::vector<uint8_t> back_item = tg::ModlBuilder::build(w);

    auto tpl = std::make_shared<const nlohmann::json>(tg::mini_template());
    std::string trait;
    CHECK(ex::read_guess_rig_trait(rig_bytes, *tpl, trait) == ex::GuessRead::Ok);
    CHECK_EQ(trait, std::string("male body"));

    // The worker's job reader and the selection, on the same bytes.
    for (const auto* bytes : {&shared, &absent, &worn, &weapon, &labelled_weapon, &back_item}) {
        const GuessResult worker = guess_from_bytes(7, *bytes, *tpl);
        CHECK(worker.status == ex::GuessRead::Ok);
        GuessStore list;  // the worker's result reaches the list
        list.mark_queued(7);
        std::vector<uint32_t> wanted;
        CHECK(list.finish(worker, [&](uint32_t r) { wanted.push_back(r); }));
        GuessStore sel;  // the selection's
        CHECK(sel.select(guess_from_bytes(7, *bytes, *tpl), {}));
        if (bytes == &worn) {
            CHECK(wanted == std::vector<uint32_t>({21551}));
            list.rig_done(21551, trait);
            sel.rig_done(21551, trait);
            CHECK_EQ(list.find(7)->text, std::string("worn piece (male body rig)"));
        } else {
            CHECK(wanted.empty());
            CHECK(worker.shape.external_rig == 0);
        }
        CHECK_EQ(sel.find(7)->text, list.find(7)->text);
        CHECK(sel.find(7)->source == list.find(7)->source);
    }
    CHECK_EQ(guess_from_bytes(1, shared, *tpl).guess.text, std::string("Kite City Boat"));
    CHECK_EQ(guess_from_bytes(1, absent, *tpl).guess.text, std::string("ballooncrate"));
    const GuessResult wr = guess_from_bytes(1, weapon, *tpl);
    CHECK_EQ(wr.guess.text, std::string("one-handed weapon"));
    CHECK(wr.guess.source == ex::GuessSource::Shape);
    // The index's clues rank around it as around any shape guess: none keeps it, and
    // the trait stands beside a map guess that outranks it.
    CHECK_EQ(ex::guess_with_index_clues(wr.guess, {}, {}).text, std::string("one-handed weapon"));
    CHECK_EQ(ex::guess_with_index_clues(wr.guess, {}, {ex::GuessMap{"Lion's Arch", true, 1}}).text,
             std::string("prop from Lion's Arch (one-handed weapon)"));
    const GuessResult lw = guess_from_bytes(1, labelled_weapon, *tpl);
    CHECK_EQ(lw.guess.text, std::string("replace (one-handed weapon)"));
    CHECK(lw.guess.source == ex::GuessSource::ArtistLabel);
    CHECK(lw.guess.reason.find("show a one-handed weapon") != std::string::npos);
    CHECK_EQ(guess_from_bytes(1, back_item, *tpl).guess.text, std::string("back item"));
}

// ---- M6: a job carries its epoch's template

CM_TEST(name_guess_worker, job_without_a_template_is_unsupported) {
    GuessJob j = job(1);
    std::atomic<bool> cancel{false};
    const GuessResult r = run_guess_job(j, cancel);
    CHECK(r.status == castlemist::extract::GuessRead::Unsupported);
    CHECK(r.guess.empty());
}

// ---- index clues: naming them on the UI thread, keeping them in the store

namespace {

// A tiny content map: entry -> fileIds, fileId -> objects, object -> name (absent =
// not looked up yet).
struct FakeNames {
    std::map<uint32_t, std::vector<uint32_t>> files;
    std::map<uint32_t, std::vector<std::pair<uint32_t, uint32_t>>> users;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names;
    size_t users_calls = 0, name_calls = 0;
    ClueNames seam() {
        ClueNames n;
        n.file_ids = [this](uint32_t b) {
            auto it = files.find(b);
            return it == files.end() ? std::vector<uint32_t>{} : it->second;
        };
        n.users = [this](uint32_t f) {
            ++users_calls;
            auto it = users.find(f);
            return it == users.end() ? std::vector<std::pair<uint32_t, uint32_t>>{} : it->second;
        };
        n.name = [this](uint32_t t, uint32_t id) -> std::optional<std::string> {
            ++name_calls;
            auto it = names.find({t, id});
            if (it == names.end()) return std::nullopt;
            return it->second;
        };
        n.kind = [](uint32_t t) -> const char* {
            return t == 66 ? "Skin" : t == 302 ? "Mount skin" : t == 35 ? "Item" : t == 45 ? "Map" : nullptr;
        };
        return n;
    }
};

castlemist::db::TextureShare share(uint32_t tex, uint32_t models, std::vector<uint32_t> others) {
    castlemist::db::TextureShare s;
    s.texture_file_id = tex;
    s.models = models;
    s.others = std::move(others);
    return s;
}

IndexClues asked(std::vector<castlemist::db::TextureShare> shares, std::vector<castlemist::db::MapPlacement> maps = {},
                 uint32_t total = 0) {
    IndexClues c;
    c.asked = true;
    c.shares = std::move(shares);
    c.maps = std::move(maps);
    c.map_total = total ? total : static_cast<uint32_t>(c.maps.size());
    return c;
}

// Model 20 shares texture 900 with model 21, whose file 2100 is listed by a skill (64),
// a skin (66) and an item (35) of the same name; map entry 30 (file 3000, Map object
// 50) places it.
FakeNames scene() {
    FakeNames f;
    f.files = {{21, {2100}}, {30, {3000}}, {31, {3101, 3100}}};
    f.users = {{2100, {{64, 7}, {66, 8}, {35, 9}}}, {3000, {{45, 50}}}};
    f.names = {{{64, 7}, "Fireball"}, {{66, 8}, "Warden Coat"}, {{35, 9}, "Warden Coat"}, {{45, 50}, "Lion's Arch"}};
    return f;
}

} // namespace

CM_TEST(name_guess_clues, siblings_come_from_skins_one_per_model) {
    FakeNames f = scene();
    const ResolvedClues rc = resolve_index_clues(asked({share(900, 2, {21})}), f.seam());
    CHECK_FALSE(rc.pending);
    CHECK_EQ(rc.siblings.size(), size_t(1));  // the skill never; the item is not a sibling kind
    if (!rc.siblings.empty()) {
        CHECK_EQ(rc.siblings[0].name, std::string("Warden Coat"));
        CHECK_EQ(rc.siblings[0].kind, std::string("Skin"));
        CHECK_EQ(rc.siblings[0].model, 21u);
        CHECK_EQ(rc.siblings[0].texture_file_id, 900u);
        CHECK(rc.siblings[0].users == std::vector<uint32_t>{2});
    }
    // Only a skill and an item list it: no sibling at all.
    f.users[2100] = {{64, 7}, {35, 9}};
    CHECK(resolve_index_clues(asked({share(900, 2, {21})}), f.seam()).siblings.empty());
    // Not asked (an index without clue tables, or no answer): nothing.
    IndexClues none = asked({share(900, 2, {21})});
    none.asked = false;
    const ResolvedClues empty = resolve_index_clues(none, scene().seam());
    CHECK(empty.siblings.empty() && empty.maps.empty() && !empty.pending);
}

// Review R25 M3: a candidate is a model. Two shares with one model are one candidate
// sharing two entries; two models sharing one entry each are two candidates.
CM_TEST(name_guess_clues, candidates_are_models_with_the_entries_they_share) {
    FakeNames f;
    f.files = {{21, {2100}}, {22, {2200}}};
    f.users = {{2100, {{66, 8}}}, {2200, {{66, 9}}}};
    f.names = {{{66, 8}, "Same Name"}, {{66, 9}, "Same Name"}};
    ResolvedClues rc = resolve_index_clues(asked({share(900, 3, {21, 22}), share(901, 2, {21})}), f.seam());
    CHECK_EQ(rc.siblings.size(), size_t(2));
    if (rc.siblings.size() == 2) {
        CHECK_EQ(rc.siblings[0].model, 21u);
        CHECK(rc.siblings[0].users == (std::vector<uint32_t>{3, 2}));
        CHECK_EQ(rc.siblings[0].texture_file_id, 901u);  // the rarest
        CHECK_EQ(rc.siblings[1].model, 22u);
        CHECK(rc.siblings[1].users == std::vector<uint32_t>{3});
    }
    // The model sharing two entries is the guess, whatever the names.
    CHECK_EQ(ex::best_sibling(rc.siblings, ex::SiblingRule::AnyRare)->model, 21u);
}

// A model several skins name: the lowest (type, id) with a name; unknown lower ones are
// wanted, since they would take its place.
CM_TEST(name_guess_clues, a_model_is_named_by_its_lowest_named_object) {
    FakeNames f;
    f.files = {{21, {2101, 2100}}};
    f.users = {{2100, {{302, 1}, {66, 30}}}, {2101, {{66, 20}, {64, 1}}}};
    f.names = {{{66, 30}, "Thirty"}, {{302, 1}, "Mount One"}};
    ResolvedClues rc = resolve_index_clues(asked({share(900, 2, {21})}), f.seam());
    CHECK(rc.pending);
    CHECK(rc.wanted == (std::vector<std::pair<uint32_t, uint32_t>>{{66, 20}}));
    CHECK(rc.siblings.size() == 1 && rc.siblings[0].name == "Thirty");
    f.names[{66, 20}] = "Twenty";
    rc = resolve_index_clues(asked({share(900, 2, {21})}), f.seam());
    CHECK_FALSE(rc.pending);
    CHECK(rc.siblings.size() == 1 && rc.siblings[0].name == "Twenty");
    f.names[{66, 20}] = "";  // the API has no name for it: the next
    rc = resolve_index_clues(asked({share(900, 2, {21})}), f.seam());
    CHECK(rc.siblings.size() == 1 && rc.siblings[0].name == "Thirty");
}

// Review R25 M1: what one model's clues visit is capped -- aliases, objects per alias,
// and names wanted.
CM_TEST(name_guess_clues, the_visit_is_bounded) {
    FakeNames f;
    std::vector<uint32_t> aliases;
    for (uint32_t i = 0; i < 200; ++i) {
        aliases.push_back(5000 + i);
        auto& u = f.users[5000 + i];
        for (uint32_t k = 0; k < 300; ++k) u.push_back({66, i * 1000 + k});
    }
    std::vector<uint32_t> others;
    for (uint32_t o = 100; o < 109; ++o) {
        others.push_back(o);
        f.files[o] = aliases;
    }
    std::vector<castlemist::db::TextureShare> shares;
    for (uint32_t t = 0; t < 32; ++t) shares.push_back(share(900 + t, 10, others));
    const ResolvedClues rc = resolve_index_clues(asked(shares), f.seam());
    CHECK(rc.pending);
    CHECK(rc.wanted.size() <= kMaxWantedNames);
    CHECK(f.users_calls <= others.size() * kMaxAliasesVisited);
    CHECK(f.name_calls <= others.size() * kMaxAliasesVisited * kMaxUsersVisited);
}

CM_TEST(name_guess_clues, names_not_known_yet_are_wanted_once_and_pending) {
    FakeNames f = scene();
    f.names.erase({66, 8});
    f.names.erase({45, 50});
    const ResolvedClues rc =
        resolve_index_clues(asked({share(900, 2, {21}), share(901, 3, {21})}, {{30, 4}}), f.seam());
    CHECK(rc.pending);
    CHECK_FALSE(rc.waiting_for_map);
    CHECK(rc.wanted == (std::vector<std::pair<uint32_t, uint32_t>>{{45, 50}, {66, 8}}));
    // Meanwhile: no sibling (its only skin is unnamed yet), and the map as a stand-in.
    CHECK(rc.siblings.empty());
    CHECK_EQ(rc.maps.size(), size_t(1));
    if (!rc.maps.empty()) {
        CHECK_EQ(rc.maps[0].name, std::string("map file 3000"));
        CHECK_FALSE(rc.maps[0].named);
        CHECK_EQ(rc.maps[0].placements, 4u);
    }
}

// No content map yet: nothing is known, so the clues wait for it (pending) and the maps
// show as stand-ins meanwhile.
CM_TEST(name_guess_clues, without_the_content_map_clues_wait) {
    FakeNames f;
    f.files = {{30, {3000}}};
    ClueNames n = f.seam();
    n.ready = false;
    const ResolvedClues rc = resolve_index_clues(asked({share(900, 2, {21})}, {{30, 2}}), n);
    CHECK(rc.pending);
    CHECK(rc.waiting_for_map);
    CHECK(rc.wanted.empty());
    CHECK(rc.siblings.empty());
    CHECK(rc.maps.size() == 1 && rc.maps[0].name == "map file 3000");
}

CM_TEST(name_guess_clues, maps_are_named_by_their_map_object_or_stand_in) {
    FakeNames f = scene();
    IndexClues c = asked({}, {{30, 2}, {31, 1}, {99, 1}}, 7);
    c.map_total_capped = true;
    const ResolvedClues rc = resolve_index_clues(c, f.seam());
    CHECK_FALSE(rc.pending);
    CHECK_EQ(rc.map_total, 7u);
    CHECK(rc.map_total_capped);
    CHECK_EQ(rc.maps.size(), size_t(3));
    if (rc.maps.size() == 3) {
        CHECK_EQ(rc.maps[0].name, std::string("Lion's Arch"));
        CHECK(rc.maps[0].named);
        CHECK_EQ(rc.maps[0].map_id, 50u);
        CHECK_EQ(rc.maps[0].entry, 30u);
        CHECK_EQ(rc.maps[1].name, std::string("map file 3100"));  // the lowest of its fileIds
        CHECK_EQ(rc.maps[1].entry, 31u);
        CHECK_EQ(rc.maps[2].name, std::string("map entry 99"));   // no fileId at all
    }
    // An object of another type listing the map file does not name it.
    f.users[3000] = {{66, 8}};
    CHECK_EQ(resolve_index_clues(asked({}, {{30, 2}}), f.seam()).maps[0].name, std::string("map file 3000"));
}

namespace {

GuessResult labelled(uint32_t base_id, const char* label, IndexClues clues = {}) {
    GuessResult r;
    r.base_id = base_id;
    r.status = ex::GuessRead::Ok;
    r.guess.text = label;
    r.guess.source = ex::GuessSource::ArtistLabel;
    r.clues = std::move(clues);
    return r;
}

} // namespace

CM_TEST(name_guess_clues, the_store_keeps_pending_clues_and_resolves_them_later) {
    GuessStore s;
    FakeNames f = scene();
    f.names.erase({66, 8});
    f.names.erase({35, 9});
    auto resolve = [&](const IndexClues& c) { return resolve_index_clues(c, f.seam()); };
    s.mark_queued(20);
    CHECK(s.finish(labelled(20, "coat", asked({share(900, 2, {21})})), {}, resolve));
    CHECK_EQ(s.find(20)->text, std::string("coat"));
    CHECK_EQ(s.pending(), size_t(1));
    CHECK_FALSE(s.retry_pending(20, resolve));  // still unknown
    f.names[{66, 8}] = "Warden Coat";
    f.names[{35, 9}] = "Warden Coat";
    CHECK(s.retry_pending(20, resolve));
    // A label with a sibling: both (owner decision on review R25 M3).
    CHECK_EQ(s.find(20)->text, std::string("coat (like: Warden Coat)"));
    CHECK(s.find(20)->source == ex::GuessSource::LabelAndSibling);
    CHECK_EQ(s.pending(), size_t(0));
    CHECK_FALSE(s.retry_pending(20, resolve));
    // Without a resolver (no index clues on show) the result is the file's own guess.
    s.mark_queued(22);
    CHECK(s.finish(labelled(22, "lamp", asked({share(900, 2, {21})})), {}));
    CHECK_EQ(s.find(22)->text, std::string("lamp"));
}

// A weapon's trait stands beside the index's clues too, in the list and the selection,
// also once a pending sibling name resolves.
CM_TEST(name_guess_clues, a_weapon_trait_stands_beside_index_clues) {
    tg::ModelSpec w;
    tg::MeshSpec m;
    m.mesh_name = "replace";
    m.material_name = "AmatShader1";
    w.meshes = {m};
    w.skel = true;
    w.bones = {"actionpoint:RGripHand", "actionpoint:RStowBack"};
    const std::vector<uint8_t> labelled = tg::ModlBuilder::build(w);
    w.meshes[0].mesh_name = "polysurface";
    const std::vector<uint8_t> bare = tg::ModlBuilder::build(w);
    const auto tpl = std::make_shared<const nlohmann::json>(tg::mini_template());

    GuessStore s;
    FakeNames f = scene();
    f.names.erase({66, 8});
    f.names.erase({35, 9});
    auto resolve = [&](const IndexClues& c) { return resolve_index_clues(c, f.seam()); };
    GuessResult lr = guess_from_bytes(20, labelled, *tpl);
    lr.clues = asked({share(900, 2, {21})});
    s.mark_queued(20);
    CHECK(s.finish(lr, {}, resolve));
    CHECK_EQ(s.find(20)->text, std::string("replace (two-handed weapon)"));
    CHECK_EQ(s.pending(), size_t(1));
    f.names[{66, 8}] = "Warden Coat";
    f.names[{35, 9}] = "Warden Coat";
    CHECK(s.retry_pending(20, resolve));
    CHECK_EQ(s.find(20)->text, std::string("replace (like: Warden Coat) (two-handed weapon)"));
    CHECK(s.find(20)->source == ex::GuessSource::LabelAndSibling);

    // No label: the shape names it, then a map outranks the shape with the trait beside it.
    GuessResult br = guess_from_bytes(21, bare, *tpl);
    CHECK_EQ(br.guess.text, std::string("two-handed weapon"));
    br.clues = asked({}, {{30, 3}});
    s.mark_queued(21);
    CHECK(s.finish(br, {}, resolve));
    CHECK_EQ(s.find(21)->text, std::string("prop from Lion's Arch (two-handed weapon)"));
    // The selection agrees.
    GuessStore sel;
    CHECK(sel.select(br, {}, resolve));
    CHECK_EQ(sel.find(21)->text, s.find(21)->text);
}

// The selected model's result arrives with its clues: a row showing a sibling keeps it;
// a rig trait landing later never replaces a sibling or map guess with the shape.
CM_TEST(name_guess_clues, a_clue_guess_is_not_downgraded_by_selection_or_rig) {
    GuessStore s;
    FakeNames f = scene();
    auto resolve = [&](const IndexClues& c) { return resolve_index_clues(c, f.seam()); };
    const IndexClues c = asked({share(900, 2, {21})});
    s.mark_queued(20);
    CHECK(s.finish(labelled(20, "coat", c), {}, resolve));
    CHECK_EQ(s.find(20)->text, std::string("coat (like: Warden Coat)"));
    CHECK_FALSE(s.select(labelled(20, "coat", c), {}, resolve));
    CHECK_EQ(s.find(20)->text, std::string("coat (like: Warden Coat)"));

    // A worn piece whose rig is unread, placed in a map: the map guess shows, and the
    // rig is not even waited for.
    GuessResult piece = worn_piece(40, 500);
    piece.clues = asked({}, {{30, 3}});
    std::vector<uint32_t> wanted;
    s.mark_queued(40);
    CHECK(s.finish(piece, [&](uint32_t rig) { wanted.push_back(rig); }, resolve));
    CHECK_EQ(s.find(40)->text, std::string("prop from Lion's Arch"));
    CHECK(wanted.empty());
    CHECK_EQ(s.rig_done(500, "female body"), size_t(0));
    CHECK_EQ(s.find(40)->text, std::string("prop from Lion's Arch"));

    // Its map's name pending: the map shows as a stand-in meanwhile (still a map guess,
    // so no rig wait), and takes the map's name once it is known.
    f.names.erase({45, 50});
    GuessResult piece2 = worn_piece(41, 600);
    piece2.clues = asked({}, {{30, 3}});
    s.mark_queued(41);
    CHECK(s.finish(piece2, [&](uint32_t rig) { wanted.push_back(rig); }, resolve));
    CHECK_EQ(s.find(41)->text, std::string("prop from map file 3000"));
    CHECK(wanted.empty());  // a map guess (a stand-in) already outranks the shape
    f.names[{45, 50}] = "Lion's Arch";
    CHECK(s.retry_pending(41, resolve));
    CHECK_EQ(s.find(41)->text, std::string("prop from Lion's Arch"));
}

// A failed read of the file with index clues: the clues still guess.
CM_TEST(name_guess_clues, clues_guess_even_when_the_file_cannot_be_read) {
    GuessStore s;
    FakeNames f = scene();
    auto resolve = [&](const IndexClues& c) { return resolve_index_clues(c, f.seam()); };
    GuessResult r;
    r.base_id = 20;
    r.status = ex::GuessRead::Malformed;
    r.clues = asked({share(900, 2, {21})});
    s.mark_queued(20);
    CHECK(s.finish(r, {}, resolve));
    CHECK_EQ(s.find(20)->text, std::string("like: Warden Coat"));
    // Selected, the same.
    GuessStore t;
    CHECK(t.select(r, {}, resolve));
    CHECK_EQ(t.find(20)->text, std::string("like: Warden Coat"));
}

// ---- the pending-names registry (review R25 M1)

CM_TEST(name_guess_clues, a_name_is_requested_once_then_after_a_backoff) {
    using Clock = ClueWaiters::Clock;
    using std::chrono::seconds;
    ClueWaiters w;
    const auto t0 = Clock::now();
    CHECK(w.wait(1, {{66, 8}, {45, 50}}, false));
    CHECK(w.wait(2, {{66, 8}}, false));
    CHECK(w.wait(3, {{66, 8}}, false));
    CHECK_EQ(w.keys(), size_t(2));
    CHECK(w.due(t0) == (std::vector<ClueWaiters::Key>{{45, 50}, {66, 8}}));
    // Repaints and sorts ask nothing again; neither do more entries waiting for them.
    for (int i = 0; i < 100; ++i) CHECK(w.due(t0 + seconds(i % 29)).empty());
    CHECK(w.wait(4, {{66, 8}}, false));
    CHECK(w.due(t0 + seconds(1)).empty());
    // The fetch failed without a word: asked again after 30 s, then after 60 s more.
    CHECK(w.next_retry().has_value());
    CHECK_EQ(w.due(t0 + seconds(31)).size(), size_t(2));
    CHECK(w.due(t0 + seconds(80)).empty());
    CHECK_EQ(w.due(t0 + seconds(92)).size(), size_t(2));
    // The backoff stops growing at 10 minutes.
    auto t = t0 + seconds(92);
    for (int i = 0; i < 12; ++i) {
        t += seconds(601);
        CHECK_EQ(w.due(t).size(), size_t(2));
    }
    // A name arrives: its entries become ready, the key is dropped; the other stays.
    w.names_arrived([](const std::vector<ClueWaiters::Key>& keys) {
        std::vector<bool> v;
        for (const auto& k : keys) v.push_back(k == ClueWaiters::Key{66, 8});
        return v;
    });
    CHECK_EQ(w.keys(), size_t(1));
    CHECK(w.has_ready());
    std::vector<uint32_t> got = w.take_ready(2);
    std::vector<uint32_t> rest = w.take_ready(10);
    got.insert(got.end(), rest.begin(), rest.end());
    std::sort(got.begin(), got.end());
    CHECK(got == (std::vector<uint32_t>{1, 2, 3, 4}));
    CHECK(w.take_ready(10).empty());
    // Forgetting the last entry waiting for a name drops the name.
    w.forget(1);
    CHECK_EQ(w.keys(), size_t(0));
    CHECK(w.wait(5, {}, true));
    CHECK(w.waiting_for_map());
    w.content_map_ready();
    CHECK(w.take_ready(10) == std::vector<uint32_t>{5});
    // Bounded.
    ClueWaiters::Limits lim;
    lim.max_bases = 2;
    lim.max_keys = 3;
    ClueWaiters small(lim);
    CHECK(small.wait(1, {{1, 1}, {1, 2}}, false));
    CHECK_FALSE(small.wait(2, {{1, 3}, {1, 4}}, false));
    CHECK(small.wait(2, {{1, 3}}, false));
    CHECK_FALSE(small.wait(3, {}, true));
}

// One request per name however many rows wait for it, and nothing resolved from the
// list's callbacks: the store's lookups never call the resolver; resolve_ready() does,
// once per ready row, a batch at a time.
CM_TEST(name_guess_clues, the_list_reads_and_the_pump_resolves) {
    GuessStore s;
    FakeNames f = scene();
    f.names.erase({66, 8});
    size_t resolves = 0;
    GuessStore::Resolve resolve = [&](const IndexClues& c) {
        ++resolves;
        return resolve_index_clues(c, f.seam());
    };
    for (uint32_t b = 20; b < 25; ++b) {
        s.mark_queued(b);
        CHECK(s.finish(labelled(b, "coat", asked({share(900, 2, {21})})), {}, resolve));
    }
    CHECK_EQ(resolves, size_t(5));
    CHECK_EQ(s.pending(), size_t(5));
    const auto now = ClueWaiters::Clock::now();
    CHECK(s.names_due(now) == (std::vector<ClueWaiters::Key>{{66, 8}}));
    // The list draws and sorts: find() only.
    for (int i = 0; i < 1000; ++i)
        for (uint32_t b = 20; b < 25; ++b) CHECK_EQ(s.find(b)->text, std::string("coat"));
    CHECK_EQ(resolves, size_t(5));
    CHECK(s.names_due(now).empty());
    CHECK_EQ(s.resolve_ready(resolve, 100), size_t(0));  // nothing has arrived
    CHECK_EQ(resolves, size_t(5));
    // The name arrives.
    f.names[{66, 8}] = "Warden Coat";
    s.names_arrived([&](const std::vector<ClueWaiters::Key>& keys) {
        std::vector<bool> v;
        for (const auto& k : keys) v.push_back(f.names.count(k) != 0);
        return v;
    });
    CHECK_EQ(s.resolve_ready(resolve, 2), size_t(2));
    CHECK_EQ(resolves, size_t(7));
    CHECK_EQ(s.resolve_ready(resolve, 100), size_t(3));
    CHECK_EQ(resolves, size_t(10));
    CHECK_EQ(s.pending(), size_t(0));
    CHECK_EQ(s.clue_waiters().bases(), size_t(0));
    for (uint32_t b = 20; b < 25; ++b) CHECK_EQ(s.find(b)->text, std::string("coat (like: Warden Coat)"));
    CHECK_EQ(s.resolve_ready(resolve, 100), size_t(0));
    CHECK_EQ(resolves, size_t(10));
}

// Rows evicted or replaced while they wait stop waiting; the content map wakes the
// rows that waited for it.
CM_TEST(name_guess_clues, waiting_rows_leave_with_their_entries) {
    GuessStore s(2);
    FakeNames f = scene();
    f.names.erase({66, 8});
    auto resolve = [&](const IndexClues& c) { return resolve_index_clues(c, f.seam()); };
    for (uint32_t b = 20; b < 23; ++b) {
        s.mark_queued(b);
        CHECK(s.finish(labelled(b, "coat", asked({share(900, 2, {21})})), {}, resolve));
    }
    CHECK_EQ(s.clue_waiters().bases(), size_t(2));  // 20 was evicted
    s.clear();
    CHECK_EQ(s.clue_waiters().bases(), size_t(0));
    CHECK_EQ(s.clue_waiters().keys(), size_t(0));

    bool ready = false;
    auto resolve_map = [&](const IndexClues& c) {
        ClueNames n = f.seam();
        n.ready = ready;
        if (!ready) n.users = [](uint32_t) { return std::vector<std::pair<uint32_t, uint32_t>>{}; };  // as the app's
        return resolve_index_clues(c, n);
    };
    f.names[{66, 8}] = "Warden Coat";
    s.mark_queued(30);
    CHECK(s.finish(labelled(30, "coat", asked({share(900, 2, {21})})), {}, resolve_map));
    CHECK(s.clue_waiters().waiting_for_map());
    CHECK_EQ(s.find(30)->text, std::string("coat"));
    ready = true;
    s.content_map_ready();
    CHECK_EQ(s.resolve_ready(resolve_map, 10), size_t(1));
    CHECK_EQ(s.find(30)->text, std::string("coat (like: Warden Coat)"));
    CHECK_FALSE(s.clue_waiters().waiting_for_map());
}
