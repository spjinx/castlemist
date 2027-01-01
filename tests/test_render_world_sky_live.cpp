/// @file
/// @brief The Map window's moving sky and its lens flares: where a card, a
///        cloud and a flare are at a moment, that a still sky stays the picture
///        it was, and (device tests) that the live sky is the baked one at the
///        same moment, and that a flare goes out behind something.

#include "test_framework.h"
#include "anim_view_fixture.h"
#include "render_view_device.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/render/world_sky.h"
#include "castlemist/render/world_sky_live.h"
#include "castlemist/render/world_view.h"
#include "castlemist/world/world_scene.h"

#include "world_camera.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

namespace sky = castlemist::exportgltf::sky;
using Extractor = castlemist::model::Extractor;
using Card = Extractor::MapSkyCard;
using nlohmann::json;

constexpr double kPi = 3.14159265358979;
constexpr uint32_t kFlat = 1, kWaves = 10, kCells = 20, kGrey = 21;

sky::Image image(int w, int h, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    sky::Image i;
    i.width = w;
    i.height = h;
    for (int k = 0; k < w * h; ++k) i.rgba.insert(i.rgba.end(), {r, g, b, a});
    return i;
}

/// A grey-blue sky without haze, and a soft pattern that tiles (kWaves).
sky::SkyInputs plain_sky() {
    sky::SkyInputs in;
    in.sky.present = true;
    Extractor::MapSkyMode m;
    m.ne = m.sw = m.top = kFlat;
    in.sky.modes = {m, m};
    in.sky.params.dayBrightness = 1;
    in.sky.params.nightBrightness = 0.5f;
    in.sky.params.dayHazeFalloff = in.sky.params.nightHazeFalloff = 0.5f;
    in.hasCameraZ = true;
    in.textures[kFlat] = image(8, 8, 60, 80, 120);
    sky::Image waves = image(64, 64, 0, 0, 0);
    for (int y = 0; y < 64; ++y)
        for (int x = 0; x < 64; ++x) {
            uint8_t* p = &waves.rgba[static_cast<size_t>(y * 64 + x) * 4];
            const double u = 2 * kPi * (x + 0.5) / 64, v = 2 * kPi * (y + 0.5) / 64;
            p[0] = static_cast<uint8_t>(128 + 90 * std::sin(u));
            p[1] = static_cast<uint8_t>(128 + 90 * std::sin(v));
            p[2] = static_cast<uint8_t>(128 + 90 * std::cos(u + v));
            p[3] = static_cast<uint8_t>(150 + 90 * std::cos(u - v));
        }
    in.textures[kWaves] = waves;
    return in;
}

Card picture_card(float azimuth, float height, float scale) {
    Card c;
    for (Extractor::MapSkyCardAttr* a : {&c.day, &c.night}) {
        a->texture = kWaves;
        a->azimuth = azimuth;
        a->latitude = height;
        a->density = 0.8f;
        a->brightness = 1;
        a->scale[0] = a->scale[1] = scale;
        a->textureUV[0] = a->textureUV[3] = 0;
        a->textureUV[1] = a->textureUV[2] = 1;
    }
    return c;
}

Extractor::MapSkyCloudLayer clouds(float drift) {
    Extractor::MapSkyCloudLayer l;
    l.texture = kWaves;
    l.altitude = 3000;
    l.extent = 1;
    l.scale = 3;
    l.depth = 0.05f;
    Extractor::MapSkyCloudAttr a;
    a.brightness = 1;
    a.density = 0.6f;
    a.velocity[0] = drift;
    a.fadeWidth = 100;
    l.attributes = {a, a, a};
    return l;
}

uint32_t token(const std::string& name) {
    const std::string letters = "abcdefghiklmnopvrstuwxy";
    uint32_t v = 0;
    for (size_t i = name.size(); i-- > 0;) v = v * 23 + static_cast<uint32_t>(letters.find(name[i]));
    return v + 0x30000000u;
}
void set_constant(Card& c, const char* name, float x, float y = 0, float z = 0, float w = 0) {
    Card::Constant k;
    k.token = token(name);
    const float v[4] = {x, y, z, w};
    std::copy_n(v, 4, k.value);
    c.materialConstants.push_back(k);
}

float azimuth_of(const SkyLayer& l) {
    float m[2] = {0, 0};
    for (const auto& c : l.v.corner) m[0] += c[0], m[1] += c[1];
    return std::atan2(m[1], m[0]);
}

constexpr float kOrigin[3] = {0, 0, 0};

} // namespace

// What a card material and a lens flare store, from the bytes of a made-up env chunk.
CM_TEST(world_sky_live, reads_what_moves_from_an_env_chunk) {
    const auto field = [](const char* n, const char* k) { return json{{"name", n}, {"kind", k}}; };
    const auto ptr = [](const char* n, const char* s) {
        return json{{"name", n}, {"kind", "ptr"}, {"target", {{"kind", "struct"}, {"struct", s}}}};
    };
    const auto inside = [](const char* n, const char* s) { return json{{"name", n}, {"kind", "struct"}, {"type", s}}; };
    const auto many = [](const char* n, const char* s) {
        return json{{"name", n}, {"kind", "array_ptr"}, {"element", {{"kind", "struct"}, {"struct", s}}}};
    };
    json t;
    t["chunks"]["env"]["76"] = "TEnv";
    auto& y = t["types"];
    y["TEnv"]["fields"] = json::array({ptr("dataGlobal", "PackMapEnvDataGlobalV76")});
    y["PackMapEnvDataGlobalV76"]["fields"] = json::array({ptr("skyCards", "TCards")});
    y["TCards"]["fields"] = json::array({many("cards", "TCard")});
    y["TCard"]["fields"] =
        json::array({inside("day", "THalf"), inside("night", "THalf"), field("flags", "dword"), ptr("material", "TMaterial")});
    y["THalf"]["fields"] = json::array({field("speed", "float"), ptr("lensFlare", "TFlare")});
    y["TFlare"]["fields"] =
        json::array({many("atoms", "TAtom"), field("fadeBand", "float2"), field("opacityCoeff", "float"), field("flags", "byte")});
    y["TAtom"]["fields"] =
        json::array({field("rows", "dword"), field("columns", "dword"), field("start", "dword"), field("fps", "float"),
                     field("color", "byte4"), field("offset", "float2"), field("scale", "float2"),
                     field("baseRotation", "float"), field("cameraRotation", "float")});
    y["TMaterial"]["fields"] = json::array({inside("textureAnimation", "TMove"), inside("flipbook", "TFlip")});
    y["TMove"]["fields"] =
        json::array({field("textureAnimTranslation", "float2"), field("textureAnimScaleRangeX", "float2"),
                     field("textureAnimScaleRangeY", "float2"), field("textureAnimScaleSpeed", "float2"),
                     field("textureAnimRotation", "float"), field("texCoords", "dword")});
    y["TFlip"]["fields"] = json::array({field("rows", "dword"), field("columns", "dword"), field("start", "dword"),
                                        field("count", "dword"), field("fps", "float")});

    anim_fixture::Payload p;
    const size_t root = p.alloc(4), g = p.alloc(4), cards = p.alloc(8), card = p.alloc(8 + 8 + 4 + 4);
    p.ptr(root, g);
    p.ptr(g, cards);
    p.arr(cards, 1, card);
    p.f32(card, 0.25f);
    p.u32(card + 16, 0x60);
    const size_t flare = p.alloc(8 + 8 + 4 + 1), atom = p.alloc(4 * 4 + 4 + 8 + 8 + 8), material = p.alloc(40 + 20);
    p.ptr(card + 4, flare);
    p.arr(flare, 1, atom);
    p.f32(flare + 8, 0.5f);
    p.f32(flare + 12, 0.9f);
    p.f32(flare + 16, 0.75f);
    p.u8(flare + 20, 1);
    p.u32(atom, 2);
    p.u32(atom + 4, 4);
    p.u32(atom + 8, 3);
    p.f32(atom + 12, 6);
    p.u8(atom + 16, 10);
    p.u8(atom + 19, 200);
    p.f32(atom + 20, 1.5f);
    p.f32(atom + 32, 7);
    p.f32(atom + 40, 2);
    p.ptr(card + 20, material);
    p.f32(material + 4, -0.5f);
    p.f32(material + 12, 3);
    p.f32(material + 32, 0.1f);
    p.u32(material + 36, 6);
    p.u32(material + 40, 2);
    p.u32(material + 52, 4);
    p.f32(material + 56, 1.25f);
    const auto bytes = anim_fixture::make_packfile("mapc", {{"env", 76, p.b}});
    const Extractor::MapSky s = Extractor(bytes, t).parseMapSky();
    CHECK_EQ(s.cards.size(), size_t{1});
    if (s.cards.size() != 1) return;
    const Card& c = s.cards[0];
    CHECK_EQ(c.flags, 0x60u);
    CHECK_NEAR(c.day.speed, 0.25f, 1e-6f);
    CHECK(c.day.flare.present);
    CHECK_FALSE(c.night.flare.present);
    CHECK_NEAR(c.day.flare.fadeBand[1], 0.9f, 1e-6f);
    CHECK_NEAR(c.day.flare.opacityCoeff, 0.75f, 1e-6f);
    CHECK_EQ(int(c.day.flare.flags), 1);
    CHECK_EQ(c.day.flare.atoms.size(), size_t{1});
    if (c.day.flare.atoms.size() == 1) {
        const auto& a = c.day.flare.atoms[0];
        CHECK_EQ(a.columns, 4u);
        CHECK_EQ(a.start, 3u);
        CHECK_NEAR(a.fps, 6.0f, 1e-6f);
        CHECK_EQ(int(a.color[0]), 10);
        CHECK_EQ(int(a.color[3]), 200);
        CHECK_NEAR(a.offset[0], 1.5f, 1e-6f);
        CHECK_NEAR(a.scale[1], 7.0f, 1e-6f);
        CHECK_NEAR(a.cameraRotation, 2.0f, 1e-6f);
    }
    CHECK_NEAR(c.textureAnimation.translation[1], -0.5f, 1e-6f);
    CHECK_NEAR(c.textureAnimation.scaleRangeX[1], 3.0f, 1e-6f);
    CHECK_NEAR(c.textureAnimation.rotation, 0.1f, 1e-6f);
    CHECK_EQ(c.textureAnimation.texCoords, 6u);
    CHECK_EQ(c.flipbook.rows, 2u);
    CHECK_EQ(c.flipbook.count, 4u);
    CHECK_NEAR(c.flipbook.fps, 1.25f, 1e-6f);
}

CM_TEST(world_sky_live, a_texture_slides_turns_and_grows) {
    Card::TextureAnimation a;
    float A[4], B[4];
    const auto at = [&](double clock, float u, float v, float out[2]) {
        sky_card_transform(a, clock, A, B);
        out[0] = A[0] * u + A[1] * v + A[2] + A[3];
        out[1] = B[0] * u + B[1] * v + B[2] + B[3];
    };
    float p[2];
    a.translation[0] = 0.25f;
    at(2, 0.5f, 0.5f, p);   // the middle of the texture starts at its corner, as the client writes it
    CHECK_NEAR(p[0], 0.5f, 1e-6f);
    CHECK_NEAR(p[1], 0.0f, 1e-6f);
    at(6, 0.5f, 0.5f, p);
    CHECK_NEAR(p[0], 0.5f, 1e-6f);   // held below 1
    a = {};
    a.rotation = static_cast<float>(kPi / 2);
    at(1, 1, 0.5f, p);   // a quarter turn: right becomes down
    CHECK_NEAR(p[0], 0.0f, 1e-5f);
    CHECK_NEAR(p[1], 0.5f, 1e-5f);
    a = {};
    a.scaleRangeX[0] = 1;
    a.scaleRangeX[1] = 2;
    a.scaleSpeed[0] = 0.5f;
    const float want[] = {1, 1.5f, 2, 1.5f, 1, 1.5f};
    for (int k = 0; k < 6; ++k) {
        sky_card_transform(a, k, A, B);
        CHECK_NEAR(A[0], want[k], 1e-5f);
        CHECK_NEAR(B[1], 1.0f, 1e-6f);
    }
    a.scaleRangeX[1] = 1;   // no room to grow
    sky_card_transform(a, 9, A, B);
    CHECK_NEAR(A[0], 1.0f, 1e-6f);
    a.scaleRangeX[0] = 0.2f;   // a range that does not hold 1 starts at its near end
    a.scaleRangeX[1] = 0.4f;
    a.scaleSpeed[0] = 0;
    sky_card_transform(a, 0, A, B);
    CHECK_NEAR(A[0], 0.4f, 1e-6f);
}

CM_TEST(world_sky_live, a_flipbook_goes_round) {
    const Card::Flipbook f{2, 2, 1, 4, 2.0f};
    float cell[4], next[4], blend = 0;
    sky_card_flipbook(f, 0.25, cell, next, blend);   // picture 1, then 2
    CHECK_NEAR(blend, 0.5f, 1e-6f);
    CHECK_NEAR(cell[0], 0.5f, 1e-6f);
    CHECK_NEAR(cell[1], 1.0f, 1e-6f);
    CHECK_NEAR(cell[2], 0.0f, 1e-6f);
    CHECK_NEAR(next[0], 0.0f, 1e-6f);
    CHECK_NEAR(next[2], 0.5f, 1e-6f);
    sky_card_flipbook(f, 1.5, cell, next, blend);   // the fourth is picture 0, then 1 again
    CHECK_NEAR(cell[0], 0.0f, 1e-6f);
    CHECK_NEAR(cell[2], 0.0f, 1e-6f);
    CHECK_NEAR(next[0], 0.5f, 1e-6f);
}

CM_TEST(world_sky_live, a_still_sky_stays_the_picture_it_was) {
    sky::SkyInputs in = plain_sky();
    in.sky.cards = {picture_card(0.3f, 0.3f, 4)};
    in.sky.clouds = {clouds(0)};
    std::vector<std::string> notes, before, after;
    const auto live = make_world_sky_live(in, notes);
    CHECK(live != nullptr);
    if (!live) return;
    CHECK(notes.empty());
    for (size_t k = 0; k < 3; ++k) {
        CHECK_FALSE(live->live[k]);
        CHECK_FALSE(live->runs[k]);
    }
    std::vector<WorldSkyImage> was = bake_world_sky(in, 128, before, true);
    add_dusk_sky(was);
    const std::vector<WorldSkyImage> is = bake_world_sky_live(in, 128, after, live.get());
    CHECK_EQ(is.size(), was.size());
    CHECK_EQ(is.size(), size_t{3});
    CHECK(before == after);
    for (size_t k = 0; k < std::min(is.size(), was.size()); ++k) {
        CHECK_EQ(is[k].mode, was[k].mode);
        CHECK_FALSE(is[k].bare);
        CHECK(is[k].rgba == was[k].rgba);
    }
}

CM_TEST(world_sky_live, only_the_hour_that_moves_is_live) {
    sky::SkyInputs in = plain_sky();
    Card c = picture_card(0.3f, 0.3f, 4);
    c.night.density = 0;
    c.day.speed = 0.1f;
    in.sky.cards = {c, picture_card(2, 0.3f, 4)};
    std::vector<std::string> notes;
    auto live = make_world_sky_live(in, notes);
    CHECK_EQ(notes.size(), size_t{1});
    CHECK(live->live[0] && live->runs[0]);
    CHECK_FALSE(live->live[1]);
    CHECK(live->live[2] && live->runs[2]);
    std::vector<std::string> w;
    const std::vector<WorldSkyImage> modes = bake_world_sky_live(in, 128, w, live.get());
    CHECK_EQ(modes.size(), size_t{3});
    if (modes.size() == 3) {
        CHECK(modes[0].bare);
        CHECK_FALSE(modes[1].bare);
        CHECK(modes[2].bare);
        const std::vector<WorldSkyImage> whole = bake_world_sky(in, 128, w, true);
        CHECK(modes[1].rgba == whole[1].rgba);
        CHECK(modes[0].rgba != whole[0].rgba);
        const auto bare = bake_world_sky(in, 128, w, true, {true, true});
        CHECK_EQ(int(modes[2].rgba[0]), (bare[0].rgba[0] + bare[1].rgba[0] + 1) / 2);
    }
    // A card over a place on the map moves with the camera, not with the clock.
    c = picture_card(0, 0, 4);
    c.flags = 0x18;
    c.location[1] = 1000;
    in.sky.cards = {c};
    live = make_world_sky_live(in, notes);
    CHECK(live->live[0]);
    CHECK_FALSE(live->runs[0]);
    auto l = live->layers(0, 0, kOrigin);
    CHECK_EQ(l.size(), size_t{1});
    if (l.empty()) return;
    CHECK_NEAR(azimuth_of(l[0]), static_cast<float>(kPi / 2), 1e-5f);
    const float wide = std::fabs(l[0].v.corner[0][0] - l[0].v.corner[2][0]);
    const float back[3] = {0, -1000, 0};   // twice as far: half as large
    l = live->layers(0, 0, back);
    CHECK_NEAR(std::fabs(l[0].v.corner[0][0] - l[0].v.corner[2][0]), wide / 2, wide * 1e-4f);
    // Without a place, or under water only: not shown.
    in.sky.cards[0].location[1] = 0;
    CHECK(make_world_sky_live(in, notes)->layers(0, 0, kOrigin).empty());
    in.sky.cards[0].flags = 0x80;
    CHECK(make_world_sky_live(in, notes)->layers(0, 0, kOrigin).empty());
}

CM_TEST(world_sky_live, cards_turn_and_clouds_drift) {
    sky::SkyInputs in = plain_sky();
    Card c = picture_card(0.5f, 0.2f, 4);
    c.day.speed = 0.1f;
    c.night.speed = 0.3f;
    c.night.density = 0.4f;
    in.sky.cards = {c};
    in.sky.clouds = {clouds(100)};
    in.sky.clouds.push_back(in.sky.clouds[0]);
    in.sky.clouds[1].altitude = 9000;
    std::vector<std::string> notes;
    const auto live = make_world_sky_live(in, notes);
    CHECK_NEAR(azimuth_of(live->layers(0, 0, kOrigin)[0]), 0.5f, 1e-5f);
    CHECK_NEAR(azimuth_of(live->layers(0, 4, kOrigin)[0]), 0.9f, 1e-5f);
    CHECK_NEAR(azimuth_of(live->layers(1, 4, kOrigin)[0]), 1.7f, 1e-5f);
    const auto dusk = live->layers(kWorldSkyDusk, 4, kOrigin);
    CHECK_EQ(dusk.size(), size_t{3});
    if (dusk.size() != 3) return;
    CHECK_NEAR(azimuth_of(dusk[0]), 1.3f, 1e-5f);
    CHECK_NEAR(dusk[0].v.skyparb[0], 0.6f, 1e-6f);
    CHECK_NEAR(dusk[0].v.time[1], 0.5f, 1e-6f);
    // The clouds: the farther first; the wind and the camera slide the texture the same way.
    CHECK(dusk[1].kind == SkyLayerKind::Cloud);
    CHECK_NEAR(dusk[1].v.corner[0][2], -9000.0f, 1e-2f);
    const auto drift = [&](double clock, float x) {
        const float eye[3] = {x, 0, 0};
        return live->layers(0, clock, eye)[2].v.material[0][1];
    };
    CHECK_NEAR(drift(5, 0), drift(0, 500), 1e-5f);
    CHECK_NEAR(drift(5, 0) - drift(0, 0), 500.0f * 3 / (2 * 24576.0f), 1e-5f);
    CHECK(live->layers(2, 0, kOrigin).empty());   // a sky mode without settings
    // From above, a layer that is over the land stays overhead; one between the hills is below.
    const float above[3] = {0, 0, -90000};
    const auto down = [&](float ground) {
        for (const SkyLayer& l : live->layers(0, 0, above, ground))
            if (l.kind == SkyLayerKind::Cloud) return l.v.corner[0][2];
        return 0.0f;
    };
    CHECK(down(0) < 0);
    CHECK(down(80000) > 0);
}

CM_TEST(world_sky_live, a_flare_lies_on_the_line_through_the_middle) {
    sky::SkyInputs in = plain_sky();
    Card c = picture_card(0, 0.1f, 2);
    c.day.density = 0;   // a flare without a picture shines all the same
    auto& f = c.day.flare;
    f.present = true;
    f.textures = {kGrey};
    f.opacityCoeff = 0.5f;
    f.fadeBand[0] = 0.8f;
    f.fadeBand[1] = 1;
    Extractor::MapLensFlare::Atom a;
    a.color[0] = 51;    // blue
    a.color[2] = 255;   // red
    a.color[3] = 255;
    a.scale[0] = 2;
    a.scale[1] = 1;
    f.atoms = {a, a, a};
    f.atoms[1].offset[0] = 1;
    f.atoms[2].offset[0] = 2;
    in.textures[kGrey] = image(4, 4, 128, 128, 128);
    in.sky.cards = {c};
    std::vector<std::string> notes;
    const auto live = make_world_sky_live(in, notes);
    CHECK(live->has_flares(0));
    CHECK_FALSE(live->has_flares(1));
    CHECK_FALSE(live->flares_run(0));
    CHECK_FALSE(live->live[0]);
    const float east[3] = {1, 0, 0}, south[3] = {0, -1, 0}, up[3] = {0, 0, -1};
    const auto draws = live->flares(0, 0, kOrigin, east, south, up);
    CHECK_EQ(draws.size(), size_t{1});
    CHECK(live->flares(1, 0, kOrigin, east, south, up).empty());
    CHECK(live->flares(kWorldSkyDusk, 0, kOrigin, east, south, up).empty());
    if (draws.empty()) return;
    const SkyFlareDraw& d = draws[0];
    CHECK_EQ(d.quads.size(), size_t{3});
    if (d.quads.size() != 3) return;
    const float height = std::tan(static_cast<float>(0.1 * kPi / 2)) * 40;
    const float z[3] = {-height, 0, height};   // at the light, in the middle, across from it
    for (size_t q = 0; q < 3; ++q) {
        float m[3] = {0, 0, 0};
        for (const auto& corner : d.quads[q].corner)
            for (int k = 0; k < 3; ++k) m[k] += corner[k] / 4;
        CHECK_NEAR(m[0], 40.0f, 1e-3f);
        CHECK_NEAR(m[1], 0.0f, 1e-3f);
        CHECK_NEAR(m[2], z[q], 1e-3f);
    }
    const auto& q = d.quads[0];
    CHECK_NEAR(std::fabs(q.corner[0][1] - q.corner[2][1]), 4.0f, 1e-3f);
    CHECK_NEAR(std::fabs(q.corner[0][2] - q.corner[1][2]), 2.0f, 1e-3f);
    CHECK_NEAR(q.color[0], 1.0f, 1e-6f);
    CHECK_NEAR(q.color[2], 0.2f, 1e-6f);
    CHECK_NEAR(q.color[3], 0.5f, 1e-6f);
    // Behind the camera there is none; flag 1 makes it larger away from the light.
    const float west[3] = {-1, 0, 0}, north[3] = {0, 1, 0};
    CHECK(live->flares(0, 0, kOrigin, west, north, up).empty());
    in.sky.cards[0].day.flare.flags = 1;
    in.sky.cards[0].day.latitude = 0.5f;
    const float side[3] = {0.8f, 0.6f, 0}, right[3] = {0.6f, -0.8f, 0};
    const auto grown = make_world_sky_live(in, notes)->flares(0, 0, kOrigin, side, right, up);
    CHECK_EQ(grown.size(), size_t{1});
    if (grown.empty()) return;
    const float cosine = 0.8f * std::cos(static_cast<float>(kPi / 4)), size = 3 - 2 * cosine * cosine;
    float across = 0;
    for (int k = 0; k < 3; ++k) across += std::pow(grown[0].quads[0].corner[0][k] - grown[0].quads[0].corner[2][k], 2.0f);
    CHECK_NEAR(std::sqrt(across), 4 * size, 1e-3f);
}

namespace {

HWND window(int w, int h) {
    WNDCLASSA wc{};
    wc.lpfnWndProc = DefWindowProcA;
    wc.hInstance = GetModuleHandleA(nullptr);
    wc.lpszClassName = "cm_test_world_sky_live";
    RegisterClassA(&wc);
    return CreateWindowExA(0, wc.lpszClassName, "world_sky_live test", WS_POPUP, 0, 0, w, h, nullptr, nullptr, wc.hInstance, nullptr);
}

constexpr int W = 160, H = 120;

/// The view's picture, red, green, blue from the top left.
std::vector<int> shot(WorldView& v, const WorldCamera& cam) {
    v.render(cam);
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    const std::string path = std::string(tmp) + "cm_world_sky_live_" + std::to_string(GetCurrentProcessId()) + ".bmp";
    std::vector<int> out;
    if (!v.save_screenshot(path.c_str())) return out;
    std::vector<uint8_t> b;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        uint8_t buf[65536];
        for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) b.insert(b.end(), buf, buf + n);
        std::fclose(f);
    }
    DeleteFileA(path.c_str());
    const size_t stride = static_cast<size_t>((W * 3 + 3) & ~3);
    if (b.size() < 54 + stride * H) return out;
    for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
            for (int k = 2; k >= 0; --k) out.push_back(b[54 + static_cast<size_t>(H - 1 - y) * stride + static_cast<size_t>(x * 3 + k)]);
    return out;
}
const int* pixel(const std::vector<int>& s, int x, int y) { return &s[static_cast<size_t>(y * W + x) * 3]; }

WorldCamera looking(float azimuth, float height) {
    WorldCamera c;
    c.fwd[0] = std::cos(height) * std::cos(azimuth);
    c.fwd[1] = std::cos(height) * std::sin(azimuth);
    c.fwd[2] = -std::sin(height);
    return c;
}

struct Window {
    HWND h = window(W, H);
    ~Window() { if (h) DestroyWindow(h); }
};

} // namespace

// The shaders against the baker's own formulas: at one moment the live sky is the picture the full bake gives,
// a lit and hazy card, a flowing one and the clouds together. The second moment is not 0, so the flow has moved.
CM_TEST(world_sky_live, the_live_sky_is_the_baked_one_at_the_same_moment) {
    Window wnd;
    if (!wnd.h) SKIP_NO_DEVICE("no window");
    sky::SkyInputs in = plain_sky();
    auto& p = in.sky.params;
    p.dayHazeBottom = p.nightHazeBottom = 0.2f;
    p.dayHazeDensity = 0.7f;
    p.nightHazeDensity = 0.3f;
    p.dayLightIntensity = 0.8f;
    p.nightLightIntensity = 0.5f;
    Extractor::MapHaze h;
    h.farColor[0] = 0.7f; h.farColor[1] = 0.6f; h.farColor[2] = 0.5f; h.farColor[3] = 1;
    in.sky.haze = {h, h};
    Extractor::MapEnvLight l;
    l.present = true;
    l.sunColor[0] = 1; l.sunColor[1] = 0.8f; l.sunColor[2] = 0.5f;
    l.sunDir[0] = -0.6f; l.sunDir[1] = 0; l.sunDir[2] = 0.8f;
    l.fillColor[0] = 0.4f; l.fillColor[1] = 0.5f; l.fillColor[2] = 0.7f;
    l.sunIntensity = l.fillIntensity = 1;
    in.sky.lighting = {l, l};
    Card lit = picture_card(0.25f, 0.35f, 7), flow = picture_card(-0.3f, 0.45f, 8);
    for (Extractor::MapSkyCardAttr* a : {&lit.day, &lit.night}) {
        a->hazeDensity = 0.8f;
        a->lightIntensity = 0.9f;
        a->minHaze = 0.1f;
    }
    flow.materialFile = kSkyFlowMaterial;
    for (int k = 0; k < 5; ++k) flow.materialTextures.push_back({kWaves, {0, 1, 1, 0}});
    set_constant(flow, "colorl", 0.3f, 0.1f, 0.05f);
    set_constant(flow, "colorh", 0.5f, 0.4f, 0.2f);
    set_constant(flow, "fireduv", 0.05f, 0.03f, 1, 1.5f);
    set_constant(flow, "flowspd", 0.11f);
    set_constant(flow, "flowuv", 0.02f, 0, 1, 1);
    set_constant(flow, "flowbuv", 0.03f, 0, 1, 1);
    set_constant(flow, "firedfl", 0.1f);
    set_constant(flow, "ramprmp", 0.2f, 1);
    set_constant(flow, "firesfl", 0.1f);
    set_constant(flow, "opacity", 0.6f);
    in.sky.cards = {lit, flow};
    in.sky.clouds = {clouds(0)};
    in.cameraZ = -200;

    std::vector<std::string> notes;
    const auto live = make_world_sky_live(in, notes);
    CHECK(live->live[0] && live->live[1]);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    v.set_world(castlemist::world::WorldScene{});
    v.set_sky(bake_world_sky_live(in, 1024, notes, live.get()), live);
    WorldCamera cam = looking(0, 0.75f);
    cam.pos[2] = in.cameraZ;
    for (const int mode : {0, 1}) {
        v.set_sky_time(mode ? WorldSkyTime::Night : WorldSkyTime::Day);
        for (const double clock : {0.0, 2.3}) {
            v.set_time(clock);
            const std::vector<int> got = shot(v, cam);
            CHECK_EQ(v.stats().skyLayers, 3);
            sky::ApproxInputs ai = sky::approx_inputs(in, static_cast<size_t>(mode));
            ai.time = static_cast<float>(clock);
            const auto full = sky::make_sky_sampler(in.sky, static_cast<size_t>(mode), in.textures, nullptr, &ai);
            ai.overlays = false;
            const auto bare = sky::make_sky_sampler(in.sky, static_cast<size_t>(mode), in.textures, nullptr, &ai);
            CHECK(!got.empty() && full.ok);
            if (got.empty() || !full.ok) return;
            int worst = 0, covered = 0;
            double sum = 0;
            for (int y = 0; y < H; y += 3)
                for (int x = 0; x < W; x += 3) {
                    float at[3], d[3], u[3];
                    world_camera_ray(cam, W, H, x, y, at, d);
                    sky::gw2_to_unity(d, u);
                    const auto want = full.radiance(u), under = bare.radiance(u);
                    const float a[3] = {want.r, want.g, want.b}, b[3] = {under.r, under.g, under.b};
                    for (int k = 0; k < 3; ++k) {
                        const int off = std::abs(pixel(got, x, y)[k] - static_cast<int>(a[k] * 255 + 0.5f));
                        worst = std::max(worst, off);
                        sum += off;
                        covered += std::fabs(a[k] - b[k]) > 0.05f;
                    }
                }
            const double mean = sum / (3 * ((H + 2) / 3) * ((W + 2) / 3));
            if (mean > 1.5 || worst > 24) std::printf("  mode %d at %.1f s: mean %.2f, worst %d\n", mode, clock, mean, worst);
            CHECK(covered > 1500);
            CHECK(mean < 1.5);
            CHECK(worst <= 24);   // a card's edge falls between two pixels
        }
    }
}

// The two materials the baker does not know.
CM_TEST(world_sky_live, a_flipbook_card_and_a_rippling_card) {
    Window wnd;
    if (!wnd.h) SKIP_NO_DEVICE("no window");
    sky::SkyInputs in = plain_sky();
    sky::Image two = image(32, 16, 200, 0, 0);
    for (int y = 0; y < 16; ++y)
        for (int x = 16; x < 32; ++x) {
            two.rgba[static_cast<size_t>(y * 32 + x) * 4] = 0;
            two.rgba[static_cast<size_t>(y * 32 + x) * 4 + 1] = 200;
        }
    in.textures[kCells] = two;
    in.textures[kGrey] = image(4, 4, 128, 128, 128);
    Card cells = picture_card(0, 0.4f, 6);
    cells.flags = 0x40;
    cells.materialFile = kSkyCellsMaterial;
    cells.materialTextures = {{kCells, {0.4f, 0.6f, 0.6f, 0.4f}}};   // the middle of a cell
    cells.flipbook = {1, 2, 0, 2, 1.0f};
    cells.day.density = cells.night.density = 1;
    in.sky.cards = {cells};
    std::vector<std::string> notes;
    auto live = make_world_sky_live(in, notes);
    CHECK(live->runs[0]);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    v.set_world(castlemist::world::WorldScene{});
    v.set_sky(bake_world_sky_live(in, 256, notes, live.get()), live);
    v.set_motion(true);
    const WorldCamera cam = looking(0, static_cast<float>(0.4 * kPi / 2));
    const float want[][3] = {{0, 200, 0}, {0.5f, 100, 100}, {1, 0, 200}, {2, 200, 0}};
    for (const auto& w : want) {
        v.set_time(w[0]);
        const std::vector<int> s = shot(v, cam);
        CHECK(!s.empty());
        if (s.empty()) return;
        CHECK_NEAR(pixel(s, W / 2, H / 2)[0], static_cast<int>(w[1]), 2);
        CHECK_NEAR(pixel(s, W / 2, H / 2)[1], static_cast<int>(w[2]), 2);
    }
    // Motion: only this sky asks for frames, and the button stops it.
    CHECK(v.animating());
    v.set_motion(false);
    CHECK_FALSE(v.animating());
    v.set_motion(true);
    v.set_shading(WorldShading::Geometry);
    CHECK_FALSE(v.animating());
    v.set_shading(WorldShading::Materials);
    v.set_sky_time(WorldSkyTime::Off);
    CHECK_FALSE(v.animating());

    Card ripple = cells;
    ripple.flags = 0;
    ripple.materialFile = kSkyRippleMaterial;
    ripple.materialConstants.clear();
    ripple.materialTextures = {{kGrey, {0, 1, 1, 0}}, {kWaves, {0, 1, 1, 0}}, {kWaves, {0, 1, 1, 0}}};
    set_constant(ripple, "norpan", 1, 0, 0, 1);
    set_constant(ripple, "norscaa", 1);
    set_constant(ripple, "norapow", 1);
    set_constant(ripple, "norscab", 1);
    set_constant(ripple, "alphaov", 0.5f);
    set_constant(ripple, "difclbd", 1, 0, 0);      // by day, dark and bright
    set_constant(ripple, "difclad", 1, 0, 0);
    set_constant(ripple, "difcolb", 0, 0, 0.5f);   // at night
    set_constant(ripple, "difcola", 0, 0, 0.5f);
    in.sky.cards = {ripple};
    live = make_world_sky_live(in, notes);
    CHECK(live->runs[0] && live->runs[1]);
    v.set_sky(bake_world_sky_live(in, 256, notes, live.get()), live);
    const struct { WorldSkyTime t; int red, blue; } hours[] = {   // grey times the colour, twice
        {WorldSkyTime::Day, 255, 0}, {WorldSkyTime::Night, 0, 128}, {WorldSkyTime::Dusk, 128, 64}};
    for (const auto& o : hours) {
        v.set_sky_time(o.t);
        const std::vector<int> s = shot(v, cam);
        CHECK(!s.empty());
        if (s.empty()) return;
        CHECK_NEAR(pixel(s, W / 2, H / 2)[0], o.red, 3);
        CHECK_NEAR(pixel(s, W / 2, H / 2)[2], o.blue, 3);
    }
}

CM_TEST(world_sky_live, a_still_view_is_byte_for_byte_the_old_one) {
    Window wnd;
    if (!wnd.h) SKIP_NO_DEVICE("no window");
    sky::SkyInputs in = plain_sky();
    in.sky.cards = {picture_card(0.1f, 0.3f, 4)};
    in.sky.clouds = {clouds(0)};
    std::vector<std::string> notes;
    std::vector<WorldSkyImage> was = bake_world_sky(in, 512, notes, true);
    add_dusk_sky(was);
    const auto live = make_world_sky_live(in, notes);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    v.set_world(castlemist::world::WorldScene{});
    v.set_motion(true);
    const WorldCamera cam = looking(0, 0.5f);
    for (const WorldSkyTime t : {WorldSkyTime::Day, WorldSkyTime::Dusk, WorldSkyTime::Night}) {
        v.set_sky_time(t);
        v.set_sky(was);
        v.set_time(0);
        const std::vector<int> old = shot(v, cam);
        v.set_sky(bake_world_sky_live(in, 512, notes, live.get()), live);
        v.set_time(100);
        CHECK(!old.empty());
        CHECK(shot(v, cam) == old);
        CHECK_EQ(v.stats().skyLayers + v.stats().skyFlares, 0);
        CHECK_FALSE(v.animating());
    }
}

namespace {

/// A cube of @p half units around its place, with texture 701.
std::shared_ptr<const ModelPreview> cube(float half) {
    auto mp = std::make_shared<ModelPreview>();
    ModelMeshCPU m;
    for (int f = 0; f < 6; ++f) {
        const int axis = f / 2, a = (axis + 1) % 3, b = (axis + 2) % 3;
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        for (int c = 0; c < 4; ++c) {
            float pos[3] = {0, 0, 0}, n[3] = {0, 0, 0};
            n[axis] = f % 2 ? 1.0f : -1.0f;
            pos[axis] = n[axis] * half;
            pos[a] = (c & 1) ? half : -half;
            pos[b] = (c & 2) ? half : -half;
            GVertex v{};
            v.px = pos[0]; v.py = pos[1]; v.pz = pos[2];
            v.nx = n[0]; v.ny = n[1]; v.nz = n[2];
            m.vertices.push_back(v);
        }
        m.indices.insert(m.indices.end(), {base, base + 1, base + 2, base + 1, base + 3, base + 2});
    }
    m.vertexCount = static_cast<uint32_t>(m.vertices.size());
    mp->meshes.push_back(std::move(m));
    mp->textures.resize(1);
    mp->textures[0].fileId = 701;
    mp->materials.resize(1);
    mp->materials[0].diffuseTex = 0;
    mp->radius = half * std::sqrt(3.0f);
    return mp;
}

} // namespace

CM_TEST(world_sky_live, a_flare_fades_at_the_edge_and_behind_things) {
    Window wnd;
    if (!wnd.h) SKIP_NO_DEVICE("no window");
    sky::SkyInputs in = plain_sky();
    in.sky.params.dayBrightness = in.sky.params.nightBrightness = 0;
    Card c = picture_card(0, 0, 2);
    c.day.density = c.night.density = 0;
    auto& f = c.day.flare;
    f.present = true;
    f.textures = {kGrey};
    f.opacityCoeff = 0.5f;
    f.fadeBand[0] = 0.5f;
    f.fadeBand[1] = 1;
    Extractor::MapLensFlare::Atom a;
    std::fill_n(a.color, 4, uint8_t(255));
    a.offset[0] = 1;   // in the middle of the screen
    a.scale[0] = a.scale[1] = 5;
    f.atoms = {a};
    in.textures[kGrey] = image(4, 4, 255, 255, 255);
    in.sky.cards = {c};
    std::vector<std::string> notes;
    const auto live = make_world_sky_live(in, notes);
    WorldView v;
    CREATE_VIEW_OR_SKIP(v, wnd.h);
    castlemist::world::WorldScene s;
    v.set_world(s);
    v.set_sky(bake_world_sky_live(in, 64, notes, live.get()), live);
    v.set_motion(true);
    const auto middle = [&](const WorldCamera& cam) {
        const std::vector<int> p = shot(v, cam);
        return p.empty() ? -1 : pixel(p, W / 2, H / 2)[0];
    };
    const WorldCamera cam = looking(0, 0);
    CHECK_NEAR(middle(cam), 128, 2);
    CHECK_EQ(v.stats().skyFlares, 1);
    CHECK_FALSE(v.animating());
    // Half-way through the band: half of its colour times half of its strength.
    CHECK_NEAR(middle(looking(0, std::atan(0.75f * std::tan(cam.fovY / 2)))), 32, 2);
    CHECK_EQ(middle(looking(0, std::atan(1.2f * std::tan(cam.fovY / 2)))), 0);
    for (const WorldSkyTime t : {WorldSkyTime::Dusk, WorldSkyTime::Night}) {
        v.set_sky_time(t);
        CHECK_EQ(middle(cam), 0);
        CHECK_EQ(v.stats().skyFlares, 0);
    }
    v.set_sky_time(WorldSkyTime::Day);
    // A black cube in the way, one that hides about half of the light, one beside it. The light is far in the east.
    castlemist::world::PropInstance prop;
    prop.world[0] = prop.world[5] = prop.world[10] = prop.world[15] = 1;
    prop.world[12] = 400;
    s.models.push_back({9001});
    s.props.push_back(prop);
    auto black = std::make_shared<CappedTexture>();
    black->fileId = 701;
    black->width = black->height = 1;
    black->mips.emplace_back(std::vector<uint8_t>{0, 0, 0, 255});
    const auto with_cube = [&](float north) {
        s.props[0].world[13] = north;
        v.set_world(s);
        v.add_models({{0u, cube(40)}});
        v.add_textures({black});
        return middle(cam);
    };
    const int hidden = with_cube(0), half = with_cube(40), beside = with_cube(90);
    if (hidden >= 40 || half <= 40 || half >= 90) std::printf("  hidden %d, half %d, beside %d\n", hidden, half, beside);
    CHECK(hidden < 40);
    CHECK_NEAR(beside, 128, 2);
    CHECK(half > 40);
    CHECK(half < 90);
}
