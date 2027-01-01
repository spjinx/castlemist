/// @file
/// @brief Tests for homestead decoration layouts (world/homestead.h).

#include "test_framework.h"

#include "castlemist/world/homestead_lookup.h"
#include "castlemist/world/props.h"

#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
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
    CHECK_EQ(l.type, kLayoutHomestead);
    CHECK_EQ(l.unplaced, size_t(1));   // the prop without pos: left out as in the game, no fault
    CHECK_EQ(l.broken + warn.size(), size_t(0));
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

// ------------------------------------------------------ files that are not right --

CM_TEST(homestead, refuses_damaged_foreign_and_huge_text) {
    const std::string whole = kXml;
    HomesteadLayout l;
    std::string err;
    const auto refused = [&](const std::string& text) {
        err.clear();
        const bool no = !parse_homestead_xml(text, l, err);
        return no && !err.empty() && l.props.empty() && l.mapId == 0;
    };
    CHECK(refused(""));
    CHECK(refused("hello"));
    CHECK(refused(std::string(100, '\0')));
    CHECK(refused("<html><body><Decorations/></body></html>"));
    CHECK(refused("<!DOCTYPE x [<!ENTITY a \"aaaa\">]><Decorations/>"));
    CHECK(refused("<Decorations mapId=\"1558\"><prop id=\"1\" pos=\"0 0 0\"/></Other>"));
    CHECK(refused("<Decorations mapId=\"1558\" type=\"3\"></Decorations>"));   // another kind of layout
    CHECK(err.find("type 3") != std::string::npos);
    // Cut off anywhere: refused or, after the last tag, whole; never a crash, never half a layout.
    const size_t last = whole.rfind('>');
    for (size_t n = 0; n < whole.size(); ++n) {
        const bool ok = parse_homestead_xml(whole.substr(0, n), l, err);
        CHECK_EQ(ok, n > last);
    }
    std::string many = "<Decorations mapId=\"1558\">";
    for (size_t i = 0; i <= kHomesteadMaxProps; ++i) many += "<prop id=\"1\" pos=\"0 0 0\"/>";
    CHECK(refused(many + "</Decorations>"));
    CHECK(refused(std::string(kHomesteadMaxBytes + 1, ' ')));
    std::string deep = "<Decorations>";
    for (int i = 0; i < 100; ++i) deep += "<a>";
    CHECK(refused(deep));
    CHECK(parse_homestead_xml("<Decorations mapId=\"1558\"/>", l, err));   // an empty homestead is a layout
    CHECK(l.props.empty());
}

CM_TEST(homestead, counts_entries_without_usable_numbers) {
    HomesteadLayout l;
    std::string err;
    std::vector<std::string> warn;
    CHECK(parse_homestead_xml(R"(<Decorations mapId="1558">
        <prop id="1" pos="1 2 3" rot="0 0 0"/>
        <prop id="0" pos="1 2 3" rot="0 0 0"/>
        <prop id="-4" pos="1 2 3" rot="0 0 0"/>
        <prop id="2" pos="1 2" rot="0 0 0"/>
        <prop id="3" pos="1 2 3 4" rot="0 0 0"/>
        <prop id="4" pos="nan 2 3" rot="0 0 0"/>
        <prop id="5" pos="1e30 2 3" rot="0 0 0"/>
        <prop id="6" pos="1 2 3" rot="x"/>
        <prop id="7" pos="1 2 3" rot="0 0 0" scl="0"/>
        <prop id="8" pos="1 2 3" rot="0 0 0" scl="1e9"/>
        <prop id="9" pos="1,5 2 3" rot="0 0 0"/>
        <prop id="11" pos="1 2 3"/>
        <prop id="12" rot="0 0 0"/>
        <prop id="10" pos=" 1.5  -2e1
 +3 " rot="0 0 1" scl="2"/>
    </Decorations>)", l, err, &warn));
    CHECK_EQ(l.props.size(), size_t(2));
    CHECK_EQ(l.broken, size_t(10));
    CHECK_EQ(warn.size(), size_t(10));
    CHECK_EQ(l.unplaced, size_t(2));    // no turn, no place
    CHECK_EQ(l.type, kLayoutAny);
    if (l.props.size() == 2) {
        CHECK_EQ(l.props[0].scale, 1.0f);   // no scl
        CHECK_EQ(l.props[1].pos[1], -20.0f);
        CHECK_EQ(l.props[1].pos[2], 3.0f);
    }
}

CM_TEST(homestead, reads_a_file_and_says_when_it_cannot) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "cm_homestead_test";
    fs::create_directories(dir);
    const fs::path file = dir / u8"Mein H\u00e4uschen.v2.xml";
    std::ofstream(file, std::ios::binary) << kXml;
    HomesteadPlan plan;
    std::string err;
    CHECK(read_homestead_plan(file, plan, err));
    CHECK_EQ(plan.layout.props.size(), size_t(3));
    CHECK(plan.name == "Mein H\xC3\xA4uschen.v2");
    CHECK(plan.source == "Mein H\xC3\xA4uschen.v2.xml");
    CHECK(!read_homestead_plan(dir / "missing.xml", plan, err));
    CHECK(!err.empty());
    CHECK(!read_homestead_plan(dir, plan, err));   // a folder
    {   // too large: known by its size, not by reading it
        std::ofstream big(dir / "big.xml", std::ios::binary);
        big.seekp(static_cast<std::streamoff>(kHomesteadMaxBytes) + 10);
        big << 'x';
    }
    CHECK(!read_homestead_plan(dir / "big.xml", plan, err));
    CHECK(err.find("too large") != std::string::npos);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// ---------------------------------------------------------------- the lookup --

namespace {

/// A pack file of @p type with chunks of the given names, 4 bytes each.
std::vector<uint8_t> pack(const char* type, std::initializer_list<const char*> chunks) {
    std::vector<uint8_t> b = {'P', 'F', 1, 0, 0, 0, 12, 0};
    b.insert(b.end(), type, type + 4);
    for (const char* c : chunks) {
        b.insert(b.end(), c, c + 4);
        for (uint8_t x : {4, 0, 0, 0, 9, 9, 9, 9}) b.push_back(x);
    }
    return b;
}

} // namespace

CM_TEST(homestead, tells_models_maps_and_icons_apart) {
    CHECK(homestead_file_kind(pack("mapc", {"parm"})) == HomesteadFile::Map);
    CHECK(homestead_file_kind(pack("MODL", {"SKEL", "GEOM"})) == HomesteadFile::Model);
    CHECK(homestead_file_kind(pack("MODL", {"SKEL", "ROOT"})) == HomesteadFile::BareModel);
    CHECK(homestead_file_kind(pack("AMAT", {"GRMT"})) == HomesteadFile::Other);
    CHECK(homestead_file_kind({'A', 'T', 'E', 'X'}) == HomesteadFile::Other);
    CHECK(homestead_file_kind({}) == HomesteadFile::Other);
    std::vector<uint8_t> wild = pack("MODL", {"SKEL"});
    std::memset(wild.data() + 16, 0xFF, 4);   // a chunk size past the end
    CHECK(homestead_file_kind(wild) == HomesteadFile::BareModel);
}

CM_TEST(homestead, a_model_with_a_body_goes_first) {
    const std::map<uint32_t, HomesteadFile> kinds = {
        {1, HomesteadFile::Other}, {2, HomesteadFile::BareModel}, {3, HomesteadFile::Model}, {4, HomesteadFile::Model}};
    const auto kind_of = [&](uint32_t f) { return kinds.at(f); };
    CHECK_EQ(pick_homestead_model({1, 2, 3, 4}, kind_of), 3u);
    CHECK_EQ(pick_homestead_model({2, 1}, kind_of), 2u);
    CHECK_EQ(pick_homestead_model({1}, kind_of), 0u);
    CHECK_EQ(pick_homestead_model({}, kind_of), 0u);
}

CM_TEST(homestead, says_what_was_placed_and_what_not) {
    HomesteadPlan plan;
    std::string err;
    CHECK(parse_homestead_xml(kXml, plan.layout, err, &plan.warnings));
    plan.name = "Church";
    plan.models = {{450, 1769459}, {455, 2000}};   // 673 has none
    WorldScene s;
    s.props.push_back(PropInstance{});
    const HomesteadReport r = place_homestead(plan, s);
    CHECK_EQ(r.total, size_t(4));
    CHECK_EQ(r.placed, size_t(2));
    CHECK_EQ(r.broken, size_t(0));
    CHECK_EQ(r.unplaced, size_t(1));
    CHECK_EQ(homestead_summary(r), std::string("2 of 4 decorations are placed. There is no model to show for: "
                                               "Potted Djinn's Tongue (1). 1 has no place or no turn in the file: the game leaves it out too."));
    HomesteadReport torn = r;
    torn.missing.clear(), torn.unplaced = 0, torn.broken = 2;
    CHECK_EQ(homestead_summary(torn), std::string("2 of 4 decorations are placed. 2 entries in the file are damaged."));
    CHECK_EQ(s.props.size(), size_t(3));
    // homestead.json names each placed decoration by its place in the scene.
    const nlohmann::json j = homestead_json(plan, 3399578, 1, false);
    CHECK_EQ(j["props"].size(), size_t(2));
    CHECK_EQ(j["props"][0]["prop"].get<int>(), 1);
    CHECK_EQ(j["props"][1]["prop"].get<int>(), 2);
    CHECK_EQ(j["props"][1]["payload"].get<std::string>(), std::string("Grave & stone"));
    CHECK_EQ(j["name"].get<std::string>(), std::string("Church"));
    CHECK_EQ(j["layerOnly"].get<bool>(), false);

    HomesteadReport all;
    all.total = all.placed = 1997;
    CHECK_EQ(homestead_summary(all), std::string("All 1,997 decorations are placed."));
    CHECK(homestead_summary({}).find("empty") != std::string::npos);
}

CM_TEST(homestead, whose_decorations_a_layout_means) {
    castlemist::cschema::DecorationTable t;
    t.homestead = {{1, {1}}, {2, {2}}};
    t.guild = {{2, {2}}, {3, {3}}, {4, {4}}};
    const auto guild = [&](const char* type, const char* a, const char* b) {
        HomesteadLayout l;
        std::string err;
        CHECK(parse_homestead_xml(std::string("<Decorations mapId=\"1\" ") + type + "><prop id=\"" + a + "\" pos=\"0 0 0\" rot=\"0 0 0\"/><prop id=\"" +
                                      b + "\" pos=\"0 0 0\" rot=\"0 0 0\"/></Decorations>", l, err));
        return is_guild_hall_layout(l, t);
    };
    CHECK(!guild("type=\"0\"", "3", "4"));   // the file's word goes first
    CHECK(guild("type=\"1\"", "1", "1"));
    CHECK(!guild("", "1", "2"));
    CHECK(guild("", "2", "3"));
    CHECK(guild("type=\"2\"", "3", "4"));
    CHECK(!guild("", "2", "2"));             // both know them: a homestead
}

CM_TEST(homestead, a_piece_plays_the_clip_the_game_gives_it) {
    HomesteadPlan plan;
    std::string err;
    CHECK(parse_homestead_xml(kXml, plan.layout, err));
    plan.models = {{450, 1769459}, {455, 2000}};   // 673 has none: it takes no place in the scene
    castlemist::cschema::Decoration still, turns;
    still.id = 450, turns.id = 455, turns.clip = 463, still.sound = 77;
    plan.pieces = {{450, still}, {455, turns}};
    WorldScene s;
    s.props.push_back(PropInstance{});
    place_homestead(plan, s);
    CHECK_EQ(s.props[2].animSequence, uint64_t{0});   // an export stays as it was
    CHECK_EQ(play_pieces(plan, 1, s), size_t{1});
    CHECK_EQ(s.props[1].animSequence, uint64_t{0});
    CHECK_EQ(s.props[2].animSequence, uint64_t{463});
    CHECK_EQ(s.props[1].sound, uint32_t{77});
    CHECK_EQ(s.props[2].sound, uint32_t{0});
}

CM_TEST(homestead, frame_leaves_a_far_lamp_out) {
    WorldScene s;
    float c[3], r = 0;
    CHECK(!homestead_sphere(s, c, r));
    const auto add = [&](float x, const char* group) {
        PropInstance p;
        p.world[12] = x;
        p.world[13] = 50;
        p.group = group;
        s.props.push_back(p);
    };
    for (int i = 0; i <= 100; ++i) add(1000.0f + static_cast<float>(i) * 10, kHomesteadGroup);
    add(500000, kHomesteadGroup);
    add(-900000, "prop");   // the map's own do not count
    CHECK(homestead_sphere(s, c, r));
    CHECK(c[0] > 1400 && c[0] < 1600);
    CHECK_EQ(c[1], 50.0f);
    CHECK(r > 300 && r < 700);
}

namespace {

/// A layout with @p payloads, each on a decoration of the kind in front of it.
std::string layout_with(const std::vector<std::pair<int, std::string>>& payloads) {
    std::string s = R"(<Decorations version="1" mapId="1558" mapName="Hearth's Glow" type="0">)";
    int x = 0;
    for (const auto& [id, payload] : payloads)
        s += "<prop id=\"" + std::to_string(id) + "\" name=\"Stand\" pos=\"" + std::to_string(100 * ++x) + " 0 0\" rot=\"0 0 1\" scl=\"1.5\">" + payload + "</prop>";
    return s + "</Decorations>";
}
// 45 numbers of a made-up human male, one skin on its back, no dyes.
const std::string kLook = std::string(36, 'A') + "Ag" + std::string(22, 'A'), kSkins = std::string(32, 'A') + "AgAAAA==",
                  kDyes = std::string(75, 'A') + "=";

HomesteadPlan plan_of(const std::vector<std::pair<int, std::string>>& payloads) {
    HomesteadPlan plan;
    std::string err;
    CHECK(parse_homestead_xml(layout_with(payloads), plan.layout, err));
    plan.models = {{437, 3593934}, {720, 3378039}, {1, 0}};
    find_stands(plan);
    return plan;
}

} // namespace

CM_TEST(homestead_stands, the_payloads_kind_and_version) {
    HomesteadLayout l;
    std::string err;
    CHECK(parse_homestead_xml(layout_with({{437, "<payload pt=\"2\" v=\"1\">abc</payload>"}, {720, "<payload pt='3' v='7'>12</payload>"},
                                           {455, "<payload>words</payload>"}, {455, ""}, {437, "<payload pt=\"-2\" v=\"x\">abc</payload>"},
                                           {437, "<payload pt=\"2\"/>"}}), l, err));
    CHECK_EQ(l.props.size(), size_t{6});
    CHECK(l.props[0].payloadType == 2 && l.props[0].payloadVersion == 1);
    CHECK(l.props[1].payloadType == 3 && l.props[1].payloadVersion == 7);
    CHECK(l.props[2].payloadType == 1 && l.props[2].payload == "words");
    CHECK(l.props[3].payloadType == 0);
    CHECK(l.props[4].payloadType == 0);
    CHECK(l.props[5].payload.empty());
}

CM_TEST(homestead_stands, equal_stands_share_one_model) {
    const std::string sword = "<payload pt=\"3\" v=\"1\">12</payload>", axe = "<payload pt=\"3\" v=\"1\">13</payload>";
    const std::string man = "<payload pt=\"2\" v=\"1\">" + kLook + ";" + kSkins + ";" + kDyes + ";statuecheer</payload>";
    const HomesteadPlan plan = plan_of({{720, sword}, {1, sword}, {720, axe}, {720, sword}, {437, man}, {437, man}, {437, "<payload pt=\"2\" v=\"1\">bad</payload>"},
                                        {437, ""}, {720, "<payload pt=\"3\" v=\"1\">0</payload>"}, {720, "<payload pt=\"9\" v=\"1\">0</payload>"}});
    CHECK_EQ(plan.stands.size(), size_t{3});
    CHECK(plan.standOf == (std::vector<int32_t>{0, -1, 1, 0, 2, 2, -1, -1, -1, -1}));
    if (plan.stands.size() != 3) return;
    CHECK(plan.stands[2].payload.kind == castlemist::look::StandKind::Armor);
    CHECK_EQ(plan.stands[2].payload.look.race_key(), std::string("HumanMale"));
    CHECK_EQ(plan.stands[2].payload.skins[6], 2u);

    WorldScene scene;
    scene.models.push_back(PropModel{3378039});
    scene.props.resize(4);
    const size_t first = scene.props.size();
    place_homestead(plan, scene);
    const size_t placed = scene.props.size();
    CHECK_EQ(placed, first + 9);   // decoration 1 has no model
    const size_t models = scene.models.size();
    CHECK_EQ(place_stands(plan, first, scene), size_t{5});
    CHECK_EQ(scene.models.size(), models + 3);
    CHECK_EQ(scene.props.size(), placed + 5);
    if (scene.props.size() != placed + 5) return;
    for (size_t i = 0; i < 5; ++i) {   // the first five of the layout's own
        const PropInstance& p = scene.props[placed + i];
        CHECK_EQ(p.on, static_cast<uint32_t>(first + i));
        CHECK(std::equal(std::begin(p.world), std::end(p.world), std::begin(scene.props[p.on].world)));
        CHECK_EQ(p.group, std::string(kHomesteadGroup));
        CHECK(scene.models[p.model].stand >= 0 && scene.models[p.model].fileId == 0);
    }
    CHECK_EQ(scene.props[placed].model, scene.props[placed + 2].model);   // both hold the sword
    CHECK_EQ(scene.props[placed + 3].model, scene.props[placed + 4].model);
}

CM_TEST(homestead_stands, a_crowd_has_an_end) {
    std::vector<std::pair<int, std::string>> many;
    for (int i = 0; i < 300; ++i) many.push_back({720, "<payload pt=\"3\" v=\"1\">" + std::to_string(i + 1) + "</payload>"});
    const HomesteadPlan plan = plan_of(many);
    CHECK_EQ(plan.stands.size(), kMostStands);
    CHECK_EQ(plan.standOf.back(), -1);
    CHECK_EQ(plan.warnings.size(), size_t{1});
}

CM_TEST(homestead_stands, the_exports_say_what_is_on_them) {
    const HomesteadPlan plan = plan_of({{720, "<payload pt=\"3\" v=\"1\">12</payload>"},
                                        {437, "<payload pt=\"2\" v=\"1\">" + kLook + ";" + kSkins + ";" + kDyes + ";statuerelax</payload>"},
                                        {437, "<payload pt=\"2\" v=\"1\">bad</payload>"}});
    const nlohmann::json j = homestead_json(plan, 5, 10, false);
    CHECK_EQ(j["props"].size(), size_t{3});
    CHECK_EQ(j["props"][0]["holds"]["skin"].get<int>(), 12);
    const nlohmann::json& f = j["props"][1]["holds"];
    CHECK_EQ(f["race"].get<std::string>(), std::string("Human"));
    CHECK_EQ(f["clip"].get<std::string>(), std::string("StatueRelax"));
    CHECK_EQ(f["look"].size(), size_t{45});
    CHECK_EQ(f["skins"].size(), size_t{1});
    CHECK(!j["props"][2].contains("holds"));
    CHECK_EQ(j["props"][2]["payload"].get<std::string>(), std::string("bad"));
}
