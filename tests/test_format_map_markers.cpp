/// @file
/// @brief Tests for the world map's markers (format/map_markers.h) on a made-up content database of
///        two packs: links between them, what is left out, and the check against known markers.

#include "test_framework.h"

#include "castlemist/format/map_markers.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
using fmt::MarkerKind;

namespace {

using Object = fmt::MarkerPack::Object;

/// An object of @p size bytes at @p begin; put() and link() fill it.
struct Make {
    Object o;
    Make(uint32_t type, uint32_t begin, size_t size) {
        o.type = type;
        o.begin = begin;
        o.bytes.resize(size);
    }
    template <class T>
    Make& put(size_t at, T v) {
        std::memcpy(o.bytes.data() + at, &v, sizeof v);
        return *this;
    }
    Make& place(size_t at, float x, float y, float z) { return put(at, x).put(at + 4, y).put(at + 8, z); }
    Make& link(uint32_t field, uint32_t target, bool external = false, uint32_t pack = 0) {
        o.refs.push_back({field, pack, target, external});
        std::sort(o.refs.begin(), o.refs.end(), [](const auto& a, const auto& b) { return a.field < b.field; });
        return *this;
    }
    /// {pointer, count} at @p field to @p at inside the object.
    Make& array(uint32_t field, uint32_t at, uint32_t count) { return link(field, o.begin + at).put(field + 8, count); }
    operator Object() const { return o; }
};

/// Map 7 on file 500: a waypoint and a vista (the vista's point in the other pack), a heart, an area.
/// @p far: moves everything that far to the east, as a patch that moves a field would.
std::vector<fmt::MarkerPack> database(float far = 0) {
    fmt::MarkerPack root, other;
    root.file_id = 10;
    root.file_refs = {500, 77, 78};
    other.file_id = 11;
    Object map = Make(45, 1000, 368).put(40, 7u).put(44, 5u).put(360, 900u);
    map.files = {{104, 0}};
    const std::array<std::array<float, 2>, 4> square{{{far, 0}, {far + 100, 0}, {far + 100, 100}, {far, 100}}};
    Make outline(289, 5000, 64 + 32);
    outline.link(40, 6000).array(48, 64, 4);
    for (size_t i = 0; i < 4; ++i) outline.put(64 + 8 * i, square[i][0]).put(68 + 8 * i, square[i][1]);
    Make heart(287, 4000, 80 + 24);
    heart.link(40, 4500).place(48, far + 40, 40, -5).array(64, 80, 3);
    for (size_t i = 0; i < 3; ++i) heart.put(80 + 8 * i, square[i][0]).put(84 + 8 * i, square[i][1]);
    root.objects = {
        map,
        Make(277, 1500, 88).link(72, 1000),
        // The page: two points, one of them listed with a link that leads nowhere besides.
        Make(283, 2000, 300).link(40, 1500).array(112, 216, 3).link(216, 3000).link(224, 3100).link(232, 99999)
            .array(96, 240, 1).link(240, 4000).array(128, 248, 1).link(248, 5000),
        Make(288, 3000, 88).link(48, 3500).place(76, far + 10, 20, -30),
        Make(288, 3100, 88).link(48, 100, true, 1).place(76, far + 50, 60, -70),
        Make(52, 3500, 120).put(40, 239u).put(64, 31750u).put(68, 1u),
        heart,
        Make(72, 4500, 72).put(40, 5u).put(48, 800u).put(64, 12u),
        outline,
        Make(279, 6000, 64).link(40, 6500),
        Make(63, 6500, 72).put(40, 61u).put(48, 700u).put(64, 3u),
    };
    other.objects = {Make(52, 100, 120).put(40, 1385u).put(68, 3u)};
    return {other, root};   // any order
}

const fmt::MapMarker* find(const fmt::MapMarkers& m, MarkerKind k) {
    for (const auto& x : m.all)
        if (x.kind == k) return &x;
    return nullptr;
}

} // namespace

CM_TEST(map_markers, follows_the_links_of_a_map_page) {
    const fmt::MapMarkers m = fmt::link_markers(database(), {});
    CHECK_EQ(m.error, std::string());
    CHECK_EQ(m.maps.size(), size_t(1));
    CHECK_EQ(m.maps[0].map_id, 7u);
    CHECK_EQ(m.maps[0].map_file, 500u);
    CHECK_EQ(m.maps[0].markers.size(), size_t(4));
    const auto* way = find(m, MarkerKind::Waypoint);
    CHECK(way && way->id == 239 && way->name_text == 31750 && way->pos[0] == 10 && way->pos[2] == -30);
    CHECK_EQ(fmt::marker_chat_link(*way), std::string("[&BO8AAAA=]"));   // Shaemoor Waypoint
    const auto* vista = find(m, MarkerKind::Vista);
    CHECK(vista && vista->id == 1385 && vista->pos[1] == 60);
    const auto* heart = find(m, MarkerKind::Heart);
    CHECK(heart && heart->id == 5 && heart->level == 12 && heart->outline.size() == 3);
    CHECK_EQ(fmt::marker_chat_link(*heart), std::string());   // its id would name another place
    const auto* area = find(m, MarkerKind::Area);
    CHECK(area && area->id == 61 && area->level == 3 && area->pos[0] == 50 && area->pos[1] == 50);
}

CM_TEST(map_markers, leaves_out_what_moved) {
    const std::vector<fmt::MarkerAnchor> known = {{7, MarkerKind::Waypoint, 239, 31750, 10, 20}, {7, MarkerKind::Vista, 1385, 0, 50, 60},
                                                  {7, MarkerKind::Area, 61, 700, 50, 50}};
    CHECK_EQ(fmt::link_markers(database(), known).maps.at(0).markers.size(), size_t(4));
    // One kind is not where it was: only that kind goes.
    auto one = known;
    one[1].x = 9000;
    const fmt::MapMarkers without = fmt::link_markers(database(), one);
    CHECK_EQ(without.maps.at(0).markers.size(), size_t(3));
    for (const uint32_t i : without.maps[0].markers) CHECK(without.all[i].kind != MarkerKind::Vista);
    // Everything moved: nothing is shown, and it says why.
    const fmt::MapMarkers none = fmt::link_markers(database(50000), known);
    CHECK(none.maps.empty() && none.all.empty() && !none.error.empty());
    CHECK(!fmt::link_markers({}, {}).error.empty());
}

CM_TEST(map_markers, maps_on_one_ground_share_their_markers) {
    fmt::MapMarkers m;
    const auto add = [&](MarkerKind k, uint32_t id, float x) {
        fmt::MapMarker n;
        n.kind = k;
        n.id = id;
        n.pos[0] = x;
        m.all.push_back(n);
        return static_cast<uint32_t>(m.all.size() - 1);
    };
    const uint32_t a = add(MarkerKind::Waypoint, 1, 0), b = add(MarkerKind::Waypoint, 2, 100), c = add(MarkerKind::Waypoint, 3, 300),
                   d = add(MarkerKind::Waypoint, 4, 5000), e = add(MarkerKind::Vista, 5, 0);
    m.maps = {{20, 500, 4, 0, {c, d}}, {30, 500, 5, 0, {a, b, e}}, {40, 501, 5, 0, {c}}};   // 4: an instance, 5: public
    // The public map first, with both of its near waypoints; of the instance only what is somewhere else.
    CHECK(fmt::markers_of_file(m, 500) == (std::vector<uint32_t>{a, b, d, e}));
    CHECK(fmt::markers_of_file(m, 501) == std::vector<uint32_t>{c});
    CHECK(fmt::markers_of_file(m, 0).empty());
}

CM_TEST(map_markers, the_smallest_area_around_a_point) {
    const auto area = [](float x0, float y0, float x1, float y1) {
        fmt::MapMarker m;
        m.kind = MarkerKind::Area;
        m.outline = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
        return m;
    };
    const std::vector<fmt::MapMarker> all = {area(0, 0, 100, 100), area(10, 10, 20, 20), area(200, 0, 300, 100)};
    const std::vector<uint32_t> of = {0, 1, 2};
    CHECK_EQ(fmt::marker_area_at(all, of, 50, 50), 0);
    CHECK_EQ(fmt::marker_area_at(all, of, 15, 15), 1);
    CHECK_EQ(fmt::marker_area_at(all, of, 250, 50), 2);
    CHECK_EQ(fmt::marker_area_at(all, of, 150, 50), -1);
}

CM_TEST(map_views, read_from_a_pack) {
    castlemist::cntc::Pack p;
    p.content.resize(4000);
    const auto put = [&](size_t at, float x, float y, float z) {
        const float v[3] = {x, y, z};
        std::memcpy(p.content.data() + at, v, sizeof v);
    };
    // Two places, a view of Battle of Kyhlo, the same one again, and one in a folder whose map is not known.
    put(2000, 10, 20, -900);
    put(3000, 10, 900, -100);
    const auto object = [](uint32_t type, uint32_t begin, const char* name) {
        castlemist::cntc::Object o;
        o.type = type, o.begin = begin, o.end = begin + 0x58;
        if (type == 334) o.refs = {{0x28, 0, 100, false}, {0x30, 0, 300, false}}, o.strings = {{0x38, name}};
        else o.refs = {{0x48, 0, begin == 100 ? 2000u : 3000u, false}};
        return o;
    };
    p.objects = {object(257, 100, ""), object(257, 300, ""), object(334, 500, "xD7fp.abc"), object(334, 700, "xD7fp.def"), object(334, 900, "other.abc")};
    const auto views = fmt::views_of_pack(p);
    CHECK_EQ(views.size(), size_t(2));
    CHECK(views[0].map_id == 549 && views[0].eye[2] == -900.0f && views[0].at[1] == 900.0f);
    fmt::MapMarkers m;
    m.views = fmt::join_views({views, views});
    CHECK_EQ(m.views.size(), size_t(1));
    m.maps.push_back({549, 1666233, 0, 0, {}});
    CHECK_EQ(fmt::views_of_file(m, 1666233).size(), size_t(1));
    CHECK(fmt::views_of_file(m, 1).empty());
}
