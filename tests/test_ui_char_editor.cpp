/// @file
/// @brief The Character Creation editor's slot sources (ui/char_editor_source.h):
///        strict paste of numbers and chat links, and resolving a model file,
///        skin, item or link to the models that fill a slot.
///
/// The skin-link vectors are upstream castlemist's (5028893,
/// tests/test_ui_layout.cpp, Ridwan Hidayatullah, MIT).

#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "castlemist/format/content_map.h"
#include "castlemist/ui/char_creator.h"
#include "castlemist/ui/char_editor.h"
#include "castlemist/ui/char_editor_source.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ce = castlemist::ui::char_editor;
using ce::Pasted;
using ce::Slot;
using ce::SourceKind;

CM_TEST(char_editor, paste_accepts_exact_skin_links) {
    const std::vector<std::pair<std::string, uint32_t>> good = {
        {"[&CmgqAAA=]", 10856}, {"[&CqErAAA=]", 11169}, {"[&ChcbAAA=]", 6935},
        {"[&CoslAAA=]", 9611},  {"  [&CogZAAA=]\xC2\xA0", 6536}, {"CmgqAAA", 10856}, {"&CmgqAAA=", 10856}};
    for (const auto& [text, id] : good) {
        const Pasted p = ce::parse_pasted(text);
        CHECK(p.kind == Pasted::Kind::SkinLink);
        CHECK_EQ(p.id, id);
    }
}

CM_TEST(char_editor, paste_numbers_are_strict) {
    Pasted p = ce::parse_pasted(" 2596928 ");
    CHECK(p.kind == Pasted::Kind::Number);
    CHECK_EQ(p.id, 2596928u);
    CHECK_EQ(ce::parse_pasted("4294967295").id, 4294967295u);
    for (const char* bad : {"0", "4294967296", "12abc", "-1", "", "   ", "1 2"}) CHECK_FALSE(ce::parse_pasted(bad).ok());
}

CM_TEST(char_editor, paste_rejects_inexact_links) {
    for (const char* bad : {"[&CmgqAAA=", "[&CmgqAA==]", "[&CmgqAAE=]", "[&BmgqAAA=]", "[&CmgqAAA=][&CoslAAA=]",
                            "[&CAAAAAA=]", "[&Cm gqAAA=]", "[&CmgqAAA===]", "[&CmgqAAB=]", "[&BgEAAAA=]"}) {
        const Pasted p = ce::parse_pasted(bad);
        CHECK_FALSE(p.ok());
        CHECK_EQ(p.id, 0u);
        CHECK(!p.error.empty());
    }
}

// Item links: the encoder's own (quantity 1, no flags), one with a skin override, and
// ones whose length or flags do not agree.
CM_TEST(char_editor, paste_checks_item_links_against_their_flags) {
    const std::string plain = castlemist::chat::encode_id(0x02, 46762);
    Pasted p = ce::parse_pasted(plain);
    CHECK(p.kind == Pasted::Kind::ItemLink);
    CHECK_EQ(p.id, 46762u);
    CHECK_EQ(p.item_skin, 0u);
    // 02 01 | AA B6 00 | 80 | 68 2A 00 00 : item 46762 with skin 10856.
    p = ce::parse_pasted("[&AgGqtgCAaCoAAA==]");
    CHECK(p.kind == Pasted::Kind::ItemLink);
    CHECK_EQ(p.id, 46762u);
    CHECK_EQ(p.item_skin, 10856u);
    CHECK_FALSE(ce::parse_pasted("[&AgGqtgCAaCo=]").ok());  // flag 0x80 but the skin id is cut short
    CHECK_FALSE(ce::parse_pasted("[&AgGqtgAAaCoAAA==]").ok());  // four bytes no flag announced
    CHECK(ce::parse_pasted("[&AgGqtgAB]").ok());            // a key's flag without the key: the item has no such text
    CHECK_FALSE(ce::parse_pasted("[&AgGqtgABAAAA]").ok());  // a key that is cut short
    CHECK_FALSE(ce::parse_pasted("[&AgCqtgAA]").ok());      // quantity 0
    const std::string outfit = castlemist::chat::encode_id(0x0B, 12);
    p = ce::parse_pasted(outfit);
    CHECK(p.kind == Pasted::Kind::OutfitLink);
    CHECK_EQ(p.id, 12u);
}

namespace {

/// A tiny content map and Composite race: skin 10 is a coat token 0xC0A7 the race has
/// (models 500 and its overlap 501); skin 20 is a weapon whose model is 700 (asset 800
/// is its icon, not a model); skin 30 has a token the race lacks and no model; item 1
/// grants skin 30 then skin 10; item 2 grants nothing.
ce::Lookups fake() {
    ce::Lookups lk;
    lk.assets = [](uint32_t type, uint32_t id) -> std::vector<uint32_t> {
        if (type == castlemist::cmap::CONTENT_TYPE_SKIN && id == 20) return {800, 700};
        return {};
    };
    lk.item_appearances = [](uint32_t item) -> std::vector<std::pair<uint32_t, uint32_t>> {
        if (item == 1) return {{castlemist::cmap::CONTENT_TYPE_SKIN, 30}, {castlemist::cmap::CONTENT_TYPE_SKIN, 10}};
        if (item == 3) return {{castlemist::cmap::CONTENT_TYPE_OUTFIT, 12}};
        return {};
    };
    lk.skin_token = [](uint32_t skin) -> uint64_t { return skin == 10 ? 0xC0A7 : skin == 30 ? 0xDEAD : 0; };
    lk.race_models = [](uint64_t token, Slot slot) -> std::vector<uint32_t> {
        // Slot::Outfit asks for the piece whatever its slot.
        if (token == 0xC0A7 && (slot == Slot::Chest || slot == Slot::Outfit)) return {500, 501, 500};
        return {};
    };
    lk.outfit_models = [](uint32_t id) { return id == 12 ? std::vector<uint32_t>{900, 901} : std::vector<uint32_t>{}; };
    lk.is_model = [](uint32_t f) { return f != 800 && f != 4242; };
    return lk;
}

} // namespace

CM_TEST(char_editor, resolves_each_source_kind) {
    const ce::Lookups lk = fake();
    ce::Resolution r = ce::resolve_source(Slot::Chest, SourceKind::Skin, "10", lk);
    CHECK_EQ(r.models.size(), 2u);  // deduplicated, first-seen order
    CHECK_EQ(r.models[0], 500u);
    CHECK_EQ(r.models[1], 501u);
    CHECK_EQ(r.appearance, 10u);
    r = ce::resolve_source(Slot::MainHand, SourceKind::Skin, "20", lk);
    CHECK_EQ(r.models.size(), 1u);
    CHECK_EQ(r.models[0], 700u);  // the icon is not a model
    r = ce::resolve_source(Slot::Chest, SourceKind::Item, "1", lk);  // skin 30 has nothing, skin 10 does
    CHECK(r.ok());
    CHECK_EQ(r.appearance, 10u);
    CHECK_FALSE(ce::resolve_source(Slot::Chest, SourceKind::Item, "2", lk).ok());
    r = ce::resolve_source(Slot::MainHand, SourceKind::ModelFile, "2596928", lk);
    CHECK_EQ(r.models.size(), 1u);
    CHECK_FALSE(ce::resolve_source(Slot::MainHand, SourceKind::ModelFile, "4242", lk).ok());  // not a model
    // A Composite skin is worn only as the race's own piece, never as its raw model.
    r = ce::resolve_source(Slot::Legs, SourceKind::Skin, "10", lk);
    CHECK_FALSE(r.ok());
    CHECK(r.note.find("another slot") != std::string::npos);
    r = ce::resolve_source(Slot::Chest, SourceKind::Skin, "30", lk);
    CHECK_FALSE(r.ok());
    CHECK(r.note.find("no piece for this race") != std::string::npos);
}

CM_TEST(char_editor, links_resolve_whatever_the_chosen_kind) {
    const ce::Lookups lk = fake();
    const std::string skin10 = castlemist::chat::encode_id(0x0A, 10);
    ce::Resolution r = ce::resolve_source(Slot::Chest, SourceKind::ModelFile, skin10, lk);
    CHECK(r.ok());
    CHECK_EQ(r.models[0], 500u);
    r = ce::resolve_source(Slot::Chest, SourceKind::ChatLink, castlemist::chat::encode_id(0x02, 1), lk);
    CHECK(r.ok());
    CHECK_EQ(r.appearance, 10u);
    r = ce::resolve_source(Slot::Outfit, SourceKind::ChatLink, castlemist::chat::encode_id(0x0B, 12), lk);
    CHECK_EQ(r.models.size(), 2u);
    CHECK(r.outfit);
    CHECK_EQ(r.appearance, 12u);
    // By number, and through the item that gives it; in its own slot only, which it says.
    CHECK(ce::resolve_source(Slot::Outfit, SourceKind::Outfit, "12", lk).ok());
    CHECK(ce::resolve_source(Slot::Outfit, SourceKind::Item, "3", lk).outfit);
    CHECK_FALSE(ce::resolve_source(Slot::Outfit, SourceKind::Outfit, "13", lk).ok());
    for (const ce::Resolution& no : {ce::resolve_source(Slot::Chest, SourceKind::ChatLink, castlemist::chat::encode_id(0x0B, 12), lk),
                                     ce::resolve_source(Slot::Chest, SourceKind::Item, "3", lk)}) {
        CHECK_FALSE(no.ok());
        CHECK(no.note.find("the Outfit slot") != std::string::npos);
    }
    CHECK_FALSE(ce::resolve_source(Slot::Chest, SourceKind::ChatLink, "10", lk).ok());  // a number is not a link
    r = ce::resolve_source(Slot::Chest, SourceKind::ChatLink, "[&CmgqAA==]", lk);
    CHECK_FALSE(r.ok());
    CHECK(r.note.rfind("rejected", 0) == 0);
}

CM_TEST(char_editor, steps_through_candidates) {
    const std::vector<uint32_t> c = {5, 9, 7};
    CHECK_EQ(ce::step_candidate(c, 5, 1), 9u);
    CHECK_EQ(ce::step_candidate(c, 7, 1), 5u);   // wraps
    CHECK_EQ(ce::step_candidate(c, 5, -1), 7u);  // wraps back
    CHECK_EQ(ce::step_candidate(c, 42, 1), 5u);  // not in the list: first
    CHECK_EQ(ce::step_candidate(c, 42, -1), 7u);
    CHECK_EQ(ce::step_candidate({}, 5, 1), 0u);
}

CM_TEST(char_editor, race_names_read_as_words) {
    CHECK_EQ(ce::race_label("HumanMale"), std::string("Human Male"));
    CHECK_EQ(ce::race_label("Asura"), std::string("Asura"));
    CHECK_EQ(ce::race_label(""), std::string());
}

CM_TEST(char_editor, the_frame_slider_counts_from_one_and_a_loop_starts_over) {
    CHECK_EQ(ce::frame_text(0, 191), std::string("Frame 1 of 191, 0.00 s"));
    CHECK_EQ(ce::frame_text(12, 191), std::string("Frame 13 of 191, 0.40 s"));
    CHECK_EQ(ce::frame_text(0, 1), std::string());   // no clip
    CHECK_EQ(ce::loop_time(0.5f, 2.0f), 0.5f);
    CHECK_EQ(ce::loop_time(2.0f, 2.0f), 2.0f);   // the last frame can be held
    CHECK_EQ(ce::loop_time(4.5f, 2.0f), 0.5f);
    CHECK_EQ(ce::loop_time(1.0f, 0.0f), 0.0f);
    CHECK_EQ(ce::loop_time(-1.0f, 2.0f), 0.0f);
}
