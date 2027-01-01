/// @file
/// @brief Tools > Museum (castlemist/ui/shell_museum.h): the rooms, the cards, the search, what is
///        gone from the archive and what is asked of the app. The app is a made-up one.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/ui/shell_museum.h"
#include "castlemist/ui/shell_windows.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <functional>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
using Tool = MuseumTool;

bool pump_until(const std::function<bool()>& done, int budget_ms = 10000) {
    const auto start = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::steady_clock::now() - start > std::chrono::milliseconds(budget_ms)) return false;
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
    }
    return true;
}

struct FakeApp {
    bool open = true;
    uint64_t archive = 1;
    std::mutex lock;
    std::set<uint32_t> gone, broken;
    std::vector<uint32_t> models, drawn, files_opened, maps_opened;

    Tool::Host host() {
        Tool::Host h;
        h.dat_path = [this] { return std::string(open ? "Z:\\no such\\Gw2.dat" : ""); };
        h.archive = [this] { return archive; };
        h.there = [this](Gw2Dat*, const museum::Piece& p) {
            const std::lock_guard hold(lock);
            std::vector<uint32_t> out;
            for (const uint32_t f : p.file_ids())
                if (!gone.contains(f)) out.push_back(f);
            return out;
        };
        h.picture = [this](Gw2Dat*, museum::Kind, uint32_t file, int, std::string& note) {
            const std::lock_guard hold(lock);
            drawn.push_back(file);
            if (broken.contains(file)) {
                note = "This one is broken.";
                return Tool::Picture{};
            }
            return Tool::Picture{1, 1, {1, 2, 3, 255}};
        };
        h.model = [this](Gw2Dat*, uint32_t file) {
            const std::lock_guard hold(lock);
            models.push_back(file);
            if (broken.contains(file)) throw std::runtime_error("bad bytes");
            return Tool::Answer{std::make_shared<ModelPreview>(), {}, -1, {}, {}};
        };
        h.open_file = [this](uint32_t file) { files_opened.push_back(file); };
        h.open_map = [this](uint32_t file) { maps_opened.push_back(file); };
        return h;
    }
};

bool ready(const Tool& t) { return !t.busy() && !t.cards_waiting() && t.shown() > 0; }
int card_of(const Tool& t, const std::string& title) {
    for (size_t i = 0; i < t.shown(); ++i)
        if (t.card(i).title == title) return static_cast<int>(i);
    return -1;
}
const size_t kAll = museum::pieces().size();
} // namespace

CM_TEST(shell_museum, rooms_with_all_their_cards) {
    FakeApp app;
    Tool t(app.host());
    std::set<size_t> told;
    t.on_card = [&](size_t at) { told.insert(at); };
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.shown(), kAll);
    CHECK_EQ(told.size(), kAll);
    CHECK_EQ(t.rooms().size(), museum::rooms().size());
    CHECK_EQ(t.side().size(), museum::rooms().size() + 1);
    CHECK_EQ(t.side()[0].count, kAll);
    CHECK(t.side()[0].current);
    CHECK_EQ(t.status(), std::to_string(kAll) + " pieces");
    CHECK_EQ(t.picked_card(), 0);   // the first one hangs there large
    CHECK_EQ(t.picked().title, std::string(museum::pieces()[0].title));
    CHECK(t.large() != nullptr);
    CHECK(t.card_picture(0) && !t.card_picture(0)->px.empty());
}

CM_TEST(shell_museum, one_room_and_the_search) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick_room(static_cast<int>(museum::Room::Pets));
    CHECK_EQ(t.shown(), size_t(6));
    CHECK_EQ(t.rooms().size(), size_t(1));
    CHECK_EQ(t.picked_card(), -1);   // the one on show hangs in another room, and stays large
    CHECK(t.picked().any);
    t.pick(card_of(t, "Sand eel"));
    t.search("raptor");
    CHECK_EQ(t.shown(), size_t(1));
    CHECK_EQ(t.side()[0].count, size_t(1));
    t.search("no such thing");
    CHECK_EQ(t.shown(), size_t(0));
    CHECK_EQ(t.empty_text(), "Nothing matches.");
    t.search("");
    CHECK_EQ(t.picked_card(), card_of(t, "Sand eel"));
    t.pick_room(99);   // one that is not there
    CHECK_EQ(t.shown(), size_t(6));
}

CM_TEST(shell_museum, a_model_a_map_and_a_set_of_pictures) {
    FakeApp app;
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    t.pick(card_of(t, "The gray lever"));
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK(app.models == std::vector<uint32_t>{1677045});
    CHECK_EQ(t.picked().sure, "Likely");
    CHECK_EQ(t.picked().line, "Model 1677045 \xC2\xB7 Stand-ins");
    t.open();
    CHECK(app.files_opened == std::vector<uint32_t>{1677045});
    t.pick(card_of(t, "The test map"));
    CHECK_EQ(t.picked().open, "Open in the Map Window");
    t.open();
    CHECK(app.maps_opened == std::vector<uint32_t>{2257438});
    t.pick(card_of(t, "Three ladybugs"));
    CHECK_EQ(t.picked().files, size_t(3));
    CHECK_EQ(t.picked().step, "All 3");   // side by side at first
    CHECK_EQ(t.picked().line, "3 pictures \xC2\xB7 Jokes and doodles");
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK(t.large() && t.large()->w > 1);
    t.open();
    CHECK_EQ(app.files_opened.back(), 157082u);
    t.step_file(-1);
    CHECK_EQ(t.picked().line, "Picture 157084 \xC2\xB7 Jokes and doodles");
    CHECK_EQ(t.picked().step, "3 of 3");
    t.open();
    CHECK_EQ(app.files_opened.back(), 157084u);
    t.step_file(1);
    t.step_file(1);
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK(t.large() != nullptr);
    CHECK_EQ(t.picked().at, size_t(0));
}

CM_TEST(shell_museum, what_an_update_took_away_is_left_out) {
    FakeApp app;
    app.gone = {2199639, 157082};   // a whole piece, and one of three
    app.broken = {1677045, 965657};
    Tool t(app.host());
    t.start();
    CHECK(pump_until([&] { return ready(t); }));
    CHECK_EQ(t.shown(), kAll - 1);
    CHECK_EQ(t.status(), std::to_string(kAll - 1) + " pieces \xC2\xB7 1 is not in your game files");
    CHECK_EQ(card_of(t, "The Breakable box"), -1);
    t.pick(card_of(t, "Three ladybugs"));
    CHECK_EQ(t.picked().files, size_t(2));
    // A file that is there and does not open says so.
    t.pick(card_of(t, "The gray lever"));
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK_EQ(t.view_text(), "The model did not open: bad bytes");
    const int logo = card_of(t, "The hand-written logo");
    t.pick(logo);
    CHECK(pump_until([&] { return !t.busy(); }));
    CHECK_EQ(t.view_text(), "This one is broken.");
    CHECK(t.card_picture(static_cast<size_t>(logo)) && t.card_picture(static_cast<size_t>(logo))->px.empty());
}

CM_TEST(shell_museum, no_archive_and_another_one) {
    FakeApp app;
    app.open = false;
    Tool t(app.host());
    t.start();
    CHECK_EQ(t.shown(), size_t(0));
    CHECK_EQ(t.empty_text(), castlemist::ui::shell::needs_dat());
    CHECK_EQ(t.status(), "");
    app.open = true;
    app.archive = 2;
    CHECK(pump_until([&] { return ready(t); }));   // it looks once a second
    for (const museum::Piece& p : museum::pieces())
        for (const uint32_t f : p.file_ids()) app.gone.insert(f);
    app.archive = 3;
    CHECK(pump_until([&] { return t.shown() == 0 && !t.busy(); }));
    CHECK_EQ(t.empty_text(), "Your game files have none of the pieces.");
    CHECK(!t.picked().any);
    t.pick(0);
    t.open();
    CHECK(app.files_opened.empty() && app.maps_opened.empty());
}

CM_TEST(shell_museum, arrow_keys_walk_through_the_rooms) {
    const std::vector<int> rooms{5, 2, 4};   // three in a row: 3+2, 2, 3+1
    CHECK_EQ(museum_step(rooms, 3, -1, 1, 0), 0);
    CHECK_EQ(museum_step(rooms, 3, 4, 1, 0), 5);
    CHECK_EQ(museum_step(rooms, 3, 0, -1, 0), 0);
    CHECK_EQ(museum_step(rooms, 3, 10, 1, 0), 10);
    CHECK_EQ(museum_step(rooms, 3, 1, 0, 1), 4);
    CHECK_EQ(museum_step(rooms, 3, 2, 0, 1), 4);    // the row below is shorter
    CHECK_EQ(museum_step(rooms, 3, 4, 0, 1), 6);    // into the next room, the same place
    CHECK_EQ(museum_step(rooms, 3, 6, 0, -1), 4);
    CHECK_EQ(museum_step(rooms, 3, 7, 0, -1), 5);
    CHECK_EQ(museum_step(rooms, 3, 1, 0, 3), 8);
    CHECK_EQ(museum_step(rooms, 3, 1, 0, -1), 1);
    CHECK_EQ(museum_step(rooms, 3, 10, 0, 1), 10);
    CHECK_EQ(museum_step({}, 3, 0, 1, 0), -1);
    CHECK_EQ(museum_place(rooms, 3, 4).heads, 1);
    CHECK_EQ(museum_place(rooms, 3, 4).rows, 1);
    CHECK_EQ(museum_place(rooms, 3, 10).heads, 3);
    CHECK_EQ(museum_place(rooms, 3, 10).rows, 4);
}

CM_TEST(shell_museum, pictures_that_belong_together_share_a_card) {
    const auto one = [](int w, int h, uint8_t red) {
        Tool::Picture p{w, h, {}};
        for (int i = 0; i < w * h; ++i) p.px.insert(p.px.end(), {red, 0, 0, 255});
        return p;
    };
    const auto reds = [](const Tool::Picture& p, uint8_t red) {
        size_t n = 0;
        for (size_t i = 0; i + 3 < p.px.size(); i += 4) n += p.px[i] == red && p.px[i + 3] == 255;
        return n;
    };
    const Tool::Picture card = museum_sheet({one(10, 10, 50), one(10, 10, 90), {}, one(10, 10, 200)}, 100, 40);
    CHECK_EQ(card.w, 100);
    CHECK_EQ(card.h, 40);
    for (const uint8_t red : {50, 90, 200}) CHECK_EQ(reds(card, red), size_t(20 * 20));   // twice as large, whole
    CHECK_EQ(card.px[3], 0);                                                              // see-through beside them
    CHECK_EQ(reds(museum_sheet({one(400, 100, 70)}, 100, 40), 70), size_t(100 * 25));
    CHECK(museum_sheet({}, 100, 40).px.empty());
}
