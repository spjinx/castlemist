/// @file
/// @brief guess_model_name() and its label filters (name_guess.h), data-free.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2model.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <vector>

using castlemist::extract::GuessSource;
using castlemist::extract::guess_model_name;
using castlemist::extract::material_label;
using castlemist::extract::mesh_label;
using castlemist::extract::NameClues;
using castlemist::extract::NameGuess;

namespace {

NameClues shaped(uint32_t bones, float x, float y, float z) {
    NameClues c;
    c.shape.known = true;
    c.shape.meshes = 1;
    c.shape.inline_bones = bones;
    c.shape.size[0] = x;
    c.shape.size[1] = y;
    c.shape.size[2] = z;
    return c;
}

} // namespace

// ---- material names

CM_TEST(name_guess, material_shader_slots_are_generic) {
    for (const char* s : {"AmatShader1", "AmatShader1149", "AmatDouble2", "ArmorDouble1", "ArmorSingle", "DIFFUSE",
                          "diffuse", "Alpha", "LOD_MAT", "LODMAT", "LOD1", "lambert1", "double", "test1", "Skin",
                          "SKIN", "armor", "pasted__pasted__AmatShader98", "temp_AmatShader17", "import_AmatShader1",
                          "icon_AMat", "decal_AMat", "ssIcon_AMat", "lod", "default", ""})
        CHECK_EQ(material_label(s), std::string());
}

CM_TEST(name_guess, material_words_are_split_and_cleaned) {
    CHECK_EQ(material_label("KiteCityBoat_02:PlankGreen"), std::string("Kite City Boat"));
    CHECK_EQ(material_label("trapSetDragon:addIcon_AMat"), std::string("Trap Set Dragon"));
    CHECK_EQ(material_label("NornFemaleShader1"), std::string("Norn Female"));
    CHECK_EQ(material_label("pasted__VineGlowShader1"), std::string("Vine Glow"));
    CHECK_EQ(material_label("TrimStone2_Material"), std::string("Trim Stone"));
    CHECK_EQ(material_label("MudStuff2Mat"), std::string("Mud Stuff"));
    CHECK_EQ(material_label("woodmat3"), std::string("Wood"));
    CHECK_EQ(material_label("temp___ShieldMat1"), std::string("Shield"));
    CHECK_EQ(material_label("t_rug"), std::string("Rug"));
    CHECK_EQ(material_label("HORNS1"), std::string("Horns"));
    CHECK_EQ(material_label("BurningShellFX"), std::string("Burning Shell FX"));
    // The first meaningful ':' segment wins (Maya namespaces name the asset first).
    CHECK_EQ(material_label("CarvedDoorway:DoorwayLOW1:LOD"), std::string("Carved Doorway"));
    CHECK_EQ(material_label("pasted__AmatShader7:SandyRock"), std::string("Sandy Rock"));
}

CM_TEST(name_guess, material_garbage_is_no_label) {
    CHECK_EQ(material_label("Charr\x01" "Armor"), std::string());                 // control character
    CHECK_EQ(material_label("Gew\xC3\xA4nder"), std::string());                   // non-ASCII
    CHECK_EQ(material_label("\xFF\xFE\xFD\xFC"), std::string());                  // binary
    CHECK_EQ(material_label("1234_5678"), std::string());                         // numbers only
    CHECK_EQ(material_label("___::||__"), std::string());                         // separators only
    CHECK_EQ(material_label("ab"), std::string());                                // too short
    // An embedded NUL ends the C string the file stores.
    CHECK_EQ(material_label(std::string("Wood\0Garbage\x01", 14)), std::string("Wood"));
    CHECK_EQ(material_label(std::string("\0Wood", 5)), std::string());
    // Very long input: cut, never longer than the label limit, no crash.
    std::string longname;
    for (int i = 0; i < 2000; ++i) longname += "Tower";
    const std::string l = material_label(longname);
    CHECK(l.size() <= 48);
    std::string many;
    for (int i = 0; i < 500; ++i) many += "Big";
    CHECK(material_label(many).size() <= 48);
}

// ---- mesh names

CM_TEST(name_guess, mesh_generic_tokens) {
    for (const char* s : {"polysurface", "polysurfacea", "panel", "pannel", "lod", "mesh", "pasted", "base", "import",
                          "extrudedsurf", "pcube", "pcylinder", "clothstaticw", "clothstatics", "conegeo",
                          "decalvolume", "temppolysurf", "asset", "root", "tg", "", "ab"})
        CHECK_EQ(mesh_label(s), std::string());
}

CM_TEST(name_guess, mesh_names_kept_and_prefixes_stripped) {
    CHECK_EQ(mesh_label("ballooncrate"), std::string("ballooncrate"));
    CHECK_EQ(mesh_label("tombstone"), std::string("tombstone"));
    CHECK_EQ(mesh_label("importbucket"), std::string("bucket"));
    CHECK_EQ(mesh_label("pastedguilds"), std::string("guilds"));
    CHECK_EQ(mesh_label("temple"), std::string("temple"));  // "temp" is only generic on its own
}

CM_TEST(name_guess, mesh_garbage_is_no_label) {
    CHECK_EQ(mesh_label("Body"), std::string());           // detokenized names are lowercase only
    CHECK_EQ(mesh_label("lod01"), std::string());
    CHECK_EQ(mesh_label("r\xC3\xBCstung"), std::string());
    CHECK_EQ(mesh_label(std::string("crate\0x", 7)), std::string("crate"));
    CHECK_EQ(mesh_label(std::string(5000, 'a')).size(), size_t(48));
}

// ---- the rules

CM_TEST(name_guess, nothing_useful_is_no_guess) {
    NameClues c;
    CHECK(guess_model_name(c).empty());
    CHECK(guess_model_name(c).source == GuessSource::None);
    c.material_names = {"AmatShader1", "", "LOD_MAT"};
    c.mesh_names = {"polysurface", "lod", ""};
    c.siblings = {{"", "Skin", 3}, {"\x01\x02", "Skin", 1}, {"\xC3", "Skin", 1}};
    c.maps = {{"", true, 1}, {"\xFF", true, 1}};
    CHECK(guess_model_name(c).empty());
    c.shape.known = true;  // measured, but no meshes
    CHECK(guess_model_name(c).empty());
}

// The sibling helpers below (one candidate per other model).
castlemist::extract::GuessSibling sib(const char* name, const char* kind, uint32_t model,
                                      std::vector<uint32_t> users, uint32_t tex = 0) {
    castlemist::extract::GuessSibling s;
    s.name = name;
    s.kind = kind;
    s.model = model;
    s.users = std::move(users);
    s.texture_file_id = tex;
    return s;
}

CM_TEST(name_guess, priority_labels_then_siblings_then_maps_then_shape) {
    NameClues c = shaped(0, 10, 10, 10);
    c.material_names = {"KiteCityBoat_02:PlankGreen"};
    c.mesh_names = {"outrigger"};
    c.maps = {{"Lion's Arch", true, 1}};
    c.siblings = {sib("Sylvari Warden Coat", "Skin", 40, {2, 3}, 7001)};
    // A label with a sibling: both (owner decision on review R25 M3).
    NameGuess g = guess_model_name(c);
    CHECK(g.source == GuessSource::LabelAndSibling);
    CHECK_EQ(g.text, std::string("outrigger (like: Sylvari Warden Coat)"));
    CHECK(g.reason.find("mesh name 'outrigger'") != std::string::npos);
    CHECK(g.reason.find("; also Skin 'Sylvari Warden Coat' names model 40, which shares 2 textures") !=
          std::string::npos);

    c.siblings.clear();
    g = guess_model_name(c);
    CHECK(g.source == GuessSource::ArtistLabel);
    CHECK_EQ(g.text, std::string("outrigger"));  // mesh 0 comes before material 0 on a tie
    CHECK(g.reason.find("mesh name 'outrigger'") != std::string::npos);
    CHECK(g.reason.find("Kite City Boat") != std::string::npos);

    c.material_names.clear();
    c.mesh_names = {"polysurface"};
    c.siblings = {sib("Sylvari Warden Coat", "Skin", 40, {2}, 7001)};
    g = guess_model_name(c);
    CHECK(g.source == GuessSource::Sibling);
    CHECK_EQ(g.text, std::string("like: Sylvari Warden Coat"));

    c.siblings.clear();
    g = guess_model_name(c);
    CHECK(g.source == GuessSource::MapUsage);
    CHECK_EQ(g.text, std::string("prop from Lion's Arch"));

    c.maps.clear();
    g = guess_model_name(c);
    CHECK(g.source == GuessSource::Shape);
    CHECK_EQ(g.text, std::string("small prop"));
}

CM_TEST(name_guess, labels_repeated_and_specific_beat_surfaces) {
    NameClues c;
    // brokentree (mesh) vs Trim/Grass/Brick (surfaces): the thing, not its surface.
    c.mesh_names = {"brokentree", "polysurface", "polysurface", "polysurface", "lod"};
    c.material_names = {"AmatShader4", "Trim", "Grass", "Brick", "AmatShader8"};
    CHECK_EQ(guess_model_name(c).text, std::string("brokentree"));
    // A label used by most meshes outranks one used once.
    c.mesh_names = {"chain", "polysurface", "polysurface"};
    c.material_names = {"Wood", "Lantern", "Lantern"};
    CHECK_EQ(guess_model_name(c).text, std::string("Lantern"));
    // Only surfaces: still a guess, from the first.
    c.mesh_names = {"polysurface", "polysurface"};
    c.material_names = {"Plaster", "Thatch"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("Plaster"));
    CHECK(g.reason.find("material name 'Plaster'") != std::string::npos);
}

CM_TEST(name_guess, siblings_are_ranked_per_model) {
    NameClues c;
    // Two models sharing one texture each are two candidates, never one two-texture match
    // (review R25 M3): the model sharing two textures wins.
    c.siblings = {sib("Astralaria", "Skin", 10, {3}), sib("Astralaria", "Skin", 11, {3}), sib("Zap", "Skin", 12, {3, 3})};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("like: Zap"));
    // Non-ASCII API names are valid UTF-8 and kept; control characters are not.
    c.siblings = {sib("Ch\xC3\xA2teau\x01Gate", "Skin", 1, {2})};
    CHECK_EQ(guess_model_name(c).text, std::string("like: Ch\xC3\xA2teau Gate"));
    // Long API names are cut on a character boundary.
    std::string longname;
    for (int i = 0; i < 40; ++i) longname += "\xC3\xA9";  // 80 bytes of 'e acute'
    NameClues l;
    l.siblings = {sib(longname.c_str(), "Skin", 1, {2})};
    g = guess_model_name(l);
    CHECK(g.text.size() <= 6 + 64);
    CHECK_EQ((g.text.size() - 6) % 2, size_t(0));
}

CM_TEST(name_guess, shape_fallbacks) {
    NameClues c = shaped(0, 30, 39, 30);
    c.shape.external_rig = 15212;
    c.shape.rig_trait = "female body";
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("worn piece (female body rig)"));
    CHECK(g.reason.find("15212") != std::string::npos);

    c.shape.rig_trait.clear();
    CHECK_EQ(guess_model_name(c).text, std::string("worn piece"));

    c = shaped(54, 300, 200, 400);
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("rigged model (54 bones)"));
    CHECK(g.reason.find("its own skeleton of 54 bones") != std::string::npos);

    g = guess_model_name(shaped(7, 54, 53, 106));
    CHECK_EQ(g.text, std::string("prop"));
    CHECK(g.reason.find("7 bones of its own") != std::string::npos);
    CHECK_EQ(guess_model_name(shaped(19, 54, 53, 106)).text, std::string("prop"));
    CHECK_EQ(guess_model_name(shaped(20, 54, 53, 106)).text, std::string("rigged model (20 bones)"));
    CHECK_EQ(guess_model_name(shaped(2, 1372, 1223, 1034)).text, std::string("large prop"));
    CHECK_EQ(guess_model_name(shaped(13, 3286, 3286, 5498)).text, std::string("very large prop"));
    g = guess_model_name(shaped(0, 0, 0, 0));
    CHECK_EQ(g.text, std::string("prop"));
    CHECK_EQ(g.reason, std::string("no skeleton"));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK_EQ(guess_model_name(shaped(0, nan, nan, nan)).text, std::string("prop"));
}

// ---- tool defaults and the input contract (review R23 L9)

CM_TEST(name_guess, material_tool_defaults_in_any_case_and_suffix) {
    for (const char* s : {"pCube1", "PCUBE12", "pcube", "polySurface1", "POLYSURFACE7", "polySurfaceShape4",
                          "pCylinder3", "pSphere1", "pPlane2", "lambert1", "Lambert12SG", "blinn1", "BLINN3",
                          "phong2", "phongE1", "initialShadingGroup", "InitialShadingGroup1", "standardSurface2",
                          "aiStandardSurface1", "pasted__pCube1", "pCube1:polySurface2", "pCube1_lambert2",
                          "nurbsSphere1", "transform1", "StingrayPBS1", "stingrayPBS3SG"})
        CHECK_EQ(material_label(s), std::string());
    // A real name next to a default keeps only the real part.
    CHECK_EQ(material_label("pCube1_Wagon"), std::string("Wagon"));
    CHECK_EQ(material_label("polySurface3:CarvedDoorway"), std::string("Carved Doorway"));
    // A compound name that merely contains a default word is kept.
    CHECK_EQ(material_label("CubeHouse"), std::string("Cube House"));
    CHECK_EQ(material_label("TorusKnot_pTorus1"), std::string("Torus Knot"));
    CHECK_EQ(material_label("PolySurfaceBoat"), std::string("Poly Surface Boat"));
    // Only the tool's default is dropped, not a real name it begins with.
    CHECK_EQ(material_label("Stingray"), std::string("Stingray"));
}

CM_TEST(name_guess, label_input_contract_nul_and_length) {
    // Documented: an embedded NUL ends the input; only the first 256 bytes are read.
    CHECK_EQ(material_label(std::string("Lantern\0pCube1", 14)), std::string("Lantern"));
    std::string padded(300, '_');
    padded += "Lantern";  // past the 256 bytes read: judged by its first 256 bytes
    CHECK_EQ(material_label(padded), std::string());
    CHECK_EQ(material_label(std::string(254, '_') + "Lantern"), std::string());  // cut to "La"
    CHECK_EQ(material_label(std::string(250, '_') + "Lantern"), std::string("Lanter"));
    CHECK_EQ(material_label(std::string(240, '_') + "Lantern"), std::string("Lantern"));
    CHECK_EQ(mesh_label(std::string(300, 'z')).size(), size_t(48));
}

CM_TEST(name_guess, api_names_must_be_shortest_form_utf8) {
    auto sib = [](const std::string& name) {
        NameClues c;
        c.siblings = {::sib(name.c_str(), "Skin", 1, {2})};
        return guess_model_name(c).text;
    };
    CHECK_EQ(sib("Ch\xC3\xA2teau"), std::string("like: Ch\xC3\xA2teau"));
    CHECK_EQ(sib("\xF0\x9F\x90\x89 Dragon"), std::string("like: \xF0\x9F\x90\x89 Dragon"));  // U+1F409
    CHECK_EQ(sib("\xEF\xBF\xBD"), std::string("like: \xEF\xBF\xBD"));                         // U+FFFD
    for (const char* bad : {"A\xC0\xAF", "A\xC1\xBF", "A\xE0\x80\xAF", "A\xE0\x9F\xBF", "A\xF0\x80\x80\xAF",
                            "A\xF0\x8F\xBF\xBF", "A\xED\xA0\x80", "A\xED\xBF\xBF", "A\xF4\x90\x80\x80",
                            "A\xF5\x80\x80\x80", "A\xF7\xBF\xBF\xBF", "A\xF8\x88\x80\x80\x80"})
        CHECK_EQ(sib(bad), std::string());
    CHECK_EQ(sib("\xED\x9F\xBF"), std::string("like: \xED\x9F\xBF"));          // U+D7FF, just below
    CHECK_EQ(sib("\xF4\x8F\xBF\xBF"), std::string("like: \xF4\x8F\xBF\xBF"));  // U+10FFFF, the last
}

// ---- index clues: siblings sharing rare textures, maps placing the model

namespace {

castlemist::extract::GuessMap map_of(const char* name, bool named, uint32_t placements, uint32_t map_id = 0,
                                     uint32_t entry = 0) {
    castlemist::extract::GuessMap m{name, named, placements};
    m.map_id = map_id;
    m.entry = entry;
    return m;
}

} // namespace

CM_TEST(name_guess, sibling_reason_names_the_model_the_texture_and_how_rare_it_is) {
    NameClues c;
    c.siblings = {sib("Sylvari Warden Coat", "Skin", 4321, {2}, 123456)};
    NameGuess g = guess_model_name(c);
    CHECK(g.source == GuessSource::Sibling);
    CHECK_EQ(g.text, std::string("like: Sylvari Warden Coat"));
    CHECK_EQ(g.reason, std::string("Skin 'Sylvari Warden Coat' names model 4321, which shares texture 123456 with "
                                   "this one; 2 models use it"));
    c.siblings = {sib("Sylvari Warden Coat", "Skin", 4321, {3, 2, 9}, 123456)};
    g = guess_model_name(c);
    CHECK_EQ(g.reason, std::string("Skin 'Sylvari Warden Coat' names model 4321, which shares 3 textures with this "
                                   "one (the rarest 123456); 2 models use the rarest"));
}

// Review R25 M3: without a label, the rule kSiblingRule decides; AnyRare is what a
// sibling needs to stand beside a label.
CM_TEST(name_guess, sibling_rules) {
    using castlemist::extract::GuessSibling;
    using castlemist::extract::SiblingRule;
    using castlemist::extract::sibling_passes;
    const GuessSibling none = sib("A", "Skin", 1, {});
    const GuessSibling common = sib("A", "Skin", 1, {11, 40});  // over the cutoff: not shared rarely
    const GuessSibling one_of_ten = sib("A", "Skin", 1, {10});
    const GuessSibling one_of_three = sib("A", "Skin", 1, {3});
    const GuessSibling pair = sib("A", "Skin", 1, {2});
    const GuessSibling two_rare = sib("A", "Skin", 1, {3, 10});
    const GuessSibling two_wide = sib("A", "Skin", 1, {4, 10});
    for (const GuessSibling* s : {&none, &common}) {
        CHECK_FALSE(sibling_passes(*s, SiblingRule::AnyRare));
        CHECK_FALSE(sibling_passes(*s, SiblingRule::Strict));
    }
    for (const GuessSibling* s : {&one_of_ten, &one_of_three, &pair, &two_rare, &two_wide})
        CHECK(sibling_passes(*s, SiblingRule::AnyRare));
    CHECK_FALSE(sibling_passes(one_of_ten, SiblingRule::Strict));
    CHECK_FALSE(sibling_passes(one_of_three, SiblingRule::Strict));
    CHECK(sibling_passes(pair, SiblingRule::Strict));
    CHECK(sibling_passes(two_rare, SiblingRule::Strict));
    CHECK_FALSE(sibling_passes(two_wide, SiblingRule::Strict));
    // With a label, a sibling AnyRare passes is shown beside it whatever the rule.
    NameClues c;
    c.mesh_names = {"bow"};
    c.siblings = {one_of_ten};
    c.siblings[0].name = "Verdant Bow";
    CHECK_EQ(guess_model_name(c).text, std::string("bow (like: Verdant Bow)"));
    c.siblings = {common};
    CHECK_EQ(guess_model_name(c).text, std::string("bow"));
}

CM_TEST(name_guess, sibling_ranking_is_deterministic) {
    using castlemist::extract::best_sibling;
    using castlemist::extract::GuessSibling;
    using castlemist::extract::SiblingRule;
    // More shared entries, then the rarest, then fewer uses, then the model, then the
    // name order -- whatever order they come in.
    std::vector<GuessSibling> v = {sib("E", "Skin", 5, {2}, 0),    sib("D", "Skin", 4, {3, 3}, 0),
                                   sib("C", "Skin", 3, {2, 9}, 0), sib("B", "Skin", 2, {2, 5}, 0),
                                   sib("A", "Skin", 9, {2, 5}, 0), sib("F", "Skin", 2, {2, 5}, 0)};
    v[5].name_order = 1;
    const std::vector<std::string> want = {"B", "F", "A", "C", "D", "E"};
    for (int round = 0; round < 6; ++round) {
        std::rotate(v.begin(), v.begin() + 1, v.end());
        std::vector<GuessSibling> left = v;
        std::vector<std::string> got;
        while (const GuessSibling* b = best_sibling(left, SiblingRule::AnyRare)) {
            got.push_back(b->name);
            left.erase(left.begin() + (b - left.data()));
        }
        CHECK(got == want);
    }
    // A sibling without a usable name is skipped.
    CHECK(best_sibling({sib("\x01", "Skin", 1, {2})}, SiblingRule::AnyRare) == nullptr);
}

CM_TEST(name_guess, a_long_sibling_beside_a_label_is_cut_on_a_character) {
    NameClues c;
    c.mesh_names = {"bow"};
    std::string longname = "Verdant ";
    for (int i = 0; i < 20; ++i) longname += "\xC3\xA9";  // 'e acute'
    c.siblings = {sib(longname.c_str(), "Skin", 1, {2})};
    const NameGuess g = guess_model_name(c);
    CHECK(g.source == GuessSource::LabelAndSibling);
    CHECK(g.text.rfind("bow (like: Verdant ", 0) == 0);
    CHECK(g.text.size() <= std::string("bow (like: )").size() + 32);
    const std::string tail = "\xE2\x80\xA6)";  // the ellipsis, then the bracket
    CHECK(g.text.size() > tail.size() && g.text.compare(g.text.size() - tail.size(), tail.size(), tail) == 0);
    // Whole characters only before the ellipsis.
    const size_t inner = g.text.size() - tail.size() - std::string("bow (like: Verdant ").size();
    CHECK_EQ(inner % 2, size_t(0));
    // The info panel's reason keeps the whole name.
    CHECK(g.reason.find(longname) != std::string::npos);
}

CM_TEST(name_guess, map_clue_names_a_few_maps_and_counts_maps) {
    NameClues c;
    c.maps = {map_of("Lion's Arch", true, 4, 50, 900)};
    NameGuess g = guess_model_name(c);
    CHECK(g.source == GuessSource::MapUsage);
    CHECK_EQ(g.text, std::string("prop from Lion's Arch"));
    CHECK_EQ(g.reason, std::string("placed in map 'Lion's Arch' 4 times"));
    // A named map before a stand-in placing it more often.
    c.maps = {map_of("map file 123", false, 50, 0, 901), map_of("Divinity's Reach", true, 1, 18, 902)};
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("prop from Divinity's Reach"));
    CHECK_EQ(g.reason, std::string("placed in map 'Divinity's Reach' 1 time and in 1 other map"));
    // Only stand-ins: the stand-in, said as one.
    c.maps = {map_of("map file 123", false, 2, 0, 901)};
    CHECK_EQ(guess_model_name(c).text, std::string("prop from map file 123"));
    // Review R25 L1: four map files of one map are one map, not "prop in 4 maps".
    c.maps = {map_of("Lion's Arch", true, 1, 50, 900), map_of("Lion's Arch", true, 2, 50, 903),
              map_of("Lion's Arch", true, 3, 50, 904), map_of("Lion's Arch", true, 1, 50, 905)};
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("prop from Lion's Arch"));
    CHECK_EQ(g.reason, std::string("placed in map 'Lion's Arch' 7 times"));
    // Maps that share a name but not an id are separate maps; names are shown as given
    // (owner decision: "???" and "(Private)" variants are kept as they are).
    c.maps = {map_of("???", true, 1, 7, 910), map_of("???", true, 1, 8, 911), map_of("Arena (Private)", true, 5, 9, 912),
              map_of("Arena", true, 1, 10, 913)};
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("prop in 4 maps"));
    CHECK_EQ(g.reason, std::string("placed in 4 maps, most often in 'Arena (Private)' (5 times)"));
    c.maps.pop_back();
    CHECK_EQ(guess_model_name(c).text, std::string("prop from Arena (Private)"));
    // Not every map file looked at: the count is of map entries, and says so.
    c.maps = {map_of("A", true, 1, 1, 920), map_of("B", true, 9, 2, 921), map_of("C", true, 2, 3, 922)};
    CHECK_EQ(guess_model_name(c).text, std::string("prop from B"));
    c.map_total = 40;
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("prop in 40 map entries"));
    CHECK_EQ(g.reason, std::string("placed by 40 map files (several can belong to one map), most often in 'B' (9 times)"));
    c.map_total = 3;
    c.map_total_capped = true;
    CHECK_EQ(guess_model_name(c).text, std::string("prop in 3+ map entries"));
    c.map_total_capped = false;
    c.map_total = 0;
    // Garbage names are dropped.
    c.maps = {map_of("", true, 5), map_of("\x01\x02", true, 5)};
    CHECK(guess_model_name(c).empty());
}

CM_TEST(name_guess, index_clues_rank_like_the_whole_guess) {
    using castlemist::extract::guess_with_index_clues;
    NameClues c = shaped(0, 10, 10, 10);
    c.mesh_names = {"outrigger"};
    const NameGuess label = guess_model_name(c);
    const NameClues shape_only = shaped(0, 10, 10, 10);
    const NameGuess shape = guess_model_name(shape_only);
    const std::vector<castlemist::extract::GuessSibling> sibs = {sib("Boat Skin", "Skin", 77, {2}, 5)};
    const std::vector<castlemist::extract::GuessSibling> weak = {sib("Boat Skin", "Skin", 77, {9}, 5)};
    const std::vector<castlemist::extract::GuessMap> maps = {map_of("Lion's Arch", true, 1, 50, 900)};
    // A sibling stands beside a label; a strong one beats a map; a map beats a shape.
    CHECK_EQ(guess_with_index_clues(label, sibs, maps, 0).text, std::string("outrigger (like: Boat Skin)"));
    CHECK_EQ(guess_with_index_clues(label, weak, maps, 0).text, std::string("outrigger (like: Boat Skin)"));
    CHECK_EQ(guess_with_index_clues(label, {}, maps, 0).text, std::string("outrigger"));
    CHECK_EQ(guess_with_index_clues(shape, sibs, maps, 0).text, std::string("like: Boat Skin"));
    CHECK_EQ(guess_with_index_clues(shape, {}, maps, 0).text, std::string("prop from Lion's Arch"));
    CHECK_EQ(guess_with_index_clues(shape, {}, {}, 0).text, shape.text);
    CHECK(guess_with_index_clues(NameGuess{}, {}, {}, 0).empty());
    // The same as guessing with every clue at once.
    for (const auto& base : {label, shape})
        for (const auto* s : {&sibs, &weak}) {
            NameClues all = base.source == GuessSource::Shape ? shape_only : c;
            all.siblings = *s;
            all.maps = maps;
            CHECK_EQ(guess_with_index_clues(base, *s, maps, 0).text, guess_model_name(all).text);
            CHECK_EQ(guess_with_index_clues(base, *s, maps, 0).reason, guess_model_name(all).reason);
            all.siblings.clear();
            CHECK_EQ(guess_with_index_clues(base, {}, maps, 0).text, guess_model_name(all).text);
        }
}

CM_TEST(name_guess, siblings_only_from_skins_and_mount_skins) {
    using castlemist::extract::sibling_kind_allowed;
    namespace cmap = castlemist::cmap;
    CHECK(sibling_kind_allowed(cmap::CONTENT_TYPE_SKIN));
    CHECK(sibling_kind_allowed(cmap::CONTENT_TYPE_MOUNT_SKIN));
    for (uint32_t t : {0u, cmap::CONTENT_TYPE_ITEM, cmap::CONTENT_TYPE_OUTFIT, 45u, 64u, 9999u, 0xFFFFFFFFu})
        CHECK_FALSE(sibling_kind_allowed(t));
}
