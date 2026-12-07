/// @file
/// @brief Tests for homestead decoration layouts (world/homestead.h).

#include "test_framework.h"

#include "castlemist/world/homestead.h"
#include "castlemist/world/props.h"

#include <cmath>
#include <string>

using namespace castlemist::world;

namespace {

// Two lines of Maer's "The Church" (gw2.homes) plus a grave marker with a payload.
const char* kXml = R"(<?xml version="1.0" encoding="UTF-8"?>
<Decorations version="1" mapId="1558" mapName="Hearth's Glow" type="0">
    <prop id="450" name="Weathered Elonian Arch" pos="5372.500000 2626.996094 -820.769531" rot="0.000000 0.000000 1.718059" scl="1.960317"/>
    <prop id="673" name="Potted Djinn's Tongue" pos="6361.925781 3097.468750 -624.312500" rot="0.000000 0.000000 2.853204" scl="0.650794"/>
    <prop id="455" name="Basic Grave Marker" pos="6433.238281 -402.882812 -697.367188" rot="0.098175 6.258642 2.626175" scl="1.000000">
        <payload pt="1" v="1">Grave &amp; stone</payload>
    </prop>
    <prop id="999" name="Bad" rot="0 0 0"/>
</Decorations>
)";

} // namespace

CM_TEST(homestead, parses_layout) {
    HomesteadLayout l;
    std::string err;
    std::vector<std::string> warn;
    CHECK(parse_homestead_xml(kXml, l, err, &warn));
    CHECK_EQ(l.mapId, 1558u);
    CHECK(l.mapName == "Hearth's Glow");
    CHECK_EQ(l.props.size(), size_t(3));
    CHECK_EQ(warn.size(), size_t(1));   // the prop without pos
    CHECK_EQ(l.props[0].decoration, 450u);
    CHECK(std::fabs(l.props[0].pos[2] + 820.769531f) < 1e-3f);
    CHECK(std::fabs(l.props[0].rot[2] - 1.718059f) < 1e-6f);
    CHECK(std::fabs(l.props[0].scale - 1.960317f) < 1e-6f);
    CHECK(l.props[1].name == "Potted Djinn's Tongue");
    CHECK(l.props[2].payload == "Grave & stone");
    CHECK(l.props[0].payload.empty());
}

// Skywatch Refuge (gw2.homes, Gabby): a name holding a literal '>' inside its quotes; the props after it must
// all be read (the reader once ended the tag at that '>' and skipped to the next </prop>).
CM_TEST(homestead, name_with_angle_bracket) {
    const char* xml = R"(<Decorations version="1" mapId="1558" mapName="Hearth's Glow" type="0">
    <prop id="888" name="Caf&#xE9; Guide Beacon&#xA;&lt;c=@flavor>Customers follow beacons.&lt;/c>" pos="1 2 3" rot="0 0 1" scl="2"/>
    <prop id="901" name="Sea Raider Door" pos="4 5 6" rot="0 0 1" scl="1"/>
    <prop id="455" name="Basic Grave Marker" pos="7 8 9" rot="0 0 0" scl="1">
        <payload pt="1" v="1">x</payload>
    </prop>
    <prop id="1013" name="Branchless Bush" pos="10 11 12" rot="0 0 0" scl="1"/>
</Decorations>
)";
    HomesteadLayout l;
    std::string err;
    std::vector<std::string> warn;
    CHECK(parse_homestead_xml(xml, l, err, &warn));
    CHECK_EQ(l.props.size(), size_t(4));
    CHECK_EQ(warn.size(), size_t(0));
    CHECK_EQ(l.props[1].decoration, 901u);
    CHECK_EQ(l.props[3].decoration, 1013u);
    CHECK(l.props[2].payload == "x");
}

CM_TEST(homestead, rejects_other_xml) {
    HomesteadLayout l;
    std::string err;
    CHECK(!parse_homestead_xml("<foo/>", l, err));
    CHECK(!err.empty());
}

CM_TEST(homestead, appends_props_sharing_models) {
    HomesteadLayout l;
    std::string err;
    CHECK(parse_homestead_xml(kXml, l, err));
    WorldScene s;
    s.models.push_back(PropModel{1769459});   // the map already has the arch model
    std::vector<std::string> warn;
    const size_t n = append_homestead(l, [](uint32_t d) -> uint32_t { return d == 450 ? 1769459u : d == 455 ? 2000u : 0u; },
                                      s, "homestead", &warn);
    CHECK_EQ(n, size_t(2));
    CHECK_EQ(s.models.size(), size_t(2));
    CHECK_EQ(s.props[0].model, 0u);   // shared with the existing model
    CHECK(s.props[0].group == "homestead");
    CHECK_EQ(warn.size(), size_t(1));  // 673 has no model
    float w[16];
    client_world_matrix(l.props[0].pos, l.props[0].rot, l.props[0].scale, w);
    for (int k = 0; k < 16; ++k) CHECK(std::fabs(w[k] - s.props[0].world[k]) < 1e-4f);
}

CM_TEST(homestead, clear_for_layer_keeps_identity) {
    WorldScene s;
    s.mapFileId = 3399578;
    s.terrain.present = true;
    s.models.push_back(PropModel{1});
    s.props.push_back(PropInstance{});
    clear_for_layer(s);
    CHECK_EQ(s.mapFileId, 3399578u);
    CHECK(!s.terrain.present);
    CHECK(s.models.empty());
    CHECK(s.props.empty());
}
