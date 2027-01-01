/// @file
/// @brief guess_model_name() and its label filters (name_guess.h), data-free.

#include "test_framework.h"

#include "castlemist/extract/model_types.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/format/content_map.h"
#include "castlemist/native/gw2model_types.hpp"

#include <algorithm>
#include <limits>
#include <string>
#include <tuple>
#include <vector>

using castlemist::extract::GuessSource;
using castlemist::extract::guess_model_name;
using castlemist::extract::material_label;
using castlemist::extract::mesh_label;
using castlemist::extract::NameClues;
using castlemist::extract::NameGuess;
using castlemist::extract::weapon_trait_from_points;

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
    CHECK_EQ(mesh_label("Body"), std::string());           // labelName64 names are lowercase only
    CHECK_EQ(mesh_label("lod01"), std::string());          // the suffix goes, and "lod" is generic
    CHECK_EQ(mesh_label("rig_shield"), std::string());     // spaces are the only separator it prints
    CHECK_EQ(mesh_label("rig1shield"), std::string());     // digits only as the two-digit suffix
    CHECK_EQ(mesh_label("rig shield1"), std::string());
    CHECK_EQ(mesh_label("r\xC3\xBCstung"), std::string());
    CHECK_EQ(mesh_label(std::string("crate\0x", 7)), std::string("crate"));
    CHECK_EQ(mesh_label(std::string(5000, 'a')).size(), size_t(48));
}

// labelName64's whole names (GV3 item 3): a space for each character the token could not
// hold, a two-digit suffix, and the last word cut short when all twelve letters are used.
// These are the GV2 census's mesh name examples, decoded whole.
CM_TEST(name_guess, mesh_labels_are_split_into_words) {
    CHECK_EQ(mesh_label(" brandedchar"), std::string("brandedchar"));  // was "" (a leading 0 group)
    CHECK_EQ(mesh_label("lowpoly   ne"), std::string("lowpoly"));
    CHECK_EQ(mesh_label("mesh polysur"), std::string());               // "polysur" is cut from "polysurface"
    CHECK_EQ(mesh_label("katja file f"), std::string("katja"));  // "file": the export's "_file_"
    CHECK_EQ(mesh_label("closer file"), std::string("closer"));
    CHECK_EQ(mesh_label("cat body   p"), std::string("cat"));
    CHECK_EQ(mesh_label("rig  shield01"), std::string("rig shield"));
    CHECK_EQ(mesh_label("mesh forging"), std::string("forging"));      // may be cut short, but alone
    CHECK_EQ(mesh_label("teeth   mesh"), std::string("teeth"));
    CHECK_EQ(mesh_label("shield door"), std::string("shield door"));
    CHECK_EQ(mesh_label(" hair hair"), std::string("hair"));           // each word once
    CHECK_EQ(mesh_label("hair mesh01"), std::string("hair"));
    CHECK_EQ(mesh_label("crate01"), std::string("crate"));
    CHECK_EQ(mesh_label("importbucket a"), std::string("bucket"));     // the old rules, word by word
    CHECK_EQ(mesh_label("polysurface a"), std::string());
    // Beside other words, tool and slot words go too (kGenericWords; a single word keeps the
    // old rules), and Maya's duplicate marks after the first word (measured on 2026-12-16).
    CHECK_EQ(mesh_label("choya    low10"), std::string("choya"));
    CHECK_EQ(mesh_label("low"), std::string("low"));
    CHECK_EQ(mesh_label("saddle  dupe"), std::string("saddle"));
    CHECK_EQ(mesh_label("furr dupextr"), std::string("furr"));
    CHECK_EQ(mesh_label("bow dup"), std::string("bow"));
}

// The exporter's and Maya's marks go only after another word (review R47 L4): a name of one
// word keeps the rules it had before the split, which kept these words.
CM_TEST(name_guess, marks_go_only_after_another_word) {
    CHECK_EQ(mesh_label("file"), std::string("file"));
    CHECK_EQ(mesh_label("dup"), std::string("dup"));
    CHECK_EQ(mesh_label("dupe"), std::string("dupe"));
    CHECK_EQ(mesh_label("  dupe"), std::string("dupe"));      // one word, after a lost character
    CHECK_EQ(mesh_label("dupeguard"), std::string("dupeguard"));
    CHECK_EQ(mesh_label("dupextract"), std::string("dupextract"));
    CHECK_EQ(mesh_label("file cabinet"), std::string("file"));  // twelve letters: "cabinet" may be cut
    CHECK_EQ(mesh_label("file  lid"), std::string("file lid"));
    CHECK_EQ(mesh_label("reptile file"), std::string("reptile"));
    CHECK_EQ(mesh_label("gate dupeguard"), std::string("gate dupeguard"));  // only the marks themselves
    CHECK_EQ(mesh_label("gate dupexx"), std::string("gate"));
}

// A qualifier (old, new, high, low, double, ...) stays before a word that is kept, where it
// tells two meshes apart, and goes elsewhere (review R47 L4). Tool words always go.
CM_TEST(name_guess, qualifiers_stay_before_a_kept_word) {
    CHECK_EQ(mesh_label("old gate"), std::string("old gate"));
    CHECK_EQ(mesh_label("new gate"), std::string("new gate"));
    CHECK_EQ(mesh_label("high wall"), std::string("high wall"));
    CHECK_EQ(mesh_label("double door"), std::string("double door"));
    CHECK_EQ(mesh_label("old mesh gate"), std::string("old gate"));
    CHECK_EQ(mesh_label("gate old"), std::string("gate"));          // after the word: a mark
    CHECK_EQ(mesh_label("choya    low10"), std::string("choya"));
    CHECK_EQ(mesh_label("main group09"), std::string());            // nothing left to qualify
    CHECK_EQ(mesh_label("old new"), std::string());
    CHECK_EQ(mesh_label("new"), std::string("new"));                 // one word: the old rules
    CHECK_EQ(mesh_label("mesh gate"), std::string("gate"));
    CHECK_EQ(mesh_label("gate tex"), std::string("gate"));
}

// Only a word that ends at the twelfth letter can be cut short. Beside a kept word it is a
// fragment of unknown length and is dropped ("astral manti"); as the whole name it is kept,
// as before the split; anywhere else the same letters are kept.
CM_TEST(name_guess, only_a_word_at_the_twelfth_letter_is_treated_as_cut) {
    CHECK_EQ(mesh_label("lantern pcyl"), std::string("lantern"));
    CHECK_EQ(mesh_label("lantern pcyl01"), std::string("lantern"));
    CHECK_EQ(mesh_label("lanter pcyl"), std::string("lanter pcyl"));
    CHECK_EQ(mesh_label("pcyl lantern"), std::string("pcyl"));
    CHECK_EQ(mesh_label("astral manti"), std::string("astral"));
    CHECK_EQ(mesh_label("armor heavy"), std::string("armor heavy"));    // eleven letters: not cut
    CHECK_EQ(mesh_label("ballooncrate"), std::string("ballooncrate"));  // the whole name
    CHECK_EQ(mesh_label("wanticeh fil"), std::string("wanticeh"));     // "fil", cut from "file"
    CHECK_EQ(mesh_label("wings file h"), std::string("wings"));
}

// mesh_label_info() is mesh_label() with the fallback's flag, which the submesh list marks:
// set only when the label rests on a last word that may be cut short.
CM_TEST(name_guess, mesh_label_info_flags_only_the_cut_word_fallback) {
    using castlemist::extract::mesh_label_info;
    for (const char* raw : {"mesh lantern", "new pandafur", "cloth lanter", "bike  sets m", "astral manti",
                            "ballooncrate", "rig  shield01", "mesh polysur", "polysurface12", ""}) {
        CHECK_EQ(mesh_label_info(raw).text, mesh_label(raw));
    }
    CHECK(mesh_label_info("mesh lantern").tentative);
    CHECK(mesh_label_info("mesh lantern07").tentative);
    CHECK(mesh_label_info("new pandafur").tentative);
    CHECK_FALSE(mesh_label_info("bike  sets m").tentative);  // the cut "m" goes beside "bike sets"
    CHECK_FALSE(mesh_label_info("astral manti").tentative);
    CHECK_FALSE(mesh_label_info("ballooncrate").tentative);  // one word: the whole name
    CHECK_FALSE(mesh_label_info("lanter pcyl").tentative);   // eleven letters: nothing cut
    CHECK_FALSE(mesh_label_info("mesh polysur").tentative);  // no label, no flag
}

// When nothing else names the mesh, the last word stays although it may be cut short
// (review R47 M3): "mesh lantern" fits the token exactly, and "lantern" is a whole word. It
// still goes when it could be the start of a tool word or is too short to tell.
CM_TEST(name_guess, a_last_word_stays_when_nothing_else_names_the_mesh) {
    CHECK_EQ(mesh_label("mesh lantern"), std::string("lantern"));
    CHECK_EQ(mesh_label("mesh lantern07"), std::string("lantern"));
    CHECK_EQ(mesh_label("new pandafur"), std::string("new pandafur"));  // 3695759's ten meshes
    CHECK_EQ(mesh_label("mesh forging"), std::string("forging"));
    CHECK_EQ(mesh_label("cloth lanter"), std::string("lanter"));
    CHECK_EQ(mesh_label("mesh polysur"), std::string());   // the start of "polysurface"
    CHECK_EQ(mesh_label("geo     pcyl"), std::string());   // of "pcylinder"
    CHECK_EQ(mesh_label("main  dupext"), std::string());   // of "dupextract"
    CHECK_EQ(mesh_label("old file ear"), std::string());   // under six letters: Maya's leftovers
    CHECK_EQ(mesh_label("pasted  wiza"), std::string());
    CHECK_EQ(mesh_label(" merged bill"), std::string());
    CHECK_EQ(mesh_label("b pastedarro"), std::string());  // six letters after Maya's prefix
    CHECK_EQ(mesh_label("mesh  flame"), std::string("flame"));  // eleven letters: not cut
    CHECK_EQ(mesh_label("mesh mesh lo"), std::string());
    CHECK_EQ(mesh_label("lod   double"), std::string());   // a qualifier with nothing after it
}

// Such a word is a half vote, and only a fallback: a label of whole words, however few its
// votes, wins over any number of them (196066's "IMP Hair" material against meshes cut to
// "humanma"). The reason says the word may be cut short.
CM_TEST(name_guess, a_kept_cut_word_is_only_a_fallback) {
    NameClues c;
    c.mesh_names = {"mesh lantern", "mesh lantern", "mesh lantern", "barrel"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("barrel"));
    c.mesh_names = {"mesh humanma", "mesh humanma", "mesh humanma", ""};
    c.material_names = {"", "", "", "IMPHair"};
    CHECK_EQ(guess_model_name(c).text, std::string("IMP Hair"));
    c.material_names = {};
    c.mesh_names = {"mesh lantern", "mesh lantern", "mesh forging"};  // fallbacks among themselves
    CHECK_EQ(guess_model_name(c).text, std::string("lantern"));
    c.mesh_names = {"mesh lantern"};
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("lantern"));
    CHECK(g.source == GuessSource::ArtistLabel);
    CHECK(g.reason.find("mesh name 'mesh lantern' (its last word may be cut short)") != std::string::npos);
    c.mesh_names = {"mesh lantern", "lantern"};  // a whole "lantern" elsewhere: firm, no caveat
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("lantern"));
    CHECK(g.reason.find("cut short") == std::string::npos);
    c.mesh_names = {"new pandafur", "new pandafur", "pandafur", "panda"};  // 3695759: the whole word wins
    CHECK_EQ(guess_model_name(c).text, std::string("pandafur"));
}

// ---- votes of a phrase and its shorter forms (review R47 M1)

// fileId 3720497's votes: six "bike" meshes, two of which the whole name makes "bike sets",
// and four "actionpoint" meshes seen first. The phrase keeps the votes of "bike" and wins.
CM_TEST(name_guess, a_phrase_keeps_the_votes_of_its_shorter_form) {
    NameClues c;
    c.mesh_names = {"actionpoint", "actionpoint", "actionpoint", "actionpoint", "bike", "bike",
                    "bike", "bike", "bike  sets m", "bike  sets m"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("bike sets"));
    CHECK(g.reason.find("mesh name 'bike  sets m'; agreeing labels: bike; other labels: actionpoint") !=
          std::string::npos);
    // Before the split all six said "bike": the same model then, the same winner now.
    c.mesh_names = {"actionpoint", "actionpoint", "actionpoint", "actionpoint", "bike", "bike", "bike", "bike", "bike", "bike"};
    CHECK_EQ(guess_model_name(c).text, std::string("bike"));
}

// fileId 44165: a "rig  shield01" mesh and two "Rig" materials against three "Charr Skin
// Gray" materials, which come later. Before the split "rig" won on order; the materials'
// short form now lends its votes to the mesh's phrase.
CM_TEST(name_guess, materials_lend_their_votes_to_a_mesh_phrase) {
    NameClues c;
    c.mesh_names = {"rig  shield01", "", "", "", ""};
    c.material_names = {"Rig", "Rig", "CharrSkinGray", "CharrSkinGray", "CharrSkinGray"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("rig shield"));
    CHECK(g.reason.find("agreeing labels: Rig") != std::string::npos);
    // fileId 56463: "shield door" beside two "shield" meshes and two "Shield" materials.
    c.mesh_names = {"shield door", "shield", "shield", "", ""};
    c.material_names = {"", "", "", "ShieldMat", "ShieldMat"};
    CHECK_EQ(guess_model_name(c).text, std::string("shield door"));
}

// Only a phrase's first words agree with it, as the cut-off decode gave them: "door" is no
// short form of "shield door", nor "fur" of "neck fur" (3376289), and "Shield Metal" no form
// of "shield door". A root that two phrases share wins over either, so the guess is the
// shorter, common label, as before the split.
CM_TEST(name_guess, only_a_phrases_first_words_agree_with_it) {
    NameClues c;
    c.mesh_names = {"door", "door", "shield door", "shield"};
    c.material_names = {"", "", "", "ShieldMetal"};
    // door 4 first; shield door 2 + shield 2 = 4, seen later; Shield Metal 2 lends nothing.
    CHECK_EQ(guess_model_name(c).text, std::string("door"));
    c.mesh_names = {"shield", "door", "door", "shield door"};
    CHECK_EQ(guess_model_name(c).text, std::string("shield door"));  // now seen first
    c.mesh_names = {"body fur she", "neck fur", "tail fur", "ear fur", "ear tuffs", "whiskers"};
    c.material_names = {};
    // Not the shared surface "fur": "ear fur" and "ear tuffs" share "ear" (as before the split).
    CHECK_EQ(guess_model_name(c).text, std::string("ear"));
    // A surface label lends its votes to its phrases but gathers none of theirs (3376248): the
    // phrases' "ice" counts half, as it did as the cut-off name.
    c.mesh_names = {"ramwarclaw", "ramwarclaw", "ice tail", "ice legs", "ice bottomho"};
    CHECK_EQ(guess_model_name(c).text, std::string("ramwarclaw"));  // 4; ice 1, each phrase 2 + 1
    c.mesh_names = {"ice tail", "ice bottomho", "ice bottomho", "ramwarclaw"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("ice tail"));                       // 2 + 2 against 2
    CHECK(g.reason.find("agreeing labels: ice; other labels: ramwarclaw") != std::string::npos);
    c.mesh_names = {"tower", "tower", "rig shield", "rig door", "rig"};
    c.material_names = {};
    g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("rig"));  // rig 2 + 2 + 2 against tower 4 and each phrase 4
    CHECK(g.reason.find("agreeing labels: rig door, rig shield; other labels: tower") != std::string::npos);
    c.mesh_names = {"tower", "tower", "tower", "tower", "rig shield", "rig door", "rig"};
    CHECK_EQ(guess_model_name(c).text, std::string("tower"));
}

// Two phrases that share their first words, with no label of those words (3376289's "ear
// fur" and "ear tuffs", which were two "ear" votes before the split): the shared start
// gathers both, as the cut-off name did. One phrase alone keeps its own text, and a start of
// qualifiers or surfaces only ("old", "hair") is no label.
CM_TEST(name_guess, phrases_that_share_a_start_keep_its_votes) {
    NameClues c;
    c.mesh_names = {"whiskers", "janthirwilds", "ear fur", "ear tuffs"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("ear"));
    CHECK(g.reason.find("the start of mesh name 'ear fur'; agreeing labels: ear fur, ear tuffs; other labels: "
                        "janthirwilds, whiskers") != std::string::npos);
    c.mesh_names = {"whiskers", "ear fur", "ear fur"};  // one phrase: its own text
    CHECK_EQ(guess_model_name(c).text, std::string("ear fur"));
    c.mesh_names = {"whiskers", "old gate", "old door"};
    CHECK_EQ(guess_model_name(c).text, std::string("whiskers"));
    c.mesh_names = {"hair teeth", "hair door"};  // nor a surface ("hair"): 1 + 2 would beat 2
    CHECK_EQ(guess_model_name(c).text, std::string("hair door"));
    c.mesh_names = {"tower", "big ear fur", "big ear tuffs"};
    CHECK_EQ(guess_model_name(c).text, std::string("big ear"));  // the longest shared start
    c.mesh_names = {};
    c.material_names = {"ShieldMetal", "ShieldWood"};             // materials make no start
    CHECK_EQ(guess_model_name(c).text, std::string("Shield Metal"));
}

// Only a phrase a mesh voted for gathers votes: material labels of several words group with
// nothing, as before the split ("Kite City Boat" and a "kite" mesh stay two labels).
CM_TEST(name_guess, a_material_phrase_gathers_no_votes) {
    NameClues c;
    c.mesh_names = {"", "", "", "kite"};
    c.material_names = {"BarrelWood", "BarrelWood", "KiteCityBoat", "KiteCityBoat"};
    // "Barrel Wood" 4 (seen first) against "Kite City Boat" 4 and "kite" 2, which stay apart.
    CHECK_EQ(guess_model_name(c).text, std::string("Barrel Wood"));
}

// A label of words names a surface only when every word does: "teeth" ranks below "shield
// door", as a single surface word ranked below any other label before the split.
CM_TEST(name_guess, a_mesh_label_of_surface_words_only_ranks_below_a_thing) {
    NameClues c;
    c.mesh_names = {"teeth   mesh", "shield door"};
    NameGuess g = guess_model_name(c);
    CHECK_EQ(g.text, std::string("shield door"));
    CHECK(g.source == GuessSource::ArtistLabel);
    CHECK(g.reason.find("mesh name 'shield door'") != std::string::npos);
    c.mesh_names = {"hair teeth", "wood plank"};  // all surface words: first comes first
    CHECK_EQ(guess_model_name(c).text, std::string("hair teeth"));
    c.mesh_names = {"hair teeth", "hair door"};   // "door" is no surface
    CHECK_EQ(guess_model_name(c).text, std::string("hair door"));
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

// ---- weapon attach points

namespace {
std::string wt(std::vector<std::string> names) { return weapon_trait_from_points(names); }
} // namespace

// Each result, from the point sets retail weapons carry (2026-12-17).
CM_TEST(name_guess, weapon_trait_each_result) {
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:FXTip", "actionpoint:ShieldGrip"}), std::string("shield"));
    CHECK_EQ(wt({"actionpoint:BowStringBot", "actionpoint:BowStringMid", "actionpoint:BowStringTop",
                 "actionpoint:FXTip", "actionpoint:RGripHand", "actionpoint:RStowBack"}),
             std::string("bow"));
    CHECK_EQ(wt({"actionpoint:FXTip", "actionpoint:RGripHand", "actionpoint:RStowBack"}),
             std::string("two-handed weapon"));
    CHECK_EQ(wt({"actionpoint:FXTip", "actionpoint:LStowBack", "actionpoint:RGripHand"}),
             std::string("two-handed weapon"));
    CHECK_EQ(wt({"actionpoint:FXTip", "actionpoint:LStowHip", "actionpoint:RGripHand", "actionpoint:RStowHip"}),
             std::string("one-handed weapon"));
    CHECK_EQ(wt({"actionpoint:RStowHip"}), std::string("one-handed weapon"));
    CHECK_EQ(wt({"actionpoint:CStowBack"}), std::string("back item"));
}

CM_TEST(name_guess, weapon_trait_prefixes_side_letters_and_case) {
    // No prefix, "bone:", and "actionpoint<digits>:" (retail greatsword 3584469).
    CHECK_EQ(wt({"RStowBack"}), std::string("two-handed weapon"));
    CHECK_EQ(wt({"bone:LStowHip"}), std::string("one-handed weapon"));
    CHECK_EQ(wt({"actionpoint1:RStowBack"}), std::string("two-handed weapon"));
    CHECK_EQ(wt({"actionpoint12:ShieldGrip"}), std::string("shield"));
    // The weapon stows need their L or R side letter (no retail weapon lacks it).
    CHECK_EQ(wt({"actionpoint:StowBack"}), std::string());
    CHECK_EQ(wt({"StowHip"}), std::string());
    CHECK_EQ(wt({"actionpoint:CStowHip"}), std::string());
    // Any letter case.
    CHECK_EQ(wt({"ACTIONPOINT:RSTOWBACK"}), std::string("two-handed weapon"));
    CHECK_EQ(wt({"ActionPoint:shieldgrip"}), std::string("shield"));
    CHECK_EQ(wt({"actionpoint:bowstringtop"}), std::string("bow"));
    CHECK_EQ(wt({"Bone:lStowHip"}), std::string("one-handed weapon"));
    // Only one side letter, and only l, r or c.
    CHECK_EQ(wt({"actionpoint:LRStowBack"}), std::string());
    CHECK_EQ(wt({"actionpoint:XStowHip"}), std::string());
    // A prefix is stripped once, from the start only.
    CHECK_EQ(wt({"actionpoint:actionpoint:RStowBack"}), std::string());
    CHECK_EQ(wt({"actionpoint:RStowBack02"}), std::string());
    CHECK_EQ(wt({"actionpointRStowBack"}), std::string());
}

// The brief's order: shield, bow, two-handed, one-handed, back item.
CM_TEST(name_guess, weapon_trait_priority) {
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:ShieldGrip", "actionpoint:BowStringMid"}),
             std::string("shield"));
    CHECK_EQ(wt({"actionpoint:RStowBack", "actionpoint:BowStringMid", "actionpoint:RStowHip"}), std::string("bow"));
    // Two retail rifles and a warhorn carry both stows: two-handed wins.
    CHECK_EQ(wt({"actionpoint:RStowHip", "actionpoint:RStowBack", "actionpoint:LStowHip"}),
             std::string("two-handed weapon"));
    // Input order does not matter.
    CHECK_EQ(wt({"actionpoint:RStowHip", "actionpoint:ShieldGrip"}), std::string());
    CHECK_EQ(wt({"actionpoint:BowStringTop", "actionpoint:RStowHip"}), std::string("bow"));
    // CStowBack beside any other weapon point is that point's: back item comes last.
    CHECK_EQ(wt({"actionpoint:RStowBack", "actionpoint:CStowBack"}), std::string("two-handed weapon"));
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:LStowHip"}), std::string("one-handed weapon"));
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:BowStringMid"}), std::string("bow"));
}

// Back items carry CStowBack and no other weapon point (all 12 the manifest names).
CM_TEST(name_guess, weapon_trait_back_item) {
    CHECK_EQ(wt({"actionpoint:CStowBack"}), std::string("back item"));
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:FXTip"}), std::string("back item"));
    CHECK_EQ(wt({"bone:Root", "bone:Cape01", "actionpoint:CStowBack"}), std::string("back item"));
    CHECK_EQ(wt({"CSTOWBACK"}), std::string("back item"));
    CHECK_EQ(wt({"bone:cStowBack"}), std::string("back item"));
    // Not beside a holster point, nor as a shield's or a bundle's.
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:CHolsterBack"}), std::string());
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:ShieldGrip"}), std::string("shield"));
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:ShieldGrip", "actionpoint:RStowHip"}), std::string());
    // The centre hip is not the centre back, nor a weapon stow.
    CHECK_EQ(wt({"actionpoint:CStowHip"}), std::string());
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:CStowHip"}), std::string("back item"));
    // A shield stays a shield beside a stow without an L or R side letter: only an
    // L/R stow makes a bundle.
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:ShieldGrip", "actionpoint:StowBack"}), std::string("shield"));
    CHECK_EQ(wt({"actionpoint:ShieldGrip", "actionpoint:StowHip"}), std::string("shield"));
    CHECK_EQ(wt({"actionpoint:ShieldGrip", "actionpoint:CStowHip"}), std::string("shield"));
}

// What the data showed is not a weapon or back item.
CM_TEST(name_guess, weapon_trait_not_from_bodies_or_bundles) {
    // A race or creature skeleton: holster points, where weapons go.
    CHECK_EQ(wt({"bone:Pelvis", "actionpoint:CHolsterBack", "actionpoint:LHolsterBack", "actionpoint:LHolsterHip",
                 "actionpoint:RHolsterBack", "actionpoint:RHolsterHip", "actionpoint:RightHand"}),
             std::string());
    CHECK_EQ(wt({"actionpoint:RHolsterBack"}), std::string());
    CHECK_EQ(wt({"actionpoint:LHolsterHip"}), std::string());
    // ... whatever else it carries.
    CHECK_EQ(wt({"actionpoint:RHolsterHip", "actionpoint:RStowBack", "actionpoint:ShieldGrip"}), std::string());
    // A bundle: ShieldGrip beside every L/R stow point.
    CHECK_EQ(wt({"actionpoint:CStowBack", "actionpoint:LGripHand", "actionpoint:LStowBack", "actionpoint:LStowHip",
                 "actionpoint:RGripHand", "actionpoint:RStowBack", "actionpoint:RStowHip", "actionpoint:ShieldGrip"}),
             std::string());
    CHECK_EQ(wt({"actionpoint:ShieldGrip", "actionpoint:LStowBack"}), std::string());
}

CM_TEST(name_guess, weapon_trait_unrelated_lists) {
    CHECK_EQ(wt({}), std::string());
    CHECK_EQ(wt({""}), std::string());
    CHECK_EQ(wt({"bone:root", "bone:COG", "bone:Spine01", "bone:Breasts"}), std::string());
    CHECK_EQ(wt({"actionpoint:FXTip", "actionpoint:RGripHand", "actionpoint:Socket01"}), std::string());
    // Names that only look alike.
    CHECK_EQ(wt({"StowedA", "GloOrbStowed", "pastedStowed", "SongStowA", "HarpStrings01", "String05"}),
             std::string());
    CHECK_EQ(wt({"actionpoint:", "bone:", "actionpoint1:", "c", "r"}), std::string());
}

CM_TEST(name_guess, shape_names_a_weapon_from_its_attach_points) {
    NameClues c = shaped(4, 8, 40, 9);
    c.shape.weapon_trait = "one-handed weapon";
    NameGuess g = guess_model_name(c);
    CHECK(g.source == GuessSource::Shape);
    CHECK_EQ(g.text, std::string("one-handed weapon"));
    CHECK(g.reason.find("attach points of its own skeleton (4 bones) show a one-handed weapon") != std::string::npos);
    CHECK(g.reason.find("about 8 x 40 x 9 units") != std::string::npos);
    // Above the rigged-model bone count too: a weapon with animated parts.
    c = shaped(26, 30, 90, 20);
    c.shape.weapon_trait = "two-handed weapon";
    CHECK_EQ(guess_model_name(c).text, std::string("two-handed weapon"));
    // A label still comes first, with the trait beside it.
    c.material_names = {"BalloonCrate"};
    CHECK_EQ(guess_model_name(c).text, std::string("Balloon Crate (two-handed weapon)"));
    // A back item.
    c = shaped(3, 40, 10, 60);
    c.shape.weapon_trait = "back item";
    g = guess_model_name(c);
    CHECK(g.source == GuessSource::Shape);
    CHECK_EQ(g.text, std::string("back item"));
    CHECK(g.reason.find("show a back item") != std::string::npos);
    // A worn piece's skeleton is its rig's: the trait is only read from a skeleton of its own.
    c = shaped(0, 30, 39, 30);
    c.shape.external_rig = 15212;
    c.shape.weapon_trait = "shield";
    CHECK_EQ(guess_model_name(c).text, std::string("worn piece"));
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

// The weapon trait beside a label, sibling or map guess, which outrank the shape.
CM_TEST(name_guess, weapon_trait_beside_labels_siblings_and_maps) {
    using castlemist::extract::guess_with_index_clues;
    NameClues c = shaped(4, 8, 90, 9);
    c.shape.weapon_trait = "two-handed weapon";
    c.mesh_names = {"actionpoint"};  // a poor label still outranks the shape
    NameGuess g = guess_model_name(c);
    CHECK(g.source == GuessSource::ArtistLabel);
    CHECK_EQ(g.text, std::string("actionpoint (two-handed weapon)"));
    CHECK_EQ(g.reason, std::string("mesh name 'actionpoint'; the attach points of its own skeleton show a "
                                   "two-handed weapon"));
    CHECK_EQ(g.weapon_trait, std::string("two-handed weapon"));
    c.mesh_names = {"greatswordblade"};
    CHECK_EQ(guess_model_name(c).text, std::string("greatswordblade (two-handed weapon)"));
    // Beside a sibling and a map.
    NameClues s = shaped(4, 8, 90, 9);
    s.shape.weapon_trait = "bow";
    s.siblings = {sib("Astralaria", "Skin", 10, {2})};
    CHECK_EQ(guess_model_name(s).text, std::string("like: Astralaria (bow)"));
    CHECK(guess_model_name(s).reason.find("; the attach points of its own skeleton show a bow") != std::string::npos);
    s.siblings.clear();
    s.maps = {map_of("Lion's Arch", true, 1, 50, 900)};
    CHECK_EQ(guess_model_name(s).text, std::string("prop from Lion's Arch (bow)"));
    // Beside a label with a sibling: last.
    s.mesh_names = {"string"};
    s.siblings = {sib("Astralaria", "Skin", 10, {9})};
    g = guess_model_name(s);
    CHECK(g.source == GuessSource::LabelAndSibling);
    CHECK_EQ(g.text, std::string("string (like: Astralaria) (bow)"));
    // Not when the text holds the trait's key word, in any case (see the table for which forms);
    // the reason still names the trait.
    s = shaped(4, 8, 90, 9);
    s.shape.weapon_trait = "bow";
    s.mesh_names = {"longbow"};
    g = guess_model_name(s);
    CHECK_EQ(g.text, std::string("longbow"));
    CHECK(g.reason.find("show a bow") != std::string::npos);
    s.mesh_names.clear();
    s.siblings = {sib("Verdant Bow", "Skin", 10, {2})};
    CHECK_EQ(guess_model_name(s).text, std::string("like: Verdant Bow"));
    for (const auto& [trait, label, shown] : std::vector<std::tuple<std::string, std::string, std::string>>{
             {"shield", "ShieldRim", "Shield Rim"},
             {"shield", "Rim", "Rim (shield)"},
             {"two-handed weapon", "TwoHanded", "Two Handed"},
             {"two-handed weapon", "twohandedsword", "twohandedsword"},
             {"one-handed weapon", "onehandedaxe", "onehandedaxe"},
             {"one-handed weapon", "axehead", "axehead (one-handed weapon)"},
             {"back item", "BackpackStrap", "Backpack Strap"},
             {"back item", "Wings", "Wings (back item)"},
             // Short key words only as whole words or listed compounds.
             {"bow", "rainbow", "rainbow (bow)"},
             {"bow", "shortbows", "shortbows"},
             {"back item", "background", "background (back item)"},
             {"back item", "Back Plate", "Back Plate"},
             // Shield: the word, its plural, and the compounds retail mesh labels hold
             // with a generic word after it; "shieldebonva" (398081) names an owner.
             {"shield", "Shields", "Shields"},
             {"shield", "shieldmesh", "shieldmesh"},
             {"shield", "shieldweapon", "shieldweapon"},
             {"shield", "shieldless", "shieldless (shield)"},
             {"shield", "shielding", "shielding (shield)"},
             {"shield", "shielded", "shielded (shield)"},
             {"shield", "shieldebonva", "shieldebonva (shield)"},
             {"shield", "Shieldless Wanderer", "Shieldless Wanderer (shield)"}}) {
        NameClues k = shaped(4, 8, 90, 9);
        k.shape.weapon_trait = trait;
        (label.front() >= 'a' ? k.mesh_names : k.material_names) = {label};
        CHECK_EQ(guess_model_name(k).text, shown);
    }
    // A sibling ranked in later (a pending guess) follows the same words.
    for (const auto& [name, shown] : std::vector<std::pair<std::string, std::string>>{
             {"Shieldless", "like: Shieldless (shield)"},
             {"Shielding Ward", "like: Shielding Ward (shield)"},
             {"Shielded", "like: Shielded (shield)"},
             {"Moon Shield", "like: Moon Shield"},
             {"Shields of Ash", "like: Shields of Ash"}}) {
        NameClues k = shaped(4, 8, 90, 9);
        k.shape.weapon_trait = "shield";
        const NameGuess file = guess_model_name(k);
        CHECK_EQ(file.text, std::string("shield"));
        const std::vector<castlemist::extract::GuessSibling> later = {sib(name.c_str(), "Skin", 10, {2})};
        CHECK_EQ(castlemist::extract::guess_with_index_clues(file, later, {}).text, shown);
        k.siblings = later;
        CHECK_EQ(guess_model_name(k).text, shown);
    }
    // Only a trait of the model's own skeleton: a worn piece's would be its rig's.
    c = shaped(0, 30, 39, 30);
    c.shape.external_rig = 15212;
    c.shape.weapon_trait = "shield";
    c.mesh_names = {"greatswordblade"};
    CHECK_EQ(guess_model_name(c).text, std::string("greatswordblade"));
    // The rig trait never stands beside a label.
    c.shape.weapon_trait.clear();
    c.shape.rig_trait = "female body";
    CHECK_EQ(guess_model_name(c).text, std::string("greatswordblade"));
    // No guess stays none.
    NameClues none;
    none.shape.weapon_trait = "bow";
    none.shape.inline_bones = 3;
    CHECK(guess_model_name(none).empty());

    // The index's clues rank around the file's guess and put the trait beside the
    // result, as guessing with every clue at once does.
    NameClues label = shaped(4, 8, 90, 9);
    label.shape.weapon_trait = "two-handed weapon";
    label.mesh_names = {"replace"};
    NameClues shape = shaped(4, 8, 90, 9);
    shape.shape.weapon_trait = "two-handed weapon";
    const std::vector<castlemist::extract::GuessSibling> sibs = {sib("Boat Skin", "Skin", 77, {2}, 5)};
    const std::vector<castlemist::extract::GuessSibling> weak = {sib("Boat Skin", "Skin", 77, {9}, 5)};
    const std::vector<castlemist::extract::GuessSibling> bow = {sib("Sunrise Greatbow", "Skin", 78, {2}, 6)};
    const std::vector<castlemist::extract::GuessMap> maps = {map_of("Lion's Arch", true, 1, 50, 900)};
    CHECK_EQ(guess_with_index_clues(guess_model_name(label), sibs, maps).text,
             std::string("replace (like: Boat Skin) (two-handed weapon)"));
    CHECK_EQ(guess_with_index_clues(guess_model_name(shape), sibs, maps).text,
             std::string("like: Boat Skin (two-handed weapon)"));
    CHECK_EQ(guess_with_index_clues(guess_model_name(shape), {}, maps).text,
             std::string("prop from Lion's Arch (two-handed weapon)"));
    CHECK_EQ(guess_with_index_clues(guess_model_name(shape), {}, {}).text, std::string("two-handed weapon"));
    for (const NameClues* base : {&label, &shape})
        for (const auto* sv : {&sibs, &weak, &bow})
            for (bool with_maps : {false, true}) {
                NameClues all = *base;
                all.siblings = *sv;
                if (with_maps) all.maps = maps;
                const NameGuess file = guess_model_name(*base);
                const NameGuess got = guess_with_index_clues(file, all.siblings, all.maps);
                CHECK_EQ(got.text, guess_model_name(all).text);
                CHECK_EQ(got.reason, guess_model_name(all).reason);
                CHECK(got.source == guess_model_name(all).source);
                // Twice over (a pending guess is ranked again) and with its reason cleared.
                CHECK_EQ(guess_with_index_clues(got, all.siblings, all.maps).text, got.text);
                NameGuess cleared = file;
                cleared.reason.clear();
                CHECK_EQ(guess_with_index_clues(cleared, all.siblings, all.maps).text, got.text);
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
