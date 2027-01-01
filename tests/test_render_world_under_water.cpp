/// @file
/// @brief The Map window under water: where a map has water (its sea, its pools, the dry rooms below the sea), and the
///        env chunk's third slot there, by day and at night. Made-up maps.

#include "test_framework.h"
#include "gw2_fixture.h"

#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/world_scene.h"

#include "world_filter.h"
#include "world_under_water.h"

#include <cstdint>
#include <cstdlib>
#include <vector>

using namespace castlemist::render;
using Extractor = castlemist::model::Extractor;

namespace {

/// A square volume of @p half to each side of (@p x, @p y), from height @p top down to @p bottom.
Extractor::MapWaterVolume box(float x, float y, float half, float top, float bottom, uint32_t flags = 0) {
    Extractor::MapWaterVolume v;
    v.flags = flags;
    v.verticalRange[0] = top;
    v.verticalRange[1] = bottom;
    v.vertices = {x - half, y - half, x + half, y - half, x + half, y + half, x - half, y + half};
    return v;
}
castlemist::world::Water sea(float z, std::vector<Extractor::MapWaterVolume> volumes = {}) {
    castlemist::world::Water w;
    w.hasHavkSurfaceZ = true;
    w.havkSurfaceZ = z;
    w.havkFlags = 1;
    w.volumes = std::move(volumes);
    return w;
}
bool wet(const castlemist::world::Water& w, float x, float y, float z) {
    WorldWaterBody b;
    b.set(w);
    const float p[3] = {x, y, z};
    return b.contains(p);
}

} // namespace

CM_TEST(world_under_water, a_map_without_water_is_never_under_water) {
    castlemist::world::Water none;
    CHECK(!wet(none, 0, 0, 100000));
    // A height alone is no water: every map stores one.
    none.hasHavkSurfaceZ = true;
    none.havkSurfaceZ = 0;
    none.hasPlane = true;
    CHECK(!wet(none, 0, 0, 5000));
}

CM_TEST(world_under_water, the_sea_begins_at_its_height) {
    CHECK(!wet(sea(100), 0, 0, 99.9f));
    CHECK(!wet(sea(100), 0, 0, 100));
    CHECK(wet(sea(100), 0, 0, 100.1f));
    CHECK(wet(sea(100), 90000, -90000, 8000));
    WorldWaterBody b;
    b.set(sea(100));
    const float above[3] = {0, 0, -500};
    CHECK_NEAR(b.surface(above), 100.0f, 1e-6f);   // the water below the camera
}

CM_TEST(world_under_water, a_pool_on_a_hill_is_water_only_inside_it) {
    castlemist::world::Water w;
    w.volumes = {box(0, 0, 50, -300, -200)};
    CHECK(wet(w, 10, 10, -250));
    CHECK(!wet(w, 60, 10, -250));    // beside it
    CHECK(!wet(w, 10, 10, -310));    // above it
    CHECK(!wet(w, 10, 10, -190));    // in the ground below it
    // Two pools of one height that overlap are one pool.
    w.volumes.push_back(box(60, 0, 50, -300, -150));
    CHECK(wet(w, 30, 0, -250));
    CHECK(wet(w, 100, 0, -180));
    CHECK(!wet(w, 30, 0, -301));
}

CM_TEST(world_under_water, a_dry_room_below_the_sea_stays_dry) {
    const castlemist::world::Water w = sea(0, {box(0, 0, 100, 500, 800, 1)});
    CHECK(wet(w, 0, 0, 400));     // in the sea over the room
    CHECK(!wet(w, 0, 0, 600));    // in the room
    CHECK(wet(w, 0, 0, 900));     // under its floor
    CHECK(wet(w, 200, 0, 600));   // beside it
    // One that reaches up out of the sea, a harbour behind a wall.
    const castlemist::world::Water open = sea(0, {box(0, 0, 100, -50, 800, 1)});
    CHECK(!wet(open, 0, 0, 10));
    CHECK(!wet(open, 0, 0, -10));
    CHECK(wet(open, 200, 0, 10));
}

CM_TEST(world_under_water, the_night_dims_the_third_slot_only) {
    const std::vector<uint8_t> mods = {51, 102, 204, 133};
    CHECK_NEAR(night_water_factor(mods, 0, 1), 1.0f, 1e-6f);     // by day nothing
    CHECK_NEAR(night_water_factor(mods, 0, 0), 0.2f, 1e-6f);
    CHECK_NEAR(night_water_factor(mods, 1, 0.5f), 0.7f, 1e-6f);  // half way
    CHECK_NEAR(night_water_factor(mods, 2, 0), 0.8f, 1e-6f);
    CHECK_NEAR(night_water_factor({}, 0, 0), 1.0f, 1e-6f);       // none stored

    Extractor::MapEnvLight l;
    l.present = true;
    l.sunIntensity = 1;
    l.fillIntensity = 0.5f;
    l.lights.resize(2);
    l.lights[0].intensity = 1;
    l.lights[1].intensity = 0.5f;
    const Extractor::MapEnvLight dim = under_water_light(l, mods, 0);
    CHECK_NEAR(dim.lights[1].intensity, 0.1f, 1e-6f);
    CHECK_NEAR(dim.sunIntensity, 0.2f, 1e-6f);
    CHECK_NEAR(dim.fillIntensity, 0.1f, 1e-6f);

    Extractor::MapHaze h;
    for (int k = 0; k < 4; ++k) h.nearColor[k] = h.farColor[k] = h.heightColor[k] = 0.5f;
    h.distRange[1] = 7000;
    const Extractor::MapHaze dark = under_water_haze(h, mods, 0);
    CHECK_NEAR(dark.farColor[2], 0.4f, 1e-6f);
    CHECK_NEAR(dark.farColor[3], 0.5f, 1e-6f);   // how thick it is stays
    CHECK_NEAR(dark.distRange[1], 7000.0f, 1e-3f);
}

// A map with a purple zone does not make the green water beside it purple.
CM_TEST(world_under_water, light_and_haze_are_those_of_the_zones_at_the_camera) {
    const auto rig = [](float strength) {
        std::vector<Extractor::MapEnvLight> rigs(3);
        for (auto& r : rigs) {
            r.present = true;
            r.lights.resize(1);
            r.lights[0].intensity = r.sunIntensity = 9;
        }
        rigs[2].lights[0].intensity = rigs[2].sunIntensity = strength;
        return rigs;
    };
    Extractor::MapSky sky;
    sky.lighting = rig(1);
    sky.haze.resize(3);
    sky.haze[2].farColor[1] = 1;   // green
    sky.nightMods = {255, 255, 51, 133};
    Extractor::MapEnvZone z;
    z.shapes.emplace_back();
    Extractor::MapEnvZone::ShapeInfo ball;
    ball.fadeInner = 0;
    ball.fadeOuter = 100;
    z.shapeInfo = {ball};
    z.haze.resize(3);
    z.haze[2].farColor[0] = 1;     // red
    z.lighting = rig(3);
    sky.zones = {z};

    const auto at = [&sky](float x, float day, Extractor::MapHaze& h) {
        const float p[3] = {x, 0, 0};
        const std::vector<EnvPart> parts = env_parts(sky, p);
        float sum = 0;
        for (const EnvPart& q : parts) sum += q.w;
        CHECK_NEAR(sum, 1.0f, 1e-6f);
        CHECK(under_water_haze(sky, parts, day, h));
        return under_water_light(sky, parts, day).sunIntensity;
    };
    Extractor::MapHaze h;
    CHECK_NEAR(at(500, 1, h), 1.0f, 1e-6f);    // no zone: the map's own
    CHECK_NEAR(h.farColor[1], 1.0f, 1e-6f);
    CHECK_NEAR(h.farColor[0], 0.0f, 1e-6f);
    CHECK_NEAR(at(0, 1, h), 3.0f, 1e-6f);      // in the zone
    CHECK_NEAR(h.farColor[0], 1.0f, 1e-6f);
    CHECK_NEAR(at(50, 1, h), 2.5f, 1e-5f);     // a quarter of the way out in the squared distance
    CHECK_NEAR(h.farColor[0], 0.75f, 1e-5f);
    CHECK_NEAR(h.farColor[1], 0.25f, 1e-5f);
    at(50, 0, h);                              // at night each block's own byte counts
    CHECK_NEAR(h.farColor[0], 0.75f, 1e-5f);
    CHECK_NEAR(h.farColor[1], 0.05f, 1e-5f);
    // A zone without its own has the map's.
    sky.zones[0].haze.clear();
    sky.zones[0].lighting.clear();
    CHECK_NEAR(at(0, 1, h), 1.0f, 1e-6f);
    CHECK_NEAR(h.farColor[1], 1.0f, 1e-6f);
    sky = {};
    const float p[3] = {0, 0, 0};
    CHECK(!under_water_haze(sky, env_parts(sky, p), 1, h));
    CHECK(!under_water_light(sky, env_parts(sky, p), 1).present);
}

CM_TEST(world_under_water, the_filter_takes_the_third_slot_and_its_night_glow) {
    Extractor::MapSky sky;
    sky.effect.resize(3);
    for (int s = 0; s < 3; ++s) {
        sky.effect[static_cast<size_t>(s)].glow[0] = 0.1f * static_cast<float>(s + 1);
        sky.effect[static_cast<size_t>(s)].glowAmplify = static_cast<float>(s + 1);
    }
    sky.nightMods = {255, 102, 255, 133};
    const float p[3] = {0, 0, 0};
    CHECK_NEAR(mix_filter(sky, p, 0, false).glow[0], 0.2f, 1e-6f);   // over the water the bytes change nothing
    CHECK_NEAR(mix_filter(sky, p, 1, true).glow[0], 0.3f, 1e-6f);
    CHECK_NEAR(mix_filter(sky, p, 0, true).glow[0], 0.12f, 1e-6f);
    CHECK_NEAR(mix_filter(sky, p, 0, true).glowAmplify, 1.2f, 1e-6f);
}

// The real thing: Queensdale is a sea at height 0, and map 3748908 has rooms without water below its own.
CM_TEST(world_under_water, the_games_dry_rooms_lie_in_the_sea) {
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no gw2_packfile.json struct template");
    if (!std::getenv("GW2_TEST_DAT")) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    Gw2Dat dat;
    load_dat_file(dat, std::getenv("GW2_TEST_DAT"));
    const auto water = [&dat](uint32_t map) {
        const std::vector<uint8_t> bytes = castlemist::test::gw2::row_bytes(dat, get_by_base_id(dat, map) - 1);
        Extractor x(bytes, *castlemist::tpl::get());
        const Extractor::MapHavokWater h = x.parseHavokWater();
        castlemist::world::Water w;
        w.hasHavkSurfaceZ = h.hasSurfaceZ;
        w.havkSurfaceZ = h.surfaceZ;
        w.havkFlags = h.flags;
        w.volumes = h.volumes;
        return w;
    };
    CHECK(wet(water(192711), 0, 0, 1));
    CHECK(!wet(water(192711), 0, 0, -1));
    const castlemist::world::Water w = water(3748908);
    size_t rooms = 0, dry = 0, floors = 0;
    for (const auto& v : w.volumes) {
        if (!(v.flags & 1)) continue;
        ++rooms;
        float x = 0, y = 0;
        const size_t n = v.vertices.size() / 2;
        for (size_t i = 0; i < n; ++i) { x += v.vertices[2 * i] / static_cast<float>(n); y += v.vertices[2 * i + 1] / static_cast<float>(n); }
        dry += !wet(w, x, y, (v.verticalRange[0] + v.verticalRange[1]) / 2);
        floors += wet(w, x, y, v.verticalRange[1] + 50000);
    }
    CHECK_EQ(rooms, size_t{8});
    CHECK_EQ(dry, rooms);
    CHECK_EQ(floors, rooms);
}
