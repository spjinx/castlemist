/// @file
/// @brief Real-data checks for the vistas' flights (castlemist/world/vista_flights.h). Needs Gw2.dat only.
///
/// The counts are checked only against the archive they were measured on (patched 2026-12-20).

#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/extract/cinematic_play.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/map_markers.h"
#include "castlemist/world/vista_flights.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
namespace ex = castlemist::extract;

namespace {
constexpr const char* kMeasuredRevision = "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";
}

CM_TEST(vista_flights_dat, every_vista) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, path);
    fmt::FlightFiles files;
    const fmt::MapMarkers m = castlemist::world::read_map_markers(dat, 6, {}, nullptr, &files);
    CHECK_EQ(m.error, std::string());
    const auto from = std::chrono::steady_clock::now();
    const fmt::VistaFlights f = castlemist::world::read_vista_flights(dat, m, files, 1);
    std::printf("  %zu flights read and paired in %.0f ms on one thread\n", files.files.size(),
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - from).count());

    // Queensdale's: three told apart by hand, one of them seen in the game.
    for (const auto& [vista, file] : {std::pair(1386u, 338843u), std::pair(1361u, 338838u), std::pair(1382u, 338841u)}) {
        const fmt::VistaFlight* v = f.of(192711, vista);
        CHECK(v != nullptr);
        CHECK_EQ(v->file, file);
        CHECK(v->sure == fmt::FlightSure::Sure);
    }
    int sure = 0, guess = 0, none = 0, all = 0;
    for (const fmt::MarkerMap& map : m.maps)
        for (const uint32_t i : map.markers) {
            if (m.all[i].kind != fmt::MarkerKind::Vista) continue;
            ++all;
            const fmt::VistaFlight* v = f.of(map.map_file, m.all[i].id);
            CHECK(v != nullptr);
            ++(v->sure == fmt::FlightSure::Sure ? sure : v->sure == fmt::FlightSure::Guess ? guess : none);
        }
    std::printf("  %d vistas: %d sure, %d guesses, %d without\n", all, sure, guess, none);

    // What the flights hold besides the camera, and that none covers the picture halfway.
    int white = 0, black = 0, other = 0, special = 0, covered = 0;
    for (const uint32_t file : files.files) {
        const auto bytes = castlemist::world::read_file_bytes(dat, file);
        const ex::CinematicView view = ex::read_cinematic(*bytes);
        const ex::CinematicPlay play = ex::make_cinematic_play(view, ex::cinematic_camera_sequence(view));
        CHECK(play.ok);
        for (const ex::CinePlayFilter& x : play.filters) special += x.special;
        const auto at = play.filter_at(0);
        if (at[3] > 0.5f) ++(at[0] + at[1] + at[2] > 2.7f ? white : at[0] + at[1] + at[2] < 0.3f ? black : other);
        covered += play.filter_at(play.length / 2)[3] > 0.1f;
    }
    std::printf("  fade in from white %d, black %d, another colour %d; mixed another way %d; covered halfway %d\n", white, black, other, special, covered);

    // A list made by other means (map,vista,file,closest), when one is at hand. It gives some flights to
    // several vistas, where it did not find the map's own: such a row says nothing.
    if (const char* list = std::getenv("GW2_TEST_VISTA_FLIGHTS")) {
        std::ifstream in(list);
        std::string line;
        std::getline(in, line);
        std::vector<std::array<uint32_t, 3>> rows;
        std::map<uint32_t, int> uses;
        while (std::getline(in, line)) {
            std::istringstream s(line);
            uint32_t map = 0, vista = 0, file = 0;
            char c = 0;
            if (!(s >> map >> c >> vista >> c >> file)) continue;
            rows.push_back({map, vista, file});
            ++uses[file];
        }
        int same = 0, differ = 0, unsure = 0;
        for (const auto& [map, vista, file] : rows) {
            uint32_t map_file = 0;
            for (const fmt::MarkerMap& x : m.maps)
                if (x.map_id == map) map_file = x.map_file;
            const fmt::VistaFlight* v = f.of(map_file, vista);
            if (v && v->file == file) { ++same; continue; }
            if (uses[file] > 1) { ++unsure; continue; }
            ++differ;
            std::printf("  map %u vista %u: list %u, here %u (away %.0f, margin %.1f)\n", map, vista, file, v ? v->file : 0, v ? v->away : 0, v ? v->margin : 0);
        }
        std::printf("  the list: %d the same, %d not, %d where it names one flight twice\n", same, differ, unsure);
        CHECK(same > 50 * differ);
    }
    if (std::getenv("GW2_TEST_PRINT"))
        for (const fmt::VistaFlight& v : f.all)
            std::printf("  F %u %u %u %.0f %.1f %d\n", v.map_file, v.vista, v.file, v.away, v.margin, static_cast<int>(v.sure));
    if (castlemist::db::archive_identity_of(dat).to_string() != kMeasuredRevision) return;
    CHECK_EQ(files.files.size(), size_t{561});
    CHECK_EQ(all, 553);
}
