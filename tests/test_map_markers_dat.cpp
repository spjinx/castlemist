/// @file
/// @brief Real-data checks for the world map's markers (castlemist/world/map_markers.h).
///
/// Needs Gw2.dat only. The exact counts are checked only against the archive they were measured
/// on (the archive patched 2026-12-20); the known places on any.

#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/world/map_markers.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <string>

namespace fmt = castlemist::format;
using fmt::MarkerKind;

namespace {
constexpr const char* kMeasuredRevision = "cmrev1:823656:1129292:38e3a3ad91429d8f813903aff156363bf9be686a9c3ed30a38adb61f44b54ef0";
}

CM_TEST(map_markers_dat, the_world_maps_markers) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const fmt::MapMarkers m = castlemist::world::read_map_markers(dat, 6);
    CHECK_EQ(m.error, std::string());

    const auto map = [&](uint32_t id) -> const fmt::MarkerMap& {
        const auto it = std::find_if(m.maps.begin(), m.maps.end(), [&](const auto& x) { return x.map_id == id; });
        if (it == m.maps.end()) castlemist::test::fail(__FILE__, __LINE__, "no map " + std::to_string(id));
        return *it;
    };
    const auto marker = [&](uint32_t map_id, MarkerKind kind, const std::string& name) -> const fmt::MapMarker& {
        for (const uint32_t i : map(map_id).markers)
            if (m.all[i].kind == kind && m.all[i].name == name) return m.all[i];
        castlemist::test::fail(__FILE__, __LINE__, "no " + name);
        return m.all.front();
    };
    CHECK_EQ(map(15).map_file, 192711u);   // Queensdale
    const fmt::MapMarker& way = marker(15, MarkerKind::Waypoint, "Shaemoor Waypoint");
    CHECK_EQ(fmt::marker_chat_link(way), std::string("[&BO8AAAA=]"));   // as the game writes it
    CHECK(std::abs(way.pos[0] + 16502) < 1 && std::abs(way.pos[1] - 17330) < 1);
    marker(50, MarkerKind::Waypoint, "Diverse Ledges Waypoint");   // Lion's Arch
    const fmt::MapMarker& area = marker(15, MarkerKind::Area, "Krytan Freeholds");
    CHECK(fmt::inside_outline(area.outline, area.pos[0], area.pos[1]));
    // Only one name of them all is locked; every waypoint, landmark and area of Queensdale has one.
    for (const uint32_t i : map(15).markers)
        if (const auto k = m.all[i].kind; k == MarkerKind::Waypoint || k == MarkerKind::Landmark || k == MarkerKind::Area) CHECK(!m.all[i].name.empty());

    // Where the spectators of PvP matches look from: each on its own map, looking down.
    CHECK(!fmt::views_of_file(m, 1666233).empty());   // Battle of Kyhlo
    CHECK(fmt::views_of_file(m, 192711).empty());
    for (const fmt::MapView& v : m.views) CHECK(map(v.map_id).map_file && v.at[2] > v.eye[2]);

    if (castlemist::db::archive_identity_of(dat).to_string() != kMeasuredRevision) return;
    CHECK_EQ(m.views.size(), size_t(122));
    CHECK_EQ(fmt::views_of_file(m, 1666233).size(), size_t(12));
    CHECK_EQ(fmt::views_of_file(m, 1713054).size(), size_t(5));   // Courtyard, which has them twice
    std::array<int, fmt::kMarkerKinds> on_maps{};
    for (const auto& x : m.maps)
        for (const uint32_t i : x.markers) ++on_maps[static_cast<size_t>(m.all[i].kind)];
    std::string counts;
    for (const int n : on_maps) counts += std::to_string(n) + " ";
    CHECK_EQ(counts, std::string("1164 553 3990 41 404 343 317 12 5743 0 0 "));
    CHECK_EQ(std::count_if(m.all.begin(), m.all.end(), [](const auto& x) { return x.locked; }), std::ptrdiff_t(1));
}
