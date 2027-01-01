/// @file
/// @brief The state of a map as bytes and back (castlemist/world/map_note.h, map_notes.h).

#include "test_framework.h"

#include "castlemist/core/squeeze.h"
#include "castlemist/world/map_note.h"
#include "castlemist/world/map_notes.h"

#include <cmath>
#include <string>
#include <vector>

namespace w = castlemist::world;

namespace {

w::MapNote made_up() {
    w::MapNote n;
    for (int i = 0; i < 300; ++i) {
        w::NotedProp p;
        p.file_id = static_cast<uint32_t>(1000 + i % 11);
        const auto f = static_cast<float>(i);
        p.pos = {f * 133.7f - 20000, std::sin(f) * 9000, -f};
        p.turn = {0, 0.1f, std::cos(f) * 3};
        p.size = 0.5f + f / 100;
        p.reach = 10 + f;
        p.shape = i % 11 == 3 ? 0 : 0x80000000u + static_cast<uint32_t>(i % 11);
        n.props.push_back(p);
    }
    n.ground.nx = 5;
    n.ground.ny = 3;
    n.ground.side = 384;
    n.ground.west = -960;
    n.ground.north = 576;
    n.ground.z = {w::NotedGround::kNone, -10, -12, -11, 5, 6, 7, w::NotedGround::kNone, w::NotedGround::kNone, 0, 0, 0, 1, 2, -3000};
    w::NotedPart river;
    river.kind = w::NotedPart::Kind::River;
    river.key = 0x1234567890ABCDEFull;
    river.shape = 77;
    river.pos = {100, 200, -30};
    river.reach = 900;
    river.name = "A river";
    n.parts = {river};
    return n;
}

} // namespace

CM_TEST(map_note, comes_back_from_its_bytes) {
    const w::MapNote a = made_up();
    const auto bytes = w::squeezed_note(a);
    CHECK(!bytes.empty());
    const auto b = w::unsqueezed_note(bytes);
    CHECK(b.has_value());
    CHECK_EQ(b->props.size(), a.props.size());
    CHECK_EQ(b->ground.nx, 5);
    CHECK(b->ground.z == a.ground.z);
    CHECK_EQ(b->ground.north, 576.0f);
    CHECK_EQ(b->parts.size(), 1u);
    CHECK_EQ(b->parts[0].key, a.parts[0].key);
    CHECK_EQ(b->parts[0].name, std::string("A river"));
    CHECK(!b->markers_known);
    for (const auto& p : b->props) CHECK_EQ(p.shape, p.file_id == 1003 ? 0 : 0x80000000u + p.file_id - 1000);
    // Rounded once, it stays as it is.
    CHECK(w::pack_note(*b) == w::pack_note(a));
}

CM_TEST(map_note, empty_and_broken_numbers) {
    w::MapNote n;
    auto b = w::unpack_note(w::pack_note(n));
    CHECK(b.has_value());
    CHECK(b->props.empty() && b->ground.empty() && b->parts.empty());
    n.props.resize(3);
    n.props[1].pos[2] = NAN;
    n.props[2].turn[0] = INFINITY;
    b = w::unpack_note(w::pack_note(n));
    CHECK(b.has_value());
    CHECK_EQ(b->props.size(), 1u);
}

CM_TEST(map_note, damaged_bytes_are_no_note) {
    const auto good = w::pack_note(made_up());
    CHECK(!w::unpack_note({}).has_value());
    for (size_t n = 0; n < good.size(); n += 7) CHECK(!w::unpack_note(std::span(good).first(n)).has_value());
    // Any byte of it another one: never a crash, nor endless memory.
    for (size_t i = 0; i < good.size(); i += 3) {
        auto bad = good;
        bad[i] ^= 0xFF;
        w::unpack_note(bad);
    }
    auto squeezed = w::squeezed_note(made_up());
    squeezed.resize(squeezed.size() / 2);
    CHECK(!w::unsqueezed_note(squeezed).has_value());
    CHECK(!castlemist::core::unsqueeze(castlemist::core::squeeze(good), 10).has_value());   // larger than allowed
}

CM_TEST(map_note, markers_of_all_maps) {
    w::NotedMarker m;
    m.kind = 3;
    m.id = 44;
    m.name_text = 555;
    m.pos = {1, 2, -3};
    m.shape = 0xFFFFFFFFFFull;
    m.name = "Caf\xC3\xA9";
    const std::vector<std::pair<uint32_t, std::vector<w::NotedMarker>>> all{{7, {m, m}}, {9, {}}};
    const auto back = w::unpack_marker_notes(w::pack_marker_notes(all));
    CHECK(back.has_value());
    CHECK_EQ(back->size(), 2u);
    CHECK_EQ((*back)[0].second.size(), 2u);
    CHECK_EQ((*back)[0].second[1].name, m.name);
    CHECK_EQ((*back)[0].second[1].shape, m.shape);
    CHECK(!w::unpack_marker_notes({}).has_value());
}
