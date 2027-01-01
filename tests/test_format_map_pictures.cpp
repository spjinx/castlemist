/// @file
/// @brief Tests for the game's paged pictures (format/map_pictures.h): the water's recipe on
///        fixed pixels, what a made-up content database says they are, their names and the file.

#include "test_framework.h"

#include "castlemist/format/content_text_names.h"
#include "castlemist/format/map_pictures.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

namespace fmt = castlemist::format;
using Kind = fmt::MapPictureKind;

namespace {

using Px = std::array<uint8_t, 4>;
Px painted(Px p) {
    fmt::paint_map_water(p.data());
    return p;
}

using Object = fmt::MarkerPack::Object;

Object object(uint32_t type, uint32_t begin, size_t size, const std::vector<std::pair<size_t, uint32_t>>& fields,
              const std::vector<std::pair<uint32_t, uint32_t>>& links = {}, const std::vector<std::pair<uint32_t, uint32_t>>& files = {}) {
    Object o;
    o.type = type;
    o.begin = begin;
    o.bytes.resize(size);
    for (const auto& [at, v] : fields) std::memcpy(o.bytes.data() + at, &v, 4);
    for (const auto& [field, target] : links) o.refs.push_back({field, 0, target, false});
    o.files = files;
    return o;
}

/// Floor 1 with a name, floor 7 without, both with the same "not explored" picture; map 18 with
/// two insides, one of them on two pages, the other listed by a story's copy of the map first.
std::vector<fmt::MarkerPack> database() {
    fmt::MarkerPack root;
    root.file_id = 10;
    root.file_refs = {100, 101, 102, 103, 104, 105, 106, 107, 108};
    root.objects = {
        object(275, 0, 200, {{56, 1}, {60, 81920}, {64, 114688}, {68, 500}}, {},
               {{104, 0}, {152, 1}, {160, 2}, {184, 3}, {192, 4}}),
        object(275, 1000, 200, {{56, 7}, {60, 16384}, {64, 16384}}, {}, {{120, 5}, {152, 1}, {184, 6}}),
        object(45, 1500, 368, {{40, 9}, {44, 4}, {360, 502}}),
        object(277, 1900, 88, {}, {{72, 1500}}),
        object(283, 1990, 100, {{88, 1}}, {{40, 1900}, {80, 2080}, {90, 4000}}),
        object(45, 2100, 368, {{40, 18}, {44, 5}, {360, 501}}, {}, {{104, 8}}),
        object(277, 2500, 88, {}, {{72, 2100}}),
        object(283, 3000, 300, {{88, 2}}, {{40, 2500}, {80, 3216}, {216, 4000}, {224, 4100}}),
        object(283, 3500, 300, {{88, 1}}, {{40, 2500}, {80, 3716}, {216, 4100}}),
        object(286, 4000, 90, {{48, 2}, {56, 77}}, {}, {{40, 7}}),
        object(286, 4100, 90, {{48, static_cast<uint32_t>(-3)}, {56, 78}}, {}, {{40, 8}}),
    };
    return {root};
}

const fmt::MapPictureLinks::Use* use(const fmt::MapPictureLinks& l, uint32_t file) {
    const auto it = std::find_if(l.uses.begin(), l.uses.end(), [&](const auto& u) { return u.file == file; });
    return it == l.uses.end() ? nullptr : &*it;
}

/// Without texts: the names say numbers.
fmt::MapPictures named(const fmt::MapPictureLinks& l) {
    return fmt::name_map_pictures(l, {{108, 300}}, {301}, {{9001, 103}, {9002, 103}, {9003, 103}, {9010, 107}, {9002, 101}}, {});
}

} // namespace

// Worked out by hand from the recipe in docs/research/gw2-engine-world-map.md, section 3.
CM_TEST(map_pictures, the_games_water) {
    CHECK(painted({200, 100, 50, 0}) == (Px{200, 100, 50, 255}));     // land keeps its colour, solid
    CHECK(painted({0, 0, 0, 0}) == (Px{0, 0, 0, 255}));               // no page: black
    CHECK(painted({200, 100, 50, 255}) == (Px{12, 63, 53, 255}));     // deep: (0.047, 0.247, 0.208), nothing of the ground
    CHECK(painted({10, 250, 90, 255}) == (Px{12, 63, 53, 255}));
    CHECK(painted({200, 100, 50, 77}) == (Px{73, 119, 91, 255}));     // a = 0.302: covered, still light
    CHECK(painted({0, 0, 0, 26}) == (Px{31, 46, 34, 255}));           // a = 0.102, a third of w = (0.357, 0.529, 0.398)
    CHECK(painted({255, 255, 255, 26}) == (Px{199, 214, 203, 255}));  // over white: the same water and two thirds of it
    std::vector<uint8_t> two = {200, 100, 50, 0, 200, 100, 50, 255};
    fmt::paint_map_water(two.data(), 2);
    CHECK(two == (std::vector<uint8_t>{200, 100, 50, 255, 12, 63, 53, 255}));
}

CM_TEST(map_pictures, what_the_content_database_says) {
    const fmt::MapPictureLinks l = fmt::link_map_pictures(database(), {});
    CHECK_EQ(l.error, std::string());
    const auto* zero = use(l, 103);
    CHECK(zero && zero->kind == Kind::Explored && zero->zoom == 0 && zero->floor == 1 && zero->text == 500);
    CHECK(use(l, 100) && use(l, 100)->zoom == fmt::MapPicture::kBackdrop);
    CHECK(use(l, 101) && use(l, 101)->kind == Kind::Unexplored);
    CHECK(use(l, 104) && use(l, 104)->kind == Kind::Plain);
    CHECK(use(l, 105) && use(l, 105)->kind == Kind::Cloud);
    CHECK(use(l, 157365) && use(l, 157366));   // floor 1 names no clouds: the program's own
    const auto* inside = use(l, 107);
    CHECK(inside && inside->kind == Kind::Inside && inside->floor == 2 && inside->map == 18 && inside->text == 501);
    CHECK_EQ(std::count_if(l.uses.begin(), l.uses.end(), [](const auto& u) { return u.file == 108; }), std::ptrdiff_t(1));
    CHECK_EQ(use(l, 108)->floor, -3);
    CHECK(l.maps.size() == 2 && l.maps[1].map == 18 && l.maps[1].file == 108);

    // Known pictures that are not where they were: nothing rather than wrong names.
    const std::vector<fmt::MapPictureAnchor> here = {{103, Kind::Explored, 0, 1}, {102, Kind::Explored, 1, 1}};
    const std::vector<fmt::MapPictureAnchor> gone = {{103, Kind::Explored, 2, 1}, {102, Kind::Explored, 1, 5}};
    CHECK(!fmt::link_map_pictures(database(), here).uses.empty());
    const fmt::MapPictureLinks none = fmt::link_map_pictures(database(), gone);
    CHECK(none.uses.empty() && !none.error.empty());
    CHECK(!fmt::link_map_pictures({}, {}).error.empty());
}

CM_TEST(map_pictures, names_without_texts) {
    const fmt::MapPictures m = named(fmt::link_map_pictures(database(), {}));
    const auto name = [&](uint32_t f) { return m.find(f) ? fmt::map_picture_label(*m.find(f)) : std::string(); };
    CHECK_EQ(name(103), std::string("Tyria, floor 1, explored, zoom 0"));
    CHECK_EQ(name(102), std::string("Tyria, floor 1, explored, zoom 1"));
    CHECK_EQ(name(100), std::string("Tyria, floor 1, explored, far view"));
    CHECK_EQ(name(106), std::string("The Mists, floor 7, explored, zoom 0"));
    CHECK_EQ(name(101), std::string("World map, not explored, zoom 0 and 1  (+1)"));
    CHECK_EQ(name(107), std::string("Inside a building, map 18, floor 2"));
    CHECK_EQ(name(300), std::string("Terrain paint, map 18"));
    CHECK_EQ(name(301), std::string("Terrain paint"));
    CHECK_EQ(name(5), std::string());
    // Only explored floors have water in their alpha.
    for (const fmt::MapPicture& p : m.all()) CHECK_EQ(p.water(), p.kind == Kind::Explored);
    CHECK(m.of_page(9001) == m.find(103) && m.of_page(9010) == m.find(107));
    CHECK(m.of_page(9002) == m.find(103));   // two pictures share it: the first one listed
    CHECK(!m.of_page(0) && !m.of_page(9004));
}

CM_TEST(map_pictures, the_file_keeps_everything) {
    fmt::MapPictures m = named(fmt::link_map_pictures(database(), {}));
    m.string_keys = 12;
    const std::string text = fmt::map_pictures_text(m, "rev 1");
    CHECK(text.find("\n+ 9001-3\n") != std::string::npos);   // pages that follow each other are one run
    const fmt::MapPictures back = fmt::parse_map_pictures(text, "rev 1");
    CHECK_EQ(back.all().size(), m.all().size());
    CHECK_EQ(back.string_keys, size_t(12));
    CHECK(back.pages() == m.pages());
    CHECK_EQ(back.find(108)->floor, -3);
    CHECK_EQ(fmt::map_pictures_text(back, "rev 1"), text);
    CHECK(fmt::parse_map_pictures(text, "rev 2").empty());
    CHECK(fmt::parse_map_pictures("", "rev 1").empty());
    for (size_t cut = 0; cut < text.size(); cut += 7) CHECK(fmt::parse_map_pictures(text.substr(0, cut), "rev 1").empty());
}
