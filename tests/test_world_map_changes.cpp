/// @file
/// @brief What is another between two states of a map (castlemist/world/map_changes.h), on made-up maps.

#include "test_framework.h"

#include "castlemist/format/map_markers.h"
#include "castlemist/world/map_changes.h"

#include <cmath>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace w = castlemist::world;
using What = w::MapChange::What;
using How = w::MapChange::How;

namespace {

w::NotedProp prop(uint32_t model, float x, float y, float size = 1, float turn = 0, float reach = 100) {
    w::NotedProp p;
    p.file_id = model;
    p.pos = {x, y, -50};
    p.turn = {0, 0, turn};
    p.size = size;
    p.reach = reach;
    return p;
}

w::NotedGround flat(int nx, int ny, float height = 0) {
    w::NotedGround g;
    g.nx = nx;
    g.ny = ny;
    g.side = 100;
    g.west = -500;
    g.north = 500;
    g.z.assign(static_cast<size_t>(nx) * static_cast<size_t>(ny), height);
    return g;
}

w::NotedPart part(w::NotedPart::Kind kind, uint64_t key, uint64_t shape, float x = 0, float reach = 500) {
    w::NotedPart p;
    p.kind = kind;
    p.key = key;
    p.shape = shape;
    p.pos = {x, 0, 0};
    p.reach = reach;
    return p;
}

} // namespace

CM_TEST(map_changes, nothing_and_empty_states) {
    w::MapNote none, some;
    some.props = {prop(5, 0, 0), prop(5, 10, 0), prop(6, NAN, 0)};
    some.ground = flat(4, 4);
    some.parts = {part(w::NotedPart::Kind::Area, 1, 1)};
    CHECK(w::compare_maps(none, none).all.empty());
    CHECK(w::compare_maps(some, some).all.empty());
    CHECK_EQ(w::changes_summary(w::compare_maps(some, some)), std::string("Nothing you can see changed"));
    const auto all_new = w::compare_maps(none, some), all_gone = w::compare_maps(some, none);
    CHECK_EQ(w::changes_summary(all_new), std::string("2 props new, ground changed in 1 place, 1 zone new"));
    CHECK_EQ(w::changes_summary(all_gone), std::string("2 props gone, ground changed in 1 place, 1 zone gone"));
    CHECK_EQ(all_gone.count(What::Ground, How::Gone), 1u);
    CHECK_EQ(all_new.props_before, 0u);
    CHECK_EQ(all_new.props_now, 3u);
}

CM_TEST(map_changes, moved_or_gone_and_new) {
    w::MapNote a, b;
    a.props = {prop(5, 0, 0), prop(6, 0, 0), prop(7, 0, 0), prop(8, 5000, 0)};
    b.props = {prop(5, 400, 300), prop(6, w::kFarthestMove + 50, 0), prop(7, 2, 0), prop(9, 5005, 0)};
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(c.all.size(), 4u);
    CHECK_EQ(c.count(What::Prop, How::Moved), 1u);
    CHECK_EQ(c.count(What::Prop, How::New), 1u);
    CHECK_EQ(c.count(What::Prop, How::Gone), 1u);
    CHECK_EQ(c.count(What::Prop, How::Swapped), 1u);
    for (const auto& x : c.all) {
        if (x.how == How::Moved) {
            CHECK_EQ(x.after.file_id, 5u);
            CHECK_EQ(x.from[0], 0.0f);
            CHECK_EQ(x.at[0], 400.0f);
            CHECK_EQ(w::change_words(x), std::string("Moved 13 m"));   // 500 inches
        }
        if (x.how == How::Swapped) {
            CHECK_EQ(x.before.file_id, 8u);
            CHECK_EQ(x.after.file_id, 9u);
        }
        if (x.how == How::Gone) CHECK_EQ(w::change_thing(x), std::string("Model 6"));
    }
}

CM_TEST(map_changes, the_same_piece_under_another_number) {
    w::MapNote a, b;
    a.props = {prop(5, 0, 0), prop(6, 1000, 0), prop(7, 2000, 0), prop(8, 3000, 0)};
    b.props = {prop(15, 4, 0), prop(16, 1000, 0), prop(17, 2000, 0), prop(18, 3000, 0, 1, 1)};
    a.props[0].shape = b.props[0].shape = 77;      // the same shape
    a.props[1].shape = 77, b.props[1].shape = 78;  // another one
    a.props[3].shape = b.props[3].shape = 79;      // the same, but turned
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(c.same_shape, 1u);
    CHECK_EQ(c.count(What::Prop, How::Swapped), 3u);
    CHECK_EQ(c.all.size(), 3u);
}

CM_TEST(map_changes, many_equal_ones_in_a_row) {
    // A fence of 200 posts loses number 100: no other post moved.
    w::MapNote a, b;
    for (int i = 0; i < 200; ++i) {
        a.props.push_back(prop(5, static_cast<float>(i) * 40, 0));
        if (i != 100) b.props.insert(b.props.begin(), prop(5, static_cast<float>(i) * 40 + (i % 3 - 1) * 0.4f, 0));
    }
    auto c = w::compare_maps(a, b);
    CHECK_EQ(c.all.size(), 1u);
    CHECK(c.all[0].how == How::Gone);
    CHECK_EQ(c.all[0].at[0], 4000.0f);
    // The other way round it came.
    c = w::compare_maps(b, a);
    CHECK_EQ(c.all.size(), 1u);
    CHECK(c.all[0].how == How::New);
    // One of them went aside: only that one moved, from its own place.
    b = a;
    b.props[50].pos[1] = 200;
    c = w::compare_maps(a, b);
    CHECK_EQ(c.all.size(), 1u);
    CHECK(c.all[0].how == How::Moved);
    CHECK_EQ(c.all[0].from[0], 2000.0f);
    // Two on the very same place, of another size each.
    a.props = {prop(5, 0, 0, 1), prop(5, 0, 0, 2)};
    b.props = {prop(5, 0, 0, 2), prop(5, 0, 0, 1)};
    CHECK(w::compare_maps(a, b).all.empty());
}

CM_TEST(map_changes, turn_and_size_and_rounding) {
    w::MapNote a, b;
    a.props = {prop(5, 0, 0, 1, 0), prop(6, 0, 0, 1, 0), prop(7, 0, 0, 1, 3.14159f), prop(8, 0, 0, 1, 0.5f)};
    b.props = {prop(5, 0, 0, 1, 0.7853982f), prop(6, 0, 0, 1.5f, 0.1f), prop(7, 0, 0, 1, -3.14159f), prop(8, 0.6f, 0.4f, 1.004f, 0.506f)};
    b.props[3].prop = 77;   // only its number
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(c.all.size(), 2u);
    CHECK(c.all[0].how == How::Resized);
    CHECK_EQ(w::change_words(c.all[0]), std::string("50% larger"));
    CHECK(c.all[1].how == How::Turned);
    CHECK_EQ(w::change_words(c.all[1]), std::string("Turned 45\xC2\xB0"));
}

CM_TEST(map_changes, a_note_and_the_map_itself_are_the_same) {
    // What the note rounds must not look like a change, on either side.
    w::MapNote a;
    for (int i = 0; i < 500; ++i) {
        const auto f = static_cast<float>(i);
        auto p = prop(static_cast<uint32_t>(100 + i % 7), std::sin(f * 1.7f) * 30000, std::cos(f * 2.3f) * 20000, 0.3f + 0.013f * static_cast<float>(i % 50), std::sin(f) * 3.1f);
        p.turn[0] = std::cos(f) * 0.7f;
        p.turn[1] = std::sin(f * 3) * 1.5f;
        a.props.push_back(p);
    }
    a.ground = flat(20, 20);
    for (size_t i = 0; i < a.ground.z.size(); ++i) a.ground.z[i] = std::sin(static_cast<float>(i)) * 700.3f;
    const auto b = w::unpack_note(w::pack_note(a));
    CHECK(b.has_value());
    CHECK_EQ(b->props.size(), 500u);
    const auto c = w::compare_maps(a, *b);
    CHECK(c.all.empty());
    CHECK(w::compare_maps(*b, a).all.empty());
}

CM_TEST(map_changes, ground_in_places) {
    w::MapNote a, b;
    a.ground = flat(10, 10);
    b.ground = flat(10, 10);
    b.ground.z[11] = b.ground.z[12] = b.ground.z[22] = -100;    // up is less
    b.ground.z[88] = 40;
    b.ground.z[55] = 5;                                         // too little
    b.ground.z[5] = w::NotedGround::kNone;
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(w::changes_summary(c), std::string("Ground changed in 3 places"));
    CHECK_EQ(c.count(What::Ground, How::Raised), 1u);
    CHECK_EQ(c.count(What::Ground, How::Lowered), 1u);
    CHECK_EQ(c.count(What::Ground, How::Gone), 1u);
    CHECK_EQ(c.ground.at(1, 1), 100.0f);
    for (const auto& x : c.all) {
        if (x.how != How::Raised) continue;
        CHECK_EQ(x.squares.size(), 3u);
        CHECK_EQ(w::change_words(x), std::string("Up to 2.5 m higher"));
        CHECK_EQ(x.at[2], -100.0f);
    }
}

CM_TEST(map_changes, ground_of_another_fineness_and_size) {
    // One state in squares half as wide, and the map has grown to the west by one square.
    w::MapNote a, b;
    a.ground = flat(4, 4, -30);
    b.ground = flat(10, 8, -30);
    b.ground.side = 50;
    b.ground.west = -600;
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(c.ground.side, 100.0f);
    CHECK_EQ(c.ground.nx, 5);
    CHECK_EQ(c.ground.ny, 4);
    CHECK_EQ(c.all.size(), 1u);
    CHECK(c.all[0].how == How::New);
    CHECK_EQ(c.all[0].squares.size(), 4u);
    // Damaged numbers make no endless grid.
    b.ground.west = -1e12f;
    CHECK(w::compare_maps(a, b).ground.empty());
}

CM_TEST(map_changes, zones_water_and_plants) {
    using K = w::NotedPart::Kind;
    w::MapNote a, b;
    a.parts = {part(K::Area, 1, 10), part(K::Area, 2, 20, 900), part(K::River, 3, 30), part(K::Sea, 0, 0)};
    b.parts = {part(K::Area, 7, 10), part(K::Area, 2, 21, 900), part(K::Lake, 9, 90), part(K::Sea, 0, 1)};   // the first has another number only
    b.parts[1].reach = 800;
    b.parts[3].pos[2] = -100;
    for (uint64_t x = 0; x < 6; ++x) {
        const uint64_t cell = (x << 32) | 4;
        a.parts.push_back(part(K::Plants, cell, 5, static_cast<float>(x) * 1000));
        b.parts.push_back(part(K::Plants, cell, x < 2 || x == 5 ? 6 : 5, static_cast<float>(x) * 1000));
    }
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(w::changes_summary(c), std::string("Plants changed in 2 places, 1 water area new, 1 gone, 1 higher, 1 zone changed"));
    for (const auto& x : c.all) {
        if (x.what == What::Water && x.how == How::Raised) CHECK_EQ(w::change_words(x), std::string("2.5 m higher"));
        if (x.what == What::Plants && x.at[0] < 3000) CHECK_EQ(x.count, 2u);
    }
}

CM_TEST(map_changes, markers_only_when_both_sides_know_them) {
    const auto marker = [](castlemist::format::MarkerKind kind, uint32_t id, float x) {
        w::NotedMarker m;
        m.kind = static_cast<uint8_t>(kind);
        m.id = id;
        m.pos = {x, 0, 0};
        return m;
    };
    using MK = castlemist::format::MarkerKind;
    w::MapNote a, b;
    a.markers = {marker(MK::Waypoint, 5, 0), marker(MK::Waypoint, 6, 0), marker(MK::Vista, 0, 300), marker(MK::Vista, 0, 900)};
    b.markers = {marker(MK::Waypoint, 5, 800), marker(MK::Waypoint, 7, 0), marker(MK::Vista, 0, 900)};
    b.markers[1].name = "New Camp";
    CHECK(w::compare_maps(a, b).all.empty());
    a.markers_known = b.markers_known = true;
    const auto c = w::compare_maps(a, b);
    CHECK(c.markers_compared);
    CHECK_EQ(w::changes_summary(c), std::string("1 marker new, 2 gone, 1 moved"));
    const auto j = w::changes_json(c);
    CHECK_EQ(j["counts"]["marker"]["new"].get<int>(), 1);
    CHECK_EQ(j["changes"].size(), 4u);
}

CM_TEST(map_changes, the_biggest_first) {
    w::MapNote a, b;
    b.props = {prop(5, 0, 0, 1, 0, 30), prop(6, 9000, 0, 1, 0, 3000), prop(7, 20000, 0, 1, 0, 400)};
    const auto c = w::compare_maps(a, b);
    CHECK_EQ(c.all.size(), 3u);
    CHECK_EQ(c.all[0].after.file_id, 6u);
    CHECK_EQ(c.all[2].after.file_id, 5u);
    const auto j = w::changes_json(c, [](uint32_t id) { return id == 6 ? "Gate" : ""; });
    CHECK_EQ(j["changes"][0]["now"]["name"].get<std::string>(), std::string("Gate"));
    CHECK(!j["changes"][1]["now"].contains("name"));
}

CM_TEST(map_changes, a_hill_that_moved_a_step_is_not_the_biggest) {
    w::MapNote a, b;
    a.props = {prop(5, 0, 0, 1, 0, 6000), prop(6, 9000, 0, 1, 0, 200)};
    b.props = {prop(5, 20, 0, 1, 0, 6000), prop(6, 9000, 900, 1, 0, 200)};
    const w::MapChanges c = w::compare_maps(a, b);
    CHECK_EQ(c.all.size(), 2u);
    CHECK_EQ(c.all[0].after.file_id, 6u);
}
