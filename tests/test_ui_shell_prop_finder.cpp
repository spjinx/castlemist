/// @file
/// @brief Tools > Find a prop (castlemist/ui/shell_prop_finder.h): the names and lines of its rows, and the
///        window's model over made-up maps.

#include "test_framework.h"

#include "castlemist/ui/shell_prop_finder.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
using namespace castlemist;
using namespace castlemist::ui::shell;
using Ids = std::vector<uint32_t>;
using State = PropFinderTool::State;

format::MapNames maps() {
    std::vector<format::MapName> m;
    m.push_back({15, 500, 5, "Queensdale", "ValleyHill"});
    m.push_back({1177, 500, 4, "Fort Salma", "ValleyStory"});
    m.push_back({1180, 500, 4, "Queensdale", "ValleyStory2"});
    m.push_back({40, 600, 5, "", "ValleyArchKiel"});
    return format::MapNames(std::move(m));
}

bool pump_until(const std::function<bool()>& done, int budget_ms = 20000) {
    const DWORD start = GetTickCount();
    while (!done()) {
        if (GetTickCount() - start > static_cast<DWORD>(budget_ms)) return false;
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(2);
    }
    return true;
}

// Model 1 (file 101, 102) stands 5 times on map 51 (file 499, 500) and 2 times on 61 (file 600), model 2
// (file 201) once on 61. Model 3 (file 301) stands nowhere; a chair has it. 4 is no model.
struct App {
    format::MapNames names = maps();
    uint64_t archive = 1, index = 1;
    uint32_t open_map = 0;
    bool old_index = false;
    std::vector<std::pair<uint32_t, uint32_t>> flown;   // map file, prop
    std::vector<WorldMapTool::Spots> world;
    Ids marked, opened;
    std::atomic<int> reads{0};

    PropFinderTool::Host host() {
        PropFinderTool::Host h;
        h.dat_path = [this] { return archive ? std::string("no such archive") : std::string(); };
        h.archive = [this] { return archive; };
        h.index = [this] { return index; };
        h.placed = [this]() -> std::optional<std::vector<db::PlacedModel>> {
            if (old_index) return std::nullopt;
            return std::vector<db::PlacedModel>{{1, 101, 2, 7}, {2, 201, 1, 1}};
        };
        h.maps_of = [](uint32_t base) {
            return base == 1 ? std::vector<db::MapPlacement>{{51, 5}, {61, 2}} : std::vector<db::MapPlacement>{{61, 1}};
        };
        h.places = [this](Gw2Dat*, uint32_t map, const Ids& files, const std::atomic<bool>*) -> std::optional<world::PropPlaces> {
            ++reads;
            if (map != 500 && map != 600) throw std::runtime_error("no such map");
            world::PropPlaces out;
            const uint32_t n = files.front() == 201 ? 1 : map == 500 ? 5 : 2;
            for (uint32_t i = 0; i < n; ++i) out.places.push_back({10 * i, files.front(), {100.0f * static_cast<float>(i), 2000, -3}, {}, 1, "", ""});
            return out;
        };
        h.file_ids = [](uint32_t base) {
            return base == 1 ? Ids{102, 101} : base == 2 ? Ids{201} : base == 3 ? Ids{301} : base == 51 ? Ids{499, 500} : base == 61 ? Ids{600} : Ids{};
        };
        h.base_of_file = [](uint32_t f) -> uint32_t {
            return f == 101 || f == 102 ? 1 : f == 201 ? 2 : f == 301 ? 3 : f == 499 || f == 500 ? 51 : f == 600 ? 61 : 0;
        };
        h.is_model = [](uint32_t base) { return base >= 1 && base <= 3; };
        h.name = [](uint32_t base, bool) {
            RowName n;
            if (base == 1) n.text = "Barrel";
            if (base == 2) n.text = "Oak", n.guess = true;
            return n;
        };
        h.search = [](std::string text, Ids& found, Ids& guesses) -> ui::Sliced {
            if (std::string("barrel").find(text) != std::string::npos) found = {1, 4};
            if (std::string("oak").find(text) != std::string::npos) guesses = {2};
            co_return;
        };
        h.names_epoch = [] { return uint64_t(1); };
        h.map_names = [this]() -> const format::MapNames& { return names; };
        h.map_names_serial = [] { return uint64_t(1); };
        h.want_map_names = [] {};
        h.uses = [](uint32_t base, bool& waiting) {
            waiting = false;
            return base == 3 ? std::vector<std::string>{"Item: Chair"} : std::vector<std::string>{};
        };
        h.fly = [this](uint32_t map, const world::PropPlace& p) {
            flown.push_back({map, p.prop});
            open_map = map;
        };
        h.open_map = [this] { return open_map; };
        h.world_map = [this](WorldMapTool::Spots s) { world.push_back(std::move(s)); };
        h.world_spot = [this](uint32_t map, size_t spot) {
            if (world.empty() || world.back().map_file != map) return false;
            marked.push_back(static_cast<uint32_t>(spot));
            return true;
        };
        h.open = [this](uint32_t base) { opened.push_back(base); };
        return h;
    }
};

bool settled(const PropFinderTool& t) {
    return pump_until([&] { return !t.busy() && (t.picked_model() == 0 || t.map_count() == 0 || t.picked_map_row() >= 0) && t.maps_text() != "Reading..."; });
}
} // namespace

CM_TEST(ui_prop_finder, a_file_is_called_after_all_its_maps) {
    const format::MapNames n = maps();
    PropMapTitle t = prop_map_title(n, 500);
    CHECK_EQ(t.name, std::string("Queensdale"));
    CHECK_EQ(t.also, std::string("Also Fort Salma"));
    CHECK_EQ(t.ids, std::string("15, 1177, 1180"));
    CHECK(!t.codename);
    t = prop_map_title(n, 600);
    CHECK(t.codename && t.name == "ValleyArchKiel" && t.also.empty() && t.ids == "40");
    t = prop_map_title(n, 700);
    CHECK_EQ(t.name, std::string("Map file 700"));
    CHECK(t.ids.empty());
    CHECK_EQ(named_map_file(n, {499, 500}), 500u);
    CHECK_EQ(named_map_file(n, {700, 701}), 700u);
    CHECK_EQ(named_map_file(n, {}), 0u);

    std::vector<format::MapName> many;
    for (uint32_t i = 0; i < 6; ++i) many.push_back({10 + i, 500, 5, std::string("Map ") + static_cast<char>('A' + i), ""});
    CHECK_EQ(prop_map_title(format::MapNames(std::move(many)), 500).also, std::string("Also Map B, Map C and 3 more"));
}

CM_TEST(ui_prop_finder, a_place_in_words) {
    CHECK_EQ(prop_count_text(1, 1), std::string("1 place on 1 map"));
    CHECK_EQ(prop_count_text(17808, 11), std::string("17,808 places on 11 maps"));
    CHECK_EQ(prop_position_text({1234.4f, -20.6f, 0}), std::string("1,234,  -21,  0"));
    world::PropPlace p;
    p.turn = {0, 0, 3.14159265f / 2};
    CHECK_EQ(prop_place_text(p), std::string("90\xC2\xB0, size 1"));
    p.size = 1.204f;
    p.state = "only at Halloween";
    p.clip = "open";
    CHECK_EQ(prop_place_text(p), std::string("90\xC2\xB0, size 1.2, only at Halloween, plays \"open\""));
    CHECK_EQ(prop_table_name(12), std::string("castlemist-places-of-12.csv"));
}

CM_TEST(ui_prop_finder, says_what_it_needs) {
    App a;
    a.archive = 0;
    PropFinderTool t(a.host());
    t.start();
    CHECK(t.state() == State::NoArchive && !t.message().empty());
    a.archive = 1;
    a.index = 0;
    t.start();
    CHECK(t.state() == State::NoIndex && !t.message().empty());
    a.index = 1;
    a.old_index = true;
    t.start();
    CHECK(settled(t));
    CHECK(t.state() == State::OldIndex && !t.message().empty());
    a.old_index = false;
    a.index = 2;   // a new index: the open window sees it by itself
    CHECK(pump_until([&] { return t.state() == State::Ready; }));
    CHECK_EQ(t.model_count(), size_t{2});
    CHECK_EQ(t.models_line(), std::string("2 models on the maps"));
}

CM_TEST(ui_prop_finder, finds_by_number_name_and_guess) {
    App a;
    PropFinderTool t(a.host());
    t.start();
    CHECK(settled(t));
    CHECK_EQ(t.model_row(0).name, std::string("Barrel"));
    CHECK_EQ(t.model_row(0).line, std::string("7 places on 2 maps"));
    CHECK(t.model_row(1).guess);
    t.set_filter("oak");
    CHECK(settled(t));
    CHECK(t.model_count() == 1 && t.model_row(0).base == 2u);
    t.set_filter("barr");   // the name's other hit stands nowhere
    CHECK(settled(t));
    CHECK(t.model_count() == 1 && t.model_row(0).base == 1u);
    t.set_filter("102");    // a file id, and it is picked at once
    CHECK(settled(t));
    CHECK(t.model_count() == 1 && t.picked_model() == 1u && t.picked_model_row() == 0);
    t.set_filter("base:2");
    CHECK(settled(t));
    CHECK(t.picked_model() == 2u);
    t.set_filter("zebra");
    CHECK(settled(t));
    CHECK(t.model_count() == 0 && t.message() == "No prop has that in its name.");
    CHECK(t.picked_model() == 2u && t.picked_model_row() == -1);   // what was picked stays
    t.set_filter("");
    CHECK_EQ(t.model_count(), size_t{2});
    CHECK_EQ(t.picked_model_row(), 1);
}

CM_TEST(ui_prop_finder, a_model_without_a_map_says_what_uses_it) {
    App a;
    PropFinderTool t(a.host());
    t.show(3);   // before the list is there
    t.start();
    CHECK(settled(t));
    CHECK(pump_until([&] { return t.picked_model() == 3u; }));
    CHECK_EQ(t.map_count(), size_t{0});
    CHECK_EQ(t.maps_text(), on_no_map_text() + "\n\nIt is used by:\nItem: Chair");
    CHECK_EQ(t.picked_line(), std::string("file 301"));
    CHECK(!t.can_go());
    t.set_filter("301");
    CHECK(settled(t));
    CHECK(t.model_count() == 0 && !t.message().empty() && t.picked_model() == 3u);
}

CM_TEST(ui_prop_finder, flies_to_a_place_and_on_to_the_next) {
    App a;
    PropFinderTool t(a.host());
    t.start();
    CHECK(settled(t));
    t.pick_model(0);
    CHECK(settled(t));
    CHECK_EQ(t.map_count(), size_t{2});
    CHECK(t.picked_map_row() == 0 && t.place_count() == 5 && t.picked_place() == 0);
    CHECK_EQ(t.map_row(0).title.name, std::string("Queensdale"));
    CHECK_EQ(t.map_row(0).count, std::string("5"));
    CHECK_EQ(t.place_row(1).position, std::string("100,  2,000,  -3"));
    CHECK(t.picked_map_page().name == "Queensdale");
    CHECK(!t.step_flown(1));   // the Map Window is not here because of us
    t.step(1);
    CHECK(t.picked_place() == 1 && a.flown.empty());   // nothing was shown yet
    t.pick_place(4);
    t.fly();
    CHECK(a.flown.size() == 1 && a.flown[0] == std::pair(500u, 40u));
    CHECK(t.map_row(0).open && !t.map_row(1).open);
    t.step(1);   // round the end
    CHECK(a.flown.size() == 2 && a.flown[1].second == 0u);
    CHECK(t.step_flown(-1) && a.flown.back().second == 40u);
    a.open_map = 499;   // the same map under its other file id
    CHECK(t.map_row(0).open && t.step_flown(-1) && a.flown.back().second == 30u);
    a.open_map = 600;   // the user went to another map
    CHECK(!t.step_flown(1));

    t.show_on_world_map();
    CHECK_EQ(a.world.size(), size_t{1});
    CHECK(a.world[0].name == "Barrel" && a.world[0].map == "Queensdale" && a.world[0].map_file == 500u && a.world[0].at.size() == 5 && a.world[0].current == 3);
    t.step(1);
    CHECK(a.marked == Ids{4} && a.world.size() == 1);
    a.world[0].open(2);
    CHECK(a.flown.back() == std::pair(500u, 20u));

    // Another map: nothing flies until it is asked for, and then as soon as the places are read.
    const size_t before = a.flown.size();
    t.pick_map(1);
    t.fly();
    CHECK_EQ(a.flown.size(), before);
    CHECK(settled(t));
    CHECK(a.flown.size() == before + 1 && a.flown.back() == std::pair(600u, 0u));
    CHECK(t.map_row(1).title.codename);

    // It starts on the map it is told, by either of its ids, else on the one that is open.
    t.show(1, 499);
    CHECK(settled(t));
    CHECK_EQ(t.picked_map_row(), 0);
    a.open_map = 600;
    t.show(1);
    CHECK(settled(t));
    CHECK_EQ(t.picked_map_row(), 1);
    t.open_picked();
    CHECK(a.opened == Ids{1});
}

CM_TEST(ui_prop_finder, all_places_as_a_table) {
    App a;
    PropFinderTool t(a.host());
    t.start();
    CHECK(settled(t));
    t.pick_model(0);
    CHECK(settled(t));
    const fs::path file = fs::current_path() / ("cm_ui_prop_finder_" + std::to_string(GetCurrentProcessId()) + ".csv");
    t.save_table(file);
    CHECK(t.save_left() > 0);
    CHECK(settled(t));
    CHECK_EQ(t.status(), std::string("The table is saved: 7 places on 2 maps."));
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), {});
    in.close();
    std::error_code ec;
    fs::remove(file, ec);
    CHECK_EQ(std::ranges::count(text, '\n'), ptrdiff_t{8});
    CHECK(text.find("\"15, 1177, 1180\",Queensdale,500,101,100,2000,-3,0,0,0,1,,\r\n") != std::string::npos);

    // A folder that is not there: it says so, and nothing is left.
    t.save_table(fs::current_path() / "no such folder" / "x.csv");
    CHECK(settled(t));
    CHECK(t.status().rfind("The table was not saved: ", 0) == 0);
    t.save_table(file);
    t.stop_saving();
    CHECK(t.save_left() == 0 && t.status() == "The table was not saved.");
    CHECK(pump_until([&] { return !fs::exists(file); }, 500));
}
