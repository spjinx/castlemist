/// @file
/// @brief Tests for blend shapes moved by clips (clip_shapes.cpp): which tracks are weights, how
///        clips that play together share a shape, what a hand holds, and the vertices that come out.

#include "test_framework.h"

#include "castlemist/extract/clip_shapes.h"
#include "castlemist/native/granny_clips.hpp"
#include "castlemist/native/gw2model_types.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <string>
#include <vector>

using namespace castlemist::extract;
namespace gr = castlemist::granny;
namespace mdl = castlemist::model;

namespace {

// A clip whose tracks run straight from one weight to another over two seconds.
struct Run {
    const char* name;
    float from, to;
    int group = 1;
};
gr::Anim clip(const std::vector<Run>& runs) {
    gr::Anim a;
    a.valid = true;
    a.duration = 2;
    for (const Run& r : runs) {
        gr::VectorTrack t;
        t.name = r.name;
        t.group = r.group;
        t.curve.fmt = gr::F_K32fC32f;
        t.curve.degree = 1;
        t.curve.dim = 1;
        t.curve.vector = true;
        t.curve.knots = {0.0f, 2.0f};
        t.curve.controls = {r.from, r.to};
        a.vectorTracks.push_back(std::move(t));
    }
    gr::markShapeTracks(a, {1});
    return a;
}
uint64_t token(const char* name) { return mdl::tokenizeBoneName(name); }

// Four vertices with their normals up; "open" moves vertices 1 and 3, "wide" vertex 3 alone.
mdl::Mesh face(uint32_t fvf = 0) {
    mdl::Mesh m;
    m.fvf = fvf;
    m.vertices.resize(4);
    mdl::MorphTargetRaw open, wide;
    open.token = token("open");
    open.positions = {{1, {0, 0, 2}}, {3, {0, 0, 4}}};
    open.normals = {{3, {1, 0, 0}}};
    wide.token = token("wide");
    wide.positions = {{3, {10, 0, 0}}};
    m.morphTargets = {open, wide};
    return m;
}
ModelShapes one(const mdl::Mesh& m) {
    ModelShapes s;
    s.add(nullptr);
    s.add(file_shapes(m));
    return s;
}
ClipShapeWeights at(const gr::Anim& a, float seconds) {
    ClipShapeWeights w;
    w.add(a, seconds);
    return w;
}

} // namespace

CM_TEST(clip_shapes, a_clip_names_its_shape_tracks_by_group) {
    gr::Anim a = clip({{"Open", 0, 1}, {"scroll", 0, 1, 0}, {"wide", 0, 1}});
    CHECK_EQ(a.shapeTracks.size(), size_t{2});   // the second is another group's: a scrolling texture
    CHECK_EQ(a.shapeTracks[0].token, token("open"));
    CHECK_EQ(a.shapeTracks[1].track, 2u);
    gr::markShapeTracks(a, {});
    CHECK(a.shapeTracks.empty());

    mdl::AnimClip raw;
    CHECK(!clips_touch_shapes({raw}));
    raw.morphGroups = {1};
    CHECK(clips_touch_shapes({mdl::AnimClip{}, raw}));
}

CM_TEST(clip_shapes, weights_follow_the_clip_and_hold_at_its_ends) {
    const gr::Anim a = clip({{"open", 0, 3}});
    CHECK_NEAR(at(a, 0).of(token("open")), 0.0f, 1e-6f);
    CHECK_NEAR(at(a, 1).of(token("open")), 1.5f, 1e-6f);   // no limit at 1
    CHECK_NEAR(at(a, 9).of(token("open")), 3.0f, 1e-6f);
    CHECK_NEAR(at(a, -1).of(token("open")), 0.0f, 1e-6f);
    CHECK_EQ(at(a, 1).of(token("wide")), 0.0f);
    CHECK_EQ(at(a, std::numeric_limits<float>::quiet_NaN()).of(token("open")), 0.0f);
    CHECK_NEAR(at(clip({{"open", -1, -1}}), 1).of(token("open")), -1.0f, 1e-6f);   // nor at 0
}

// 2977646 has blow1, blow2 and blow3, which all read "blow": each shape of that name gets their mean.
CM_TEST(clip_shapes, tracks_of_one_name_are_averaged) {
    const gr::Anim a = clip({{"blow1", 1, 1}, {"blow2", 0, 0}, {"blow3", 0.5f, 0.5f}});
    CHECK_NEAR(at(a, 1).of(token("blow")), 0.5f, 1e-6f);
}

CM_TEST(clip_shapes, two_clips_share_a_shape_by_strength) {
    const gr::Anim a = clip({{"open", 1, 1}}), b = clip({{"open", 0, 0}, {"wide", 0.8f, 0.8f}}), none = clip({});
    ClipShapeWeights w;
    w.add(a, 0, 0.75f);
    w.add(b, 0, 0.25f);
    CHECK_NEAR(w.of(token("open")), 0.75f, 1e-6f);
    CHECK_NEAR(w.of(token("wide")), 0.8f, 1e-6f);   // the clip without the track has no say
    w.add(none, 0, 5.0f);
    CHECK_NEAR(w.of(token("open")), 0.75f, 1e-6f);
    w.clear();
    w.add(a, 0, 0.0f);   // plays at no strength
    CHECK_EQ(w.of(token("open")), 0.0f);
}

CM_TEST(clip_shapes, reads_the_files_shapes) {
    CHECK(file_shapes(mdl::Mesh{}) == nullptr);
    mdl::Mesh m = face();
    m.morphTargets.push_back(m.morphTargets[0]);             // the same name again
    m.morphTargets.push_back({token("still"), "", {{2, {0, 0, 0}}}, {}});   // changes nothing
    m.morphTargets.push_back({token("turn"), "", {}, {{0, {0, 1, 0}}}});    // only turns a normal
    m.morphTargets.push_back({token("bad"), "", {{99, {1, 1, 1}}}, {}});    // no such vertex
    const auto s = file_shapes(m);
    CHECK(s != nullptr);
    CHECK_EQ(s->shapes.size(), size_t{4});
    CHECK_EQ(s->shapes[2].name, std::string("open 2"));
    CHECK_EQ(s->shapes[3].name, std::string("turn"));
    CHECK(s->vertices == (std::vector<uint32_t>{0, 1, 3}));
    CHECK(!s->packedFrame && file_shapes(face(0x80))->packedFrame);
}

CM_TEST(clip_shapes, a_mesh_is_made_again_only_for_a_change_to_see) {
    ModelShapes s = one(face());
    CHECK(s.any());
    CHECK(s.update({}).empty());
    const gr::Anim a = clip({{"open", 0, 2}});
    CHECK(s.update(at(a, 0.0005f)).empty());   // under 0.001
    CHECK(s.update(at(a, 1.5f)) == std::vector<size_t>{1});
    CHECK_NEAR(s.weight("open"), 1.5f, 1e-6f);
    CHECK(s.update(at(a, 1.5005f)).empty());
    CHECK(s.update(at(a, 1.5f)).empty());
    const std::vector<ShapeOffset>& o = s.offsets(1);
    CHECK_EQ(o.size(), size_t{2});   // vertices 1 and 3
    CHECK_NEAR(o[0].place[2], 3.0f, 1e-5f);
    CHECK_NEAR(o[1].place[2], 6.0f, 1e-5f);
    CHECK_NEAR(o[1].normal[0], 1.5f, 1e-5f);
    CHECK(s.offsets(0).empty() && s.offsets(7).empty());

    // A clip without the track, and no clip: the file's own picture, exactly.
    CHECK_EQ(s.update(at(clip({{"other", 1, 1}}), 1)).size(), size_t{1});
    CHECK_EQ(s.weight("open"), 0.0f);
    CHECK_EQ(s.offsets(1)[1].place[2], 0.0f);

    ModelShapes none;
    none.add(nullptr);
    CHECK(!none.any() && none.update(at(a, 1)).empty() && !none.moved_by(a));
}

CM_TEST(clip_shapes, a_held_shape_wins_over_the_clip_until_released) {
    ModelShapes s = one(face());
    const gr::Anim a = clip({{"open", 0, 2}, {"wide", 1, 1}});
    s.update(at(a, 1));
    s.hold("open", 0.25f);
    s.hold("open", std::numeric_limits<float>::infinity());   // no weight at all
    CHECK_EQ(s.update(at(a, 1)).size(), size_t{1});
    CHECK_EQ(s.weight("open"), 0.25f);
    CHECK_EQ(s.weight("wide"), 1.0f);        // the others go on with the clip
    CHECK(s.update(at(a, 2)).empty());
    s.hold("open", 0.2504f);                 // a hand's small step is taken
    CHECK_EQ(s.update(at(a, 2)).size(), size_t{1});
    CHECK(s.held() == (std::vector<HeldShape>{{"open", 0.2504f}}));
    s.release();
    s.update(at(a, 2));
    CHECK_EQ(s.weight("open"), 2.0f);
    s.at_rest(1);                            // new vertices: made again though the weight is the same
    CHECK_EQ(s.update(at(a, 2)).size(), size_t{1});
}

CM_TEST(clip_shapes, knows_which_clips_move_the_shapes) {
    const ModelShapes s = one(face());
    CHECK(s.moved_by(clip({{"open", 0, 1}})));
    CHECK(!s.moved_by(clip({{"open", 1, 1}})));    // on, but still
    CHECK(!s.moved_by(clip({{"ears", 0, 1}})));    // another model's shape
}

CM_TEST(clip_shapes, normals_are_added_or_turned_as_the_file_keeps_them) {
    GVertex v{};
    v.px = 1;
    v.nz = v.tx = v.by = 1;
    ShapeOffset o;
    o.place[0] = 2;
    o.normal[0] = 1;
    GVertex plain = v, packed = v;
    shape_vertex(plain, o, false);
    CHECK_EQ(plain.px, 3.0f);
    CHECK(plain.nx == 1.0f && plain.nz == 1.0f && plain.tx == 1.0f);   // not one long
    shape_vertex(packed, o, true);
    const float h = std::sqrt(0.5f);
    CHECK_EQ(packed.px, 3.0f);
    CHECK_NEAR(packed.nx, h, 1e-6f);
    CHECK_NEAR(packed.nz, h, 1e-6f);
    CHECK_NEAR(packed.tx, h, 1e-6f);
    CHECK_NEAR(packed.tz, -h, 1e-6f);
    CHECK_NEAR(packed.by, 1.0f, 1e-6f);
    // A mirrored texture keeps its side.
    packed = v;
    packed.by = -1;
    shape_vertex(packed, o, true);
    CHECK_NEAR(packed.by, -1.0f, 1e-6f);
    CHECK_NEAR(packed.tx, h, 1e-6f);
}

CM_TEST(clip_shapes, raw_vertices_are_shaped_like_the_others) {
    ShapeOffset o;
    o.place[1] = -4;
    o.normal[0] = 1;
    // A place, four bytes that are not the shape's, then the frame: normal up, tangent x, bitangent y.
    uint8_t raw[28] = {};
    const float place[3] = {1, 2, 3};
    std::memcpy(raw, place, 12);
    raw[12] = 77;
    const uint8_t frame[12] = {255, 128, 128, 9, 128, 128, 255, 9, 128, 255, 128, 9};
    std::memcpy(raw + 16, frame, 12);
    shape_raw_vertex(raw, {28, 0, -1, 16}, o);
    float got[3];
    std::memcpy(got, raw, 12);
    CHECK(got[0] == 1 && got[1] == -2 && got[2] == 3);
    CHECK_EQ(int(raw[12]), 77);
    CHECK(raw[19] == 9 && raw[23] == 9 && raw[27] == 9);
    CHECK_NEAR(float(raw[18]), 218.0f, 1.0f);   // the normal's x: 0.707
    CHECK_NEAR(float(raw[16]), 218.0f, 1.0f);   // and z
    CHECK_NEAR(float(raw[22]), 218.0f, 1.0f);   // the tangent's x
    CHECK_NEAR(float(raw[20]), 37.0f, 1.0f);    // and z: -0.707
    CHECK_NEAR(float(raw[25]), 255.0f, 1.0f);

    float plain[6] = {1, 2, 3, 0, 0, 1};
    uint8_t bytes[24];
    std::memcpy(bytes, plain, 24);
    shape_raw_vertex(bytes, {24, 0, 12, -1}, o);
    std::memcpy(plain, bytes, 24);
    CHECK(plain[1] == -2 && plain[3] == 1 && plain[5] == 1);
}
