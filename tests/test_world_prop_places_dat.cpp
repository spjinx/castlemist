/// @file
/// @brief The places read from the maps' own files against what the index counted: every model of every
///        map. Needs Gw2.dat, its struct template and an index (GW2_TEST_INDEX_DB).

#include "test_framework.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/db/index_db.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/prop_places.h"
#include "castlemist/world/world_scene.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace db = castlemist::db;
namespace w = castlemist::world;

namespace {

struct Data {
    Gw2Dat dat;
    Data() {
        if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
        std::string err;
        if (const char* t = std::getenv("GW2_TEST_TEMPLATE")) castlemist::tpl::load_from_file(t, err);
        if (!castlemist::tpl::get_or_auto_load()) SKIP_NO_DATA("needs the struct template (GW2_TEST_TEMPLATE)");
        const char* idx = std::getenv("GW2_TEST_INDEX_DB");
        if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
        load_dat_file(dat, path);
        if (!db::open(std::filesystem::path(idx).wstring(), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
        db::bind_archive(db::archive_identity_of(dat).to_string());
        if (!db::usable_for_archive(&err) || !db::status().clue_tables) {
            close();
            SKIP_NO_DATA("GW2_TEST_INDEX_DB is not of this archive: " + err);
        }
    }
    ~Data() { close(); }
    static void close() {
        db::bind_archive("");
        db::close();
    }
};

double seconds_since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

} // namespace

// All props of all map files, read one by one: each model is on as many maps, as often, as the index says.
CM_TEST(prop_places_dat, the_index_counts_what_the_maps_hold) {
    Data d;
    auto t0 = std::chrono::steady_clock::now();
    const auto placed = db::placed_models();
    CHECK(placed.has_value());
    std::printf("    %zu models with a place, listed in %.2f s\n", placed->size(), seconds_since(t0));

    const auto tpl = castlemist::tpl::get();
    const std::vector<uint32_t> maps = db::query_base_ids("packfile", "mapc", 0, false, false, 1000000);
    CHECK(maps.size() > 200);
    struct Count { uint32_t maps = 0, places = 0; };
    std::unordered_map<uint32_t, Count> counted;
    std::mutex mutex;
    std::atomic<size_t> next{0}, props{0};
    t0 = std::chrono::steady_clock::now();
    std::vector<std::thread> threads;
    for (int t = 0; t < 8; ++t)
        threads.emplace_back([&] {
            for (size_t i; (i = next++) < maps.size();) {
                const auto files = get_by_file_id(d.dat, maps[i]);
                if (files.empty()) continue;
                std::unordered_map<uint32_t, uint32_t> here;
                try {
                    const auto bytes = w::read_file_bytes(d.dat, files.front());
                    if (!bytes) continue;
                    castlemist::model::Extractor ex(*bytes, *tpl);
                    for (const auto& p : ex.parseMapProps()) {
                        ++props;
                        if (const uint32_t base = p.fileId ? get_by_base_id(d.dat, p.fileId) : 0) ++here[base];
                    }
                } catch (const std::exception& e) {
                    std::printf("    map %u: %s\n", files.front(), e.what());
                }
                std::lock_guard<std::mutex> lock(mutex);
                for (const auto& [base, n] : here) ++counted[base].maps, counted[base].places += n;
            }
        });
    for (auto& t : threads) t.join();
    std::printf("    %zu map files with %zu props read in %.1f s\n", maps.size(), props.load(), seconds_since(t0));
    size_t wrong = 0;
    for (const auto& m : *placed) {
        const auto it = counted.find(m.base_id);
        if (it != counted.end() && it->second.maps == m.maps && it->second.places == m.placements) continue;
        if (++wrong <= 5)
            std::printf("    model %u: the index has %u on %u maps, the files %u on %u\n", m.base_id, m.placements, m.maps,
                        it == counted.end() ? 0 : it->second.places, it == counted.end() ? 0 : it->second.maps);
    }
    CHECK_EQ(wrong, size_t{0});
    CHECK_EQ(counted.size(), placed->size());
}

// The places themselves: the model that stands most often, the one on the most maps, three in between, and the map with the most props.
CM_TEST(prop_places_dat, the_places_of_five_models) {
    Data d;
    const auto tpl = castlemist::tpl::get();
    const auto placed = db::placed_models();
    CHECK(placed.has_value() && placed->size() > 1000);
    const auto widest = std::ranges::max_element(*placed, {}, &db::PlacedModel::maps);
    const db::PlacedModel picks[] = {placed->front(), *widest, (*placed)[100], (*placed)[1000], placed->back()};
    std::unordered_map<uint32_t, uint32_t> on_map;   // how many props each map has, by its base id
    for (const db::PlacedModel& m : picks) {
        const std::vector<uint32_t> files = get_by_file_id(d.dat, m.base_id);
        size_t total = 0, places = 0;
        const auto maps = db::maps_placing(m.base_id, 100000, &total);
        CHECK_EQ(maps.size(), size_t{m.maps});
        double slowest = 0, all = 0;
        for (const db::MapPlacement& at : maps) {
            const auto t0 = std::chrono::steady_clock::now();
            const uint32_t map_file = get_by_file_id(d.dat, at.map_base_id).front();
            const auto got = w::read_prop_places(d.dat, *tpl, map_file, files);
            CHECK(got.has_value());
            CHECK_EQ(got->places.size(), size_t{at.placements});
            places += got->places.size();
            on_map[map_file] = static_cast<uint32_t>(got->props);
            slowest = std::max(slowest, seconds_since(t0));
            all += seconds_since(t0);
        }
        CHECK_EQ(places, size_t{m.placements});
        std::printf("    model %u: %zu places on %zu maps, read in %.1f s, the slowest map %.2f s\n", m.base_id, places, maps.size(), all, slowest);
    }

    // The same numbers and spots as in the scene the Map Window shows.
    const auto map = std::ranges::min_element(on_map, {}, [](const auto& p) { return p.second; });
    const w::WorldScene scene = w::load_world(d.dat, map->first, *tpl);
    CHECK_EQ(scene.props.size(), size_t{map->second});
    std::vector<uint32_t> all;
    for (const auto& m : scene.models) all.push_back(m.fileId);
    const auto got = w::read_prop_places(d.dat, *tpl, map->first, all);
    CHECK(got.has_value());
    size_t off = 0;
    for (const w::PropPlace& p : got->places) {
        const w::PropInstance& s = scene.props[p.prop];
        off += scene.models[s.model].fileId != p.file_id || s.pos[0] != p.pos[0] || s.pos[1] != p.pos[1] || s.pos[2] != p.pos[2] || s.scale != p.size;
    }
    CHECK_EQ(off, size_t{0});
    std::printf("    map %u: %zu places are where the scene has them\n", map->first, got->places.size());

    // A model on no map, a file that is no map, and a stop.
    CHECK(w::read_prop_places(d.dat, *tpl, map->first, std::vector<uint32_t>{1})->places.empty());
    bool threw = false;
    try {
        w::read_prop_places(d.dat, *tpl, 0xFFFFFFF0u, all);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    const std::atomic<bool> stop{true};
    CHECK(!w::read_prop_places(d.dat, *tpl, map->first, all, {}, &stop));
}
