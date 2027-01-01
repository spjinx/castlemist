/// @file
/// @brief Tests for the sound areas (world/sound_areas.h): the reader on hand-made packs, the shapes,
///        which area is heard where two overlap, the glide at a border, and how they join a map's sounds.

#include "test_framework.h"

#include "castlemist/world/frame.h"
#include "castlemist/world/map_sound_set.h"
#include "castlemist/world/script_start.h"
#include "castlemist/world/sound_areas.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

namespace cc = castlemist::cntc;
namespace cw = castlemist::world;
using Kind = cw::SoundAreaShape::Kind;

namespace {

cw::SoundArea sphere(float x, float radius, float fade) {
    cw::SoundArea a;
    a.region = true;
    a.shape.kind = Kind::Sphere;
    a.shape.pos[0] = x;
    a.shape.radius = radius;
    a.fade = fade;
    return a;
}

cw::SoundArea box(float x0, float x1, float fade) {   // 100 wide and 40 high, its foot at 0
    cw::SoundArea a;
    a.region = true;
    a.shape.kind = Kind::Prism;
    a.shape.points = {x0, 0, x1, 0, x1, 100, x0, 100};
    a.shape.low = -40;
    a.fade = fade;
    return a;
}

cw::SoundArea covering(cw::SoundArea a, int priority) {
    a.covers = true;
    a.priority = priority;
    return a;
}

float share(const cw::SoundArea& a, float x, float y, float z) {
    const float p[3] = {x, y, z};
    return cw::sound_area_share(a, p);
}

std::vector<float> nearest(const cw::SoundAreaShape& s, float x, float y, float z) {
    const float p[3] = {x, y, z};
    std::vector<float> q(3);
    cw::nearest_of_source(s, p, q.data());
    return q;
}

bool is(const std::vector<float>& a, const std::vector<float>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](float x, float y) { return std::fabs(x - y) < 1e-3f; });
}

/// A pack made by hand, as cntc::parse_pack gives one: numbers, pointers and file slots at places in its content.
struct HandPack {
    cc::Pack p;

    uint32_t object(uint32_t type, uint32_t bytes, uint32_t folder = 0) {
        cc::Object o;
        o.type = type;
        o.begin = static_cast<uint32_t>(p.content.size());
        o.end = o.begin + bytes;
        o.namespace_index = folder;
        p.content.resize(o.end, 0);
        p.objects.push_back(o);
        return o.begin;
    }
    cc::Object& owner(uint32_t at) {
        return *std::find_if(p.objects.begin(), p.objects.end(), [&](const cc::Object& o) { return at >= o.begin && at < o.end; });
    }
    void word(uint32_t at, uint32_t v) { std::memcpy(p.content.data() + at, &v, 4); }
    void number(uint32_t at, float v) { std::memcpy(p.content.data() + at, &v, 4); }
    void point(uint32_t at, uint32_t to) { owner(at).refs.push_back({at - owner(at).begin, 0, to, false}); }
    void file(uint32_t at, uint32_t slot) { owner(at).files.emplace_back(at - owner(at).begin, slot); }

    /// A region and its place: a box 10 x 20, z from -5 to 0. Its parts lie in the place's bytes, as in the archive.
    uint32_t region(uint32_t id, uint32_t folder) {
        const uint32_t a = object(cw::kSoundAreaType, 0x70, folder), l = object(cw::kLocationType, 0x120);
        const uint32_t shape = l + 0x50, corners = l + 0x70, body = l + 0x90, extra = l + 0xd0;
        word(a + 0x14, id);
        word(a + 0x28, 1);
        word(a + 0x2c, 1);
        point(a + 0x38, l);
        point(a + 0x40, body);
        number(a + 0x48, -20);
        word(l + 0x40, 3);
        point(l + 0x48, shape);
        point(shape, corners);
        word(shape + 8, 4);
        number(shape + 0x14, -5);
        const float xy[8] = {0, 0, 10, 0, 10, 20, 0, 20};
        for (uint32_t i = 0; i < 8; ++i) number(corners + 4 * i, xy[i]);
        file(body, 1);
        file(body + 0x10, 2);
        number(body + 0x18, 0.35f);
        number(body + 0x1c, 100);
        number(body + 0x20, 2);
        word(body + 0x24, static_cast<uint32_t>(-3));
        word(body + 0x28, 1);
        point(body + 0x30, extra);
        word(body + 0x38, 1);
        file(extra + 0x10, 3);
        number(extra + 0x18, -6);
        owner(a).code_name = "ABCDE.FGHIJ";
        return a;
    }
};

constexpr float kMetre = 1.0f / static_cast<float>(cw::kMetresPerMapUnit);

/// The map's own bed, and two covering boxes side by side, each with a sound of its own.
cw::MapSoundSet two_places() {
    cw::MapSoundSet s;
    for (int i = 0; i < 3; ++i) s.sounds.emplace_back();
    s.beds.push_back({0, cw::SoundTime::Always, false, -1});
    s.areas = {covering(box(0, 100, 50), 0), covering(box(100, 200, 50), 0)};
    for (uint32_t i = 0; i < 2; ++i) {
        cw::MapAreaBed b;
        b.bed.sound = i + 1;
        b.area = i;
        s.areaBeds.push_back(b);
    }
    return s;
}

float level(const cw::MapSoundSet& s, const cw::AreaListener& l, uint32_t bed) {
    for (const cw::HeardBed& h : l.beds(s, 12))
        if (h.bed == bed) return h.gain;
    return 0;
}

} // namespace

CM_TEST(sound_areas, an_area_is_read_with_its_shape_and_scripts) {
    HandPack h;
    h.region(77, 1);
    size_t lost = 0;
    const auto found = cw::find_sound_areas(h.p, &lost);
    CHECK_EQ(lost, 0u);
    CHECK_EQ(found.size(), 1u);
    if (found.empty()) return;
    const cw::SoundArea& a = found[0].area;
    CHECK_EQ(found[0].folder, 1u);
    CHECK_EQ(a.dataId, 77u);
    CHECK(a.region && a.underwater && !a.offAtStart && a.covers);
    CHECK_NEAR(a.volume, 0.1, 1e-6);
    CHECK_EQ(a.priority, -3);
    CHECK_NEAR(a.fade, 100, 1e-6);
    CHECK_NEAR(a.tall, 2, 1e-6);
    CHECK_NEAR(a.indoors, 0.35, 1e-6);
    CHECK_EQ(a.extras.size(), 1u);
    CHECK_NEAR(a.extras.at(0).volume, 0.501187, 1e-5);
    CHECK(a.shape.kind == Kind::Prism);
    CHECK_EQ(a.shape.points.size(), 8u);
    CHECK_NEAR(share(a, 5, 5, -2), 1, 1e-6);

    // Its map is the folder of domain 7 above it, and the scripts are places in the root pack's file list.
    std::vector<castlemist::cschema::ContentNamespace> folders(3);
    folders[0].name_code = u"MapAA", folders[0].domain = 7;
    folders[1].name_code = u"Sound", folders[1].domain = 8, folders[1].parent_index = 0;
    folders[2].name_code = u"Lonly", folders[2].domain = 3, folders[2].parent_index = 2;   // its own parent
    auto twice = found;
    twice.push_back(found[0]);
    twice[1].folder = 2;
    const cw::SoundAreaTable t = cw::join_sound_areas(twice, {500, 501, 502}, folders);
    CHECK_EQ(t.lost, 1u);
    CHECK_EQ(t.maps.size(), 1u);
    if (!t.maps.count("MapAA")) { CHECK(false); return; }
    const cw::SoundArea& j = t.maps.at("MapAA").at(0);
    CHECK_EQ(j.script, 501u);
    CHECK_EQ(j.inside, 502u);
    CHECK_EQ(j.extras.at(0).script, 0u);                  // a slot past the list is no file
    CHECK(j.name.empty());                                // a name nobody knows stays unknown
}

CM_TEST(sound_areas, broken_areas_are_left_out) {
    auto lost = [](auto&& spoil) {
        HandPack h;
        const uint32_t a = h.region(1, 0);
        spoil(h, a, a + 0x70);
        h.region(2, 0);                                   // the one after it still reads
        size_t n = 0;
        const auto found = cw::find_sound_areas(h.p, &n);
        return found.size() == 1 && found[0].area.dataId == 2 ? n : 99u;
    };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK_EQ(lost([&](HandPack& h, uint32_t a, uint32_t) { h.word(a + 0x28, 7); }), 1u);              // a kind there is not
    CHECK_EQ(lost([&](HandPack& h, uint32_t a, uint32_t) { h.owner(a).refs.clear(); }), 1u);          // no place
    CHECK_EQ(lost([&](HandPack& h, uint32_t, uint32_t l) { h.word(l + 0x40, 1); }), 1u);              // a shape there is not
    CHECK_EQ(lost([&](HandPack& h, uint32_t, uint32_t l) { h.word(l + 0x58, 0); }), 1u);              // no corner
    CHECK_EQ(lost([&](HandPack& h, uint32_t, uint32_t l) { h.word(l + 0x58, 0xFFFFFFFF); }), 1u);     // corners past the pack's end
    CHECK_EQ(lost([&](HandPack& h, uint32_t, uint32_t l) { h.number(l + 0x74, nan); }), 1u);
    CHECK_EQ(lost([&](HandPack& h, uint32_t, uint32_t l) { h.word(l + 0x90 + 0x38, 1000000); }), 1u); // that many extra scripts
    CHECK_EQ(lost([&](HandPack& h, uint32_t a, uint32_t) { for (auto& r : h.owner(a).refs) r.target_offset = 0xFFFFFFF0; }), 1u);
    cc::Pack cut;
    cut.objects.push_back({});
    cut.objects[0].type = cw::kSoundAreaType;
    cut.objects[0].end = 8;                               // its bytes are not there
    CHECK(cw::find_sound_areas(cut).empty());
}

CM_TEST(sound_areas, the_open_map_of_a_map_file_is_taken) {
    cw::SoundAreaTable t;
    t.maps["Story"].resize(5);
    t.maps["Open1"].resize(2);
    t.maps["Open2"].resize(3);
    cc::PackSet set;
    set.packs.emplace_back();
    set.packs[0].file_refs = {900, 901};
    auto map = [&](uint32_t id, uint32_t kind, uint32_t slot, const char* folder) {
        HandPack h;
        h.p = std::move(set.packs[0]);
        const uint32_t o = h.object(cw::kMapObjectType, 0x100);
        h.word(o + 0x28, id);
        h.word(o + 0x2c, kind);
        h.file(o + 0x68, slot);
        h.owner(o).strings.emplace_back(0xd8, folder);
        set.packs[0] = std::move(h.p);
        set.finish();
    };
    map(10, 4, 0, "Story");
    CHECK(cw::sound_areas_of(t, set, 900) == &t.maps["Story"]);
    map(30, 5, 0, "Open2");
    map(20, 5, 0, "Open1");
    map(5, 5, 0, "None_");                                // a map without areas is no choice
    CHECK(cw::sound_areas_of(t, set, 900) == &t.maps["Open1"]);
    CHECK(cw::sound_areas_of(t, set, 901) == nullptr);
    CHECK(cw::sound_areas_of(t, set, 0) == nullptr);
}

CM_TEST(sound_areas, a_region_fades_out_past_its_edge) {
    const cw::SoundArea s = sphere(0, 100, 50);
    CHECK_NEAR(share(s, 99, 0, 0), 1, 1e-6);
    CHECK_NEAR(share(s, 100, 0, 0), 1, 1e-6);
    CHECK_NEAR(share(s, 125, 0, 0), 0.5, 1e-5);
    CHECK_NEAR(share(s, 0, -125, 0), 0.5, 1e-5);
    CHECK_NEAR(share(s, 150, 0, 0), 0, 1e-6);

    cw::SoundArea b = box(0, 100, 50);
    CHECK_NEAR(share(b, 50, 50, -20), 1, 1e-6);
    CHECK_NEAR(share(b, 125, 50, -20), 0.5, 1e-5);
    CHECK_NEAR(share(b, 130, 140, -20), 0, 1e-5);         // past a corner it is the way to the corner: 50
    CHECK_NEAR(share(b, 50, 50, -65), 0.5, 1e-5);         // above it (up is -z)
    CHECK_NEAR(share(b, 50, 50, 25), 0.5, 1e-5);          // below it
    b.tall = 5;                                           // height counts a fifth
    CHECK_NEAR(share(b, 50, 50, -65), 0.9, 1e-5);
    b.tall = 0;                                           // at the height of the shape it is still heard, no division by zero
    CHECK_NEAR(share(b, 50, 50, -20), 1, 1e-6);
    CHECK_NEAR(share(b, 50, 50, -41), 0, 1e-6);
    b.fade = 0;
    CHECK_NEAR(share(b, 101, 50, -20), 0, 1e-6);

    cw::SoundArea c = sphere(0, 10, 100);                 // a cylinder region: half its height above, half below
    c.shape.kind = Kind::Cylinder;
    c.shape.height = 40;
    CHECK_NEAR(share(c, 9, 0, 20), 1, 1e-6);
    CHECK_NEAR(share(c, 60, 0, 0), 0.5, 1e-5);
    CHECK_NEAR(share(c, 0, 0, -70), 0.5, 1e-5);
    c.shape.kind = Kind::Point;
    CHECK_NEAR(share(c, 0, 0, 0), 0, 1e-6);
}

CM_TEST(sound_areas, a_shape_with_a_bay_and_either_winding_is_right) {
    cw::SoundArea a = box(0, 100, 10);
    a.shape.points = {0, 0, 100, 0, 100, 100, 60, 100, 60, 40, 40, 40, 40, 100, 0, 100};   // a U
    CHECK_NEAR(share(a, 50, 70, -20), 0, 1e-6);           // in the bay, 10 from both arms
    CHECK_NEAR(share(a, 45, 70, -20), 0.5, 1e-5);
    CHECK_NEAR(share(a, 20, 70, -20), 1, 1e-6);
    std::vector<float> back;
    for (size_t i = a.shape.points.size(); i; i -= 2) back.insert(back.end(), {a.shape.points[i - 2], a.shape.points[i - 1]});
    a.shape.points = back;
    CHECK_NEAR(share(a, 20, 70, -20), 1, 1e-6);
    CHECK_NEAR(share(a, 50, 70, -20), 0, 1e-6);
}

CM_TEST(sound_areas, a_source_sounds_from_its_nearest_point) {
    cw::SoundAreaShape s;
    s.pos[0] = 10;
    CHECK(is(nearest(s, 50, 0, 0), {10, 0, 0}));
    s.kind = Kind::Sphere;
    s.radius = 5;
    CHECK(is(nearest(s, 50, 0, 0), {15, 0, 0}));
    CHECK(is(nearest(s, 12, 1, 1), {12, 1, 1}));          // inside: right here
    s.kind = Kind::Cylinder;                              // stands on its point, 20 high
    s.height = 20;
    CHECK(is(nearest(s, 12, 0, -18), {12, 0, -18}));
    CHECK(is(nearest(s, 50, 0, 0), {15, 0, 0}));
    CHECK(is(nearest(s, 10, 0, -60), {10, 0, -10}));      // the client's own oddity: from outside its height is half as much
    cw::SoundAreaShape t;                                 // a river: thin at its start, wide at its end
    t.kind = Kind::Tube;
    t.points = {0, 0, 0, 2, 100, 0, 0, 10, 100, 100, 0, 10};
    CHECK(is(nearest(t, 50, 20, 0), {50, 6, 0}));
    CHECK(is(nearest(t, 50, 5, 0), {50, 5, 0}));
    CHECK(is(nearest(t, 120, 50, 0), {110, 50, 0}));
    CHECK(is(nearest(t, -20, 0, 0), {-2, 0, 0}));
    CHECK(is(nearest(t, 0, 100, 0), {90, 100, 0}));
    t.closed = true;                                      // and back to the start
    CHECK(!is(nearest(t, 0, 100, 0), {90, 100, 0}));
    t.points = {7, 8, 9, 1};                              // one point is no line
    CHECK(is(nearest(t, 0, 0, 0), {7, 8, 9}));
}

CM_TEST(sound_areas, the_higher_priority_is_served_first_and_the_map_gets_the_rest) {
    std::vector<cw::SoundArea> a = {covering(sphere(0, 100, 100), 1), covering(sphere(150, 100, 100), 5), sphere(0, 1000, 10)};
    const float here[3] = {0, 0, 0}, between[3] = {75, 0, 0}, far[3] = {5000, 0, 0};
    cw::SoundAreaMix m = cw::mix_sound_areas(a, here, false, false);
    CHECK_EQ(m.levels.size(), 3u);
    CHECK_EQ(m.levels.at(0).area, 1u);
    CHECK_NEAR(m.levels.at(0).outside, 0.5, 1e-5);        // 150 away, 50 past its edge
    CHECK_NEAR(m.levels.at(1).outside, 0.5, 1e-5);        // the rest, though the ear is inside it
    CHECK_NEAR(m.levels.at(2).outside, 1, 1e-6);          // one that is only added keeps its own
    CHECK_NEAR(m.map, 0, 1e-6);
    m = cw::mix_sound_areas(a, between, false, false);
    CHECK_EQ(m.in, 1);
    CHECK_NEAR(m.levels.at(0).outside, 1, 1e-6);
    CHECK_NEAR(m.levels.at(1).outside, 0, 1e-6);          // covered
    m = cw::mix_sound_areas(a, far, false, false);        // outside every area: only the map's own
    CHECK(m.levels.empty() && m.in == -1);
    CHECK_NEAR(m.map, 1, 1e-6);
    a[1].offAtStart = true;                               // one that is off covers nothing
    CHECK_EQ(cw::mix_sound_areas(a, between, false, false).in, 0);
    a[0].underwater = true;
    m = cw::mix_sound_areas(a, between, false, true);
    CHECK_EQ(m.levels.size(), 1u);
    CHECK_EQ(m.in, 0);
}

CM_TEST(sound_areas, indoors_the_outside_sound_goes_down) {
    std::vector<cw::SoundArea> a = {covering(sphere(0, 100, 100), 0), sphere(0, 100, 100)};
    a[0].inside = 5;
    a[0].indoors = 0.35f;
    const float p[3] = {150, 0, 0};
    const cw::SoundAreaMix out = cw::mix_sound_areas(a, p, false, false), in = cw::mix_sound_areas(a, p, true, false);
    CHECK_NEAR(out.levels.at(0).outside, 0.5, 1e-5);
    CHECK_NEAR(out.map, 0.5, 1e-5);
    CHECK_NEAR(in.levels.at(0).outside, 0.175, 1e-5);
    CHECK_NEAR(in.levels.at(0).inside, 0.5, 1e-5);
    CHECK_NEAR(in.levels.at(1).outside, 0.5, 1e-5);       // one that is only added stays
    CHECK_NEAR(in.map, 0.175, 1e-5);
    a[0].inside = 0;                                      // no inside sound: nothing changes indoors
    CHECK_NEAR(cw::mix_sound_areas(a, p, true, false).map, 0.5, 1e-5);

    std::vector<castlemist::model::Extractor::MapAreas::Area> rooms(1);
    rooms[0].points = {0, 0, 0, 100, 0, 0, 100, 100, 0, 0, 100, 0};
    rooms[0].height = 50;
    const float mid[3] = {50, 50, -40}, high[3] = {50, 50, -61}, beside[3] = {150, 50, -40}, low[3] = {50, 50, 9};
    CHECK(cw::ear_indoors(rooms, mid) && cw::ear_indoors(rooms, low));
    CHECK(!cw::ear_indoors(rooms, high) && !cw::ear_indoors(rooms, beside));
    rooms[0].flags = 2;
    CHECK(!cw::ear_indoors(rooms, mid));
    rooms[0].flags = 0;
    rooms[0].points.resize(5);
    CHECK(!cw::ear_indoors(rooms, mid));
}

CM_TEST(sound_areas, a_level_glides_without_a_jump_or_a_swing) {
    cw::SoundGlide g;
    float last = 0, biggest = 0;
    int half = 0;
    for (int i = 1; i <= 30; ++i) {
        g.step(0.1f, 1);
        CHECK(g.at >= last - 1e-4f && g.at < 1.02f);
        biggest = std::max(biggest, g.at - last);
        if (!half && g.at >= 0.5f) half = i;
        last = g.at;
    }
    CHECK(biggest < 0.25f);
    CHECK(half >= 3 && half <= 6);
    CHECK_NEAR(g.at, 1, 1e-3);
    g.step(60, 0);                                        // after a long pause it is there, not past it
    CHECK(g.at > -0.05f && g.at < 0.05f);
}

CM_TEST(sound_areas, a_border_is_crossed_without_a_gap) {
    const cw::MapSoundSet s = two_places();
    cw::AreaListener l;
    float at[3] = {50, 50, -20};
    l.step(s, at, false, 0);
    CHECK_NEAR(level(s, l, 0), 1, 1e-6);                  // it starts where it is, without a fade
    CHECK_NEAR(l.map(), 0, 1e-6);
    CHECK_EQ(l.in(), 0);
    float before = 1, other = 0;
    at[0] = 151;                                          // a jump past the other's border: the worst case
    for (int i = 0; i < 40; ++i) {
        l.step(s, at, false, 0.1f);
        const float a = level(s, l, 0), b = level(s, l, 1);
        CHECK(std::fabs(a - before) < 0.25f && std::fabs(b - other) < 0.25f);
        CHECK(a + b + l.map() > 0.9f);                    // never a hole
        before = a, other = b;
    }
    CHECK_EQ(l.in(), 1);
    CHECK_NEAR(before, 0, 1e-3);                          // and then it is forgotten
    CHECK_NEAR(other, 1, 1e-2);
    CHECK_EQ(l.beds(s, 12).size(), 1u);
    at[0] = 5000;
    for (int i = 0; i < 60; ++i) l.step(s, at, false, 0.1f);
    CHECK_NEAR(l.map(), 1, 1e-2);                         // outside all of them the map's own is back
    CHECK(l.beds(s, 12).empty());
    CHECK_EQ(l.in(), -1);
}

CM_TEST(sound_areas, a_map_without_areas_is_as_before) {
    cw::MapSoundSet s = two_places();
    s.areas.clear();
    s.areaBeds.clear();
    cw::AreaListener l;
    const float at[3] = {50, 50, -20}, right[3] = {0, 1, 0}, ahead[3] = {1, 0, 0};
    for (int i = 0; i < 3; ++i) l.step(s, at, false, 0.1f);
    CHECK_EQ(l.map(), 1.0f);
    CHECK_EQ(l.in(), -1);
    CHECK(l.beds(s, 12).empty());
    CHECK(cw::hear_sources(s, at, right, ahead, 12, false).empty());
}

CM_TEST(sound_areas, sources_are_heard_by_shape_volume_and_water) {
    cw::MapSoundSet s;
    s.sounds.emplace_back();
    s.sounds[0].byDistance.points = {{1.0f, 1.0f}, {51.0f, 0.0f}};
    cw::SoundArea river;
    river.shape.kind = Kind::Tube;
    river.shape.points = {-1000 * kMetre, 0, 0, 5 * kMetre, 1000 * kMetre, 0, 0, 5 * kMetre};
    river.volume = 0.5f;
    s.areas = {river};
    s.sources = {{0, 0}};
    const float right[3] = {0, 1, 0}, ahead[3] = {1, 0, 0};
    const float bank[3] = {300 * kMetre, -31 * kMetre, 0}, in[3] = {300 * kMetre, 2 * kMetre, 0};
    auto h = cw::hear_sources(s, bank, right, ahead, 12, false);
    CHECK_EQ(h.size(), 1u);
    if (h.empty()) return;
    CHECK_NEAR(h[0].metres, 26, 1e-2);                    // to its surface, not to its middle
    CHECK_NEAR(h[0].gain, 0.25, 1e-3);
    CHECK_NEAR(h[0].pan, 1, 1e-3);
    h = cw::hear_sources(s, in, right, ahead, 12, false);
    CHECK(h.size() == 1 && h[0].metres == 0 && h[0].pan == 0);
    CHECK(cw::hear_sources(s, in, right, ahead, 12, true).empty());   // not under water
    s.areas[0].underwater = true;
    CHECK_EQ(cw::hear_sources(s, in, right, ahead, 12, true).size(), 1u);
}

CM_TEST(sound_areas, an_area_brings_its_echo) {
    cw::MapSoundSet s = two_places();
    s.rooms.resize(2);
    s.areaRooms = {-1, 1};
    s.areaBeds.pop_back();                                // the second one plays nothing, and still turns its echo on
    cw::AreaListener l;
    float at[3] = {40, 50, -20};
    l.step(s, at, false, 0);
    CHECK_EQ(l.room(s), -1);
    at[0] = 160;
    for (int i = 0; i < 20; ++i) l.step(s, at, false, 0.1f);
    CHECK_EQ(l.room(s), 1);
}

CM_TEST(sound_areas, an_area_keeps_to_its_time_of_day) {
    cw::MapSoundSet s = two_places();
    s.areaBeds[0].bed.when = cw::SoundTime::Night;
    cw::AreaListener l;
    const float at[3] = {40, 50, -20};
    l.step(s, at, false, 0);
    CHECK(l.beds(s, 12).empty());
    CHECK_EQ(l.beds(s, 0).size(), 1u);
}

CM_TEST(sound_areas, a_scripts_programs_say_what_it_plays_and_how_often) {
    namespace ex = castlemist::extract;
    // The handler "tick" is marked: it plays "wind" by day, "owl" at night, each time 30 s later again. "hum" is a marked loop.
    auto word = [](std::vector<uint8_t>& c, const char* w) {
        c.insert(c.end(), {0x04, 0x02});
        const uint64_t t = castlemist::model::tokenizeBoneName(w);
        for (int i = 0; i < 8; ++i) c.push_back(static_cast<uint8_t>(t >> (8 * i)));
    };
    std::vector<uint8_t> c = {0x03, 0x01, 0, 0, 0xF0, 0x41};   // 30
    word(c, "tick");
    c.insert(c.end(), {0x12, 2, 0});                      // SetCue
    word(c, "isdaylight");
    c.insert(c.end(), {0x12, 3, 0, 0x0f, 0, 0});          // GetGlobalProperty; if not: over there
    const size_t jump = c.size() - 2;
    word(c, "wind");
    c.insert(c.end(), {0x12, 1, 0, 0x00});                // PlayMetaSound; end
    c[jump] = static_cast<uint8_t>(c.size());
    word(c, "owl");
    c.insert(c.end(), {0x12, 1, 0, 0x00});
    ex::SoundRunScript s;
    const char* names[] = {"wind", "owl", "hum"};
    for (int i = 0; i < 3; ++i) s.sounds.emplace(castlemist::model::tokenizeBoneName(names[i]), i);
    s.endless = {false, false, true};
    s.handlers.emplace(castlemist::model::tokenizeBoneName("tick"), 0);
    s.code.push_back(ex::decode_sound_code(c));
    CHECK(s.code[0].ok);
    s.firstHandlers = {0};
    s.firstSounds = {2};
    ex::SoundRunSet set;
    set.scripts = {s};
    const auto got = cw::started_sounds(set, 9, [](uint32_t, uint32_t) { return false; });
    CHECK_EQ(got.size(), 3u);
    if (got.size() != 3) return;
    CHECK(got[0].sound == 0 && got[0].day && !got[0].night && got[0].script == 9);
    CHECK_NEAR(got[0].every, 30, 1e-3);                   // at 30, 60, 90 and 120 s of each two minutes
    CHECK(got[1].sound == 1 && !got[1].day && got[1].night);
    CHECK(got[2].sound == 2 && got[2].day && got[2].night && got[2].every == 0);
    CHECK(cw::started_sounds({}, 9, [](uint32_t, uint32_t) { return false; }).empty());
}
