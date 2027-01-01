/// @file
/// @brief The colour of a map's plants (world/zone_tint.h).

#include "test_framework.h"

#include "castlemist/world/world_scene.h"
#include "castlemist/world/zone_tint.h"

#include <cmath>
#include <cstdint>
#include <set>

using namespace castlemist::world;

namespace {

ZoneScatter scatter() {
    ZoneScatter z;
    ZoneLayer l;
    l.layerFlags = kZoneLayerTinted;
    l.hslRanges[0][0] = 0.10f; l.hslRanges[0][1] = 0.16f;
    l.hslRanges[1][0] = 0.40f; l.hslRanges[1][1] = 0.60f;
    l.hslRanges[2][0] = 0.80f; l.hslRanges[2][1] = 0.90f;
    l.models.resize(2);
    l.models[0].model = 5;
    l.models[1].model = 6;
    z.layers.push_back(l);
    ZonePlacement p;
    p.layer = 0;
    p.flag = 0x10;   // layer 1, slot 0, a single plant
    z.placements = {p, p};
    z.placements[1].flag = 0x11;   // ground cover
    return z;
}

ZoneInstance plant(uint32_t placement, float x) {
    ZoneInstance i;
    i.model = 5;
    i.layer = 0;
    i.placement = placement;
    i.world[12] = x;
    return i;
}

} // namespace

CM_TEST(zone_tint, colour_conversion) {
    using A = std::array<uint8_t, 3>;
    CHECK(zone_model_color(0, 0, 0.5f) == (A{128, 128, 128}));
    CHECK(zone_model_color(0, 1, 1) == (A{255, 0, 0}));
    CHECK(zone_model_color(1.0f / 6, 1, 1) == (A{255, 255, 0}));
    CHECK(zone_model_color(1.0f / 3, 1, 1) == (A{0, 255, 0}));
    CHECK(zone_model_color(0.5f, 1, 1) == (A{0, 255, 255}));
    CHECK(zone_model_color(2.0f / 3, 1, 1) == (A{0, 0, 255}));
    CHECK(zone_model_color(5.0f / 6, 1, 1) == (A{255, 0, 255}));
    CHECK(zone_model_color(1, 1, 1) == (A{255, 0, 0}));   // a whole turn
    CHECK(zone_model_color(0.125f, 0.5f, 0.8f) == (A{204, 179, 102}));
}

CM_TEST(zone_tint, within_the_ranges_and_repeatable) {
    const ZoneScatter z = scatter();
    std::set<uint32_t> seen;
    for (int k = 0; k < 200; ++k) {
        const uint32_t t = zone_instance_tint(z, plant(0, static_cast<float>(k)));
        CHECK_EQ(t, zone_instance_tint(z, plant(0, static_cast<float>(k))));
        CHECK((t & kZoneTintSet) != 0);
        CHECK((t & kZoneTintAll) == 0);
        const float r = static_cast<float>(t & 255) / 255, b = static_cast<float>((t >> 16) & 255) / 255;
        CHECK(r > 0.79f && r < 0.91f);                      // red is the value here
        CHECK((r - b) / r > 0.39f && (r - b) / r < 0.61f);   // blue gives the saturation
        seen.insert(t);
    }
    CHECK(seen.size() > 50);
}

// A range over the red runs past 1: the hue turns on into the yellows and greens, it does not stop at red.
CM_TEST(zone_tint, a_hue_past_one_turns_on) {
    ZoneScatter z = scatter();
    z.layers[0].hslRanges[0][0] = 1.23f;   // 83 to 137 degrees
    z.layers[0].hslRanges[0][1] = 1.38f;
    for (int k = 0; k < 100; ++k) {
        const uint32_t t = zone_instance_tint(z, plant(0, static_cast<float>(k)));
        const uint32_t r = t & 255, g = (t >> 8) & 255, b = (t >> 16) & 255;
        CHECK(g > r);
        CHECK(g > b);
    }
    z.layers[0].hslRanges[0][0] = 0.9f;   // over the red: some lean to blue, some to green
    z.layers[0].hslRanges[0][1] = 1.4f;
    int blue = 0, green = 0;
    for (int k = 0; k < 300; ++k) {
        const uint32_t t = zone_instance_tint(z, plant(0, static_cast<float>(k)));
        const uint32_t r = t & 255, g = (t >> 8) & 255, b = (t >> 16) & 255;
        if (b > g) ++blue;
        if (g > r) ++green;
    }
    CHECK(blue > 30 && blue < 100);     // a fifth: 0.9..1.0
    CHECK(green > 100 && green < 200);  // 1.167..1.4
}

CM_TEST(zone_tint, plants_left_as_they_are) {
    ZoneScatter z = scatter();
    z.layers[0].layerFlags = 0;
    CHECK_EQ(zone_instance_tint(z, plant(0, 1)), 0u);
    z = scatter();
    z.layers[0].models[0].flags = kZoneModelPlain;
    CHECK_EQ(zone_instance_tint(z, plant(0, 1)), 0u);
    z = scatter();
    for (int k = 0; k < 2; ++k) {
        z.layers[0].hslRanges[0][k] = z.layers[0].hslRanges[1][k] = 0;
        z.layers[0].hslRanges[2][k] = 0.5f;
    }
    CHECK_EQ(zone_instance_tint(z, plant(0, 1)), 0u);
    ZoneInstance none = plant(0, 1);
    none.layer = UINT32_MAX;
    CHECK_EQ(zone_instance_tint(scatter(), none), 0u);
    CHECK(zone_tint_linear(0) == (std::array<float, 3>{1, 1, 1}));
    CHECK_NEAR(zone_tint_linear(kZoneTintSet | 0xFF)[0], std::pow(2.0f, 2.2f), 1e-4f);
}

CM_TEST(zone_tint, second_model_and_layer_material) {
    ZoneScatter z = scatter();
    z.layers[0].hasSubModel = true;
    z.layers[0].subModel.model = 9;
    ZoneInstance sub = plant(0, 1);
    sub.model = 9;
    CHECK(zone_instance_tint(z, sub) != 0);
    z.layers[0].layerFlags |= kZoneLayerSubPlain;
    CHECK_EQ(zone_instance_tint(z, sub), 0u);
    CHECK(zone_instance_tint(z, plant(0, 1)) != 0);
    // The layer's own material counts for the ground cover (placement 1) only.
    z.layers[0].materialTakesColor = 0;
    CHECK(zone_instance_tint(z, plant(0, 1)) != 0);
    CHECK_EQ(zone_instance_tint(z, plant(1, 1)), 0u);
    z.layers[0].materialTakesColor = 1;
    CHECK((zone_instance_tint(z, plant(1, 1)) & kZoneTintAll) != 0);
}
