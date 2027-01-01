/// @file
/// @brief Tests for the `&[base64]` chat-link decoder.
///
/// Links here are built from their raw payload bytes rather than pasted from a
/// wiki, so the test says exactly which byte drives which field. The variable
/// length item link is the one worth care: its flag byte decides which optional
/// fields follow, so every absent field shifts the offsets of the ones after it.

#include "test_framework.h"

#include "castlemist/format/chat_link.h"

#include <string>
#include <vector>

using namespace castlemist::chat;

namespace {

const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

/// @brief Encode raw payload bytes the way the game does (standard alphabet, padded).
std::string b64(const std::vector<uint8_t>& v) {
    std::string s;
    for (size_t i = 0; i < v.size(); i += 3) {
        uint32_t n = uint32_t(v[i]) << 16;
        if (i + 1 < v.size()) n |= uint32_t(v[i + 1]) << 8;
        if (i + 2 < v.size()) n |= v[i + 2];
        s.push_back(kB64[(n >> 18) & 63]);
        s.push_back(kB64[(n >> 12) & 63]);
        s.push_back(i + 1 < v.size() ? kB64[(n >> 6) & 63] : '=');
        s.push_back(i + 2 < v.size() ? kB64[n & 63] : '=');
    }
    return s;
}

std::string link(const std::vector<uint8_t>& payload) { return "[&" + b64(payload) + "]"; }

/// @brief Find a decoded field by label.
const Field* field(const Decoded& d, const std::string& label) {
    for (const Field& f : d.fields)
        if (f.label == label) return &f;
    return nullptr;
}

} // namespace

CM_TEST(base64, decodes_standard_input) {
    std::vector<uint8_t> v = base64_decode("TWFu");
    CHECK_EQ(v.size(), size_t{3});
    CHECK_EQ(v[0], uint8_t{'M'});
    CHECK_EQ(v[1], uint8_t{'a'});
    CHECK_EQ(v[2], uint8_t{'n'});
}

CM_TEST(base64, tolerates_missing_padding_and_whitespace) {
    CHECK_EQ(base64_decode("TWE=").size(), size_t{2});
    CHECK_EQ(base64_decode("TWE").size(), size_t{2});
    CHECK_EQ(base64_decode("T W\tF u\n").size(), size_t{3});
}

CM_TEST(base64, empty_and_garbage_input_yield_nothing) {
    CHECK(base64_decode("").empty());
    CHECK(base64_decode("!!!!").empty());
}

CM_TEST(chatlink, accepts_all_three_wrapper_forms) {
    std::vector<uint8_t> skill{0x06, 0x2A, 0x00, 0x00};
    for (const std::string& text : {link(skill), "&" + b64(skill), b64(skill)}) {
        Decoded d = decode(text);
        CHECK(d.ok);
        CHECK_EQ(d.primary_id, 42u);
    }
}

CM_TEST(chatlink, reports_an_error_for_empty_or_unparseable_input) {
    Decoded d = decode("");
    CHECK_FALSE(d.ok);
    CHECK_FALSE(d.error.empty());

    Decoded g = decode("[&not-base64!!]");
    CHECK_FALSE(g.ok);
}

CM_TEST(chatlink, decodes_a_coin_link_into_gold_silver_copper) {
    // 0x01 + u32 little-endian copper. 12,345,678 c = 1234 g 56 s 78 c.
    std::vector<uint8_t> p{0x01, 0x4E, 0x61, 0xBC, 0x00};
    Decoded d = decode(link(p));
    CHECK(d.ok);
    CHECK_EQ(d.type, std::string("Coin"));
    const Field* gold = field(d, "Gold");
    CHECK(gold != nullptr);
    CHECK_EQ(gold->value, uint64_t{1234});
    CHECK_EQ(field(d, "Silver")->value, uint64_t{56});
    CHECK_EQ(field(d, "Copper")->value, uint64_t{78});
}

CM_TEST(chatlink, decodes_the_simple_three_byte_id_family) {
    struct Case { uint8_t header; const char* type; const char* label; };
    const Case cases[] = {
        {0x06, "Skill", "Skill id"},
        {0x07, "Trait", "Trait id"},
        {0x09, "Recipe", "Recipe id"},
        {0x0A, "Wardrobe skin", "Skin id"},
        {0x0B, "Outfit", "Outfit id"},
        {0x0E, "Achievement", "Achievement id"},
    };
    for (const Case& c : cases) {
        std::vector<uint8_t> p{c.header, 0x34, 0x12, 0x00}; // id = 0x1234
        Decoded d = decode(link(p));
        CHECK(d.ok);
        CHECK_EQ(d.type, std::string(c.type));
        CHECK_EQ(d.primary_id, 0x1234u);
        CHECK_EQ(d.primary_label, std::string(c.label));
    }
}

CM_TEST(chatlink, decodes_a_plain_item_link) {
    // 0x02, quantity, 3-byte item id, flags = 0 (no optional fields).
    std::vector<uint8_t> p{0x02, 0x19, 0xD3, 0x12, 0x00, 0x00};
    Decoded d = decode(link(p));
    CHECK(d.ok);
    CHECK_EQ(d.type, std::string("Item"));
    CHECK_EQ(field(d, "Quantity")->value, uint64_t{25});
    CHECK_EQ(d.primary_id, 0x12D3u);
    CHECK(field(d, "Skin id") == nullptr);
}

// The flag byte is a presence bitmap, and each absent field shifts every later
// one: reading upgrade 2 at a fixed offset would silently return skin bytes.
CM_TEST(chatlink, item_link_optional_fields_shift_with_the_flag_byte) {
    // flags 0x80 = skin only. Skin id occupies a full 4-byte slot.
    std::vector<uint8_t> skin_only{0x02, 0x01, 0x01, 0x00, 0x00, 0x80,
                                   0xAA, 0x00, 0x00, 0x00};
    Decoded a = decode(link(skin_only));
    CHECK(a.ok);
    CHECK(field(a, "Skin id") != nullptr);
    CHECK_EQ(field(a, "Skin id")->value, uint64_t{0xAA});
    CHECK(field(a, "Upgrade 1 id") == nullptr);

    // flags 0x40 = upgrade 1 only: the same bytes now mean something else.
    std::vector<uint8_t> upg_only{0x02, 0x01, 0x01, 0x00, 0x00, 0x40,
                                  0xAA, 0x00, 0x00, 0x00};
    Decoded b = decode(link(upg_only));
    CHECK(b.ok);
    CHECK(field(b, "Skin id") == nullptr);
    CHECK_EQ(field(b, "Upgrade 1 id")->value, uint64_t{0xAA});

    // Both, in flag order: skin first, then upgrade 1.
    std::vector<uint8_t> both{0x02, 0x01, 0x01, 0x00, 0x00, 0xC0,
                              0xAA, 0x00, 0x00, 0x00,
                              0xBB, 0x00, 0x00, 0x00};
    Decoded c = decode(link(both));
    CHECK(c.ok);
    CHECK_EQ(field(c, "Skin id")->value, uint64_t{0xAA});
    CHECK_EQ(field(c, "Upgrade 1 id")->value, uint64_t{0xBB});
}

CM_TEST(chatlink, truncated_payloads_fail_instead_of_reading_past_the_end) {
    Decoded d = decode(link({0x06, 0x01})); // skill link missing a byte of its id
    CHECK_FALSE(d.ok);
    CHECK_FALSE(d.error.empty());

    Decoded item = decode(link({0x02, 0x01})); // item link missing id and flags
    CHECK_FALSE(item.ok);
}

CM_TEST(chatlink, decodes_a_wvw_objective_link) {
    std::vector<uint8_t> p{0x0C, 0x0A, 0x00, 0x00, 0x00, 0x26, 0x00, 0x00};
    Decoded d = decode(link(p));
    CHECK(d.ok);
    CHECK_EQ(d.primary_id, 10u);
    CHECK_EQ(field(d, "Map id")->value, uint64_t{0x26});
}

CM_TEST(chatlink, unknown_headers_are_reported_not_guessed) {
    Decoded d = decode(link({0x7F, 0x00, 0x00, 0x00}));
    CHECK_FALSE(d.ok);
    CHECK_EQ(d.header, uint8_t{0x7F});
}

CM_TEST(chatlink, encodes_an_item_link_with_quantity_one) {
    // Wiki: Zojja's Claymore base link, item 46762.
    CHECK_EQ(encode_id(0x02, 46762), std::string("[&AgGqtgAA]"));
    Decoded d = decode(encode_id(0x02, 76158));
    CHECK(d.ok);
    CHECK_EQ(d.primary_id, 76158u);
    CHECK_EQ(field(d, "Quantity")->value, uint64_t{1});
}

CM_TEST(chatlink, encodes_single_id_links_that_decode_back) {
    CHECK_EQ(encode_id(0x0A, 1), std::string("[&CgEAAAA=]"));  // wiki: skin 1
    for (uint8_t h : {uint8_t{0x06}, uint8_t{0x0A}, uint8_t{0x0B}, uint8_t{0x0E}}) {
        Decoded d = decode(encode_id(h, 6506));
        CHECK(d.ok);
        CHECK_EQ(d.header, h);
        CHECK_EQ(d.primary_id, 6506u);
    }
}

CM_TEST(chatlink, does_not_encode_links_that_are_not_a_single_id) {
    CHECK(encode_id(0x01, 5).empty());  // coin
    CHECK(encode_id(0x0D, 5).empty());  // build template
    CHECK(encode_id(0x00, 5).empty());
}

CM_TEST(chatlink, report_mentions_the_type_and_the_primary_id) {
    Decoded d = decode(link({0x06, 0x2A, 0x00, 0x00}));
    std::string r = to_report(d);
    CHECK(r.find("Skill") != std::string::npos);
    CHECK(r.find("42") != std::string::npos);
}

// ---- what the game's own readers do (docs/research/gw2-chat-links.md)

CM_TEST(chatlink, a_text_link_holds_its_number_in_coded_units) {
    // The wiki's list calls this one 10007: it counts from 256.
    CHECK_EQ(encode_id(kTextLink, 9751), std::string("[&AxcnAAA=]"));
    const Decoded d = decode("[&AxcnAAA=]");
    CHECK(d.ok);
    CHECK_EQ(d.type, std::string("NPC text"));
    CHECK_EQ(d.primary_id, 9751u);
    CHECK_EQ(decode("[&AyAnAAA=]").primary_id, 9760u);
    // From 0x7f00 on it takes two units, then three.
    constexpr uint32_t two = 0x7f00, three = two * two;
    for (uint32_t id : {0u, 1u, two - 1, two, two + 1, 1234567u, three - 1, three, 0xFFFFFFFFu}) {
        const Decoded big = decode(encode_id(kTextLink, id));
        CHECK(big.ok && big.refused.empty());
        CHECK_EQ(big.primary_id, id);
        CHECK_EQ(big.raw.size(), size_t{id < two ? 5u : id < three ? 7u : 9u});
    }
    CHECK_EQ(link({0x03, 0x01, 0x81, 0x00, 0x01, 0x00, 0x00}), encode_id(kTextLink, two));
}

CM_TEST(chatlink, a_text_link_can_have_a_key_words_and_more_texts) {
    const Decoded k = decode(link(text_payload(40000, ~uint64_t(0))));
    CHECK(k.ok);
    CHECK_EQ(k.primary_id, 40000u);
    CHECK_EQ(k.texts.front().key, ~uint64_t(0));
    CHECK_EQ(k.secret.size(), size_t{1});
    CHECK_EQ(decode(link(text_payload(5, 7))).texts.front().key, uint64_t{7});   // a small key too

    const auto units = [](std::vector<uint16_t> u) {
        std::vector<uint8_t> p{0x03};
        for (uint16_t v : u) p.push_back(uint8_t(v)), p.push_back(uint8_t(v >> 8));
        return p;
    };
    // Text 0x234, then in its places: a number, words, and text 0x100; after it plain words.
    const Decoded d = decode(link(units({0x334, 0x101, 0x105, 0x107, 'H', 'i', 1, 0x10d, 0x200, 1, 3, 'O', 'k', 1, 0})));
    CHECK(d.ok);
    CHECK_EQ(d.texts.size(), size_t{5});
    if (d.texts.size() == 5) {
        CHECK_EQ(d.texts[0].text, 0x234u);
        CHECK_EQ(d.texts[1].number, uint64_t{5});
        CHECK(d.texts[2].words == u"Hi");
        CHECK(d.texts[3].text == 0x100u && d.texts[3].depth == 1);
        CHECK(d.texts[4].words == u"Ok" && d.texts[4].depth == 0);
    }
    // Cut short, without its end, or with units that mean nothing.
    const std::vector<std::vector<uint16_t>> bad{{0x334}, {}, {0}, {0x8101, 0}, {0x34, 0}, {0x334, 0x101, 0}, {0x334, 0x120, 0}, {0x334, 0, 0x334}, {3, 'a', 0}};
    for (const auto& u : bad) CHECK_FALSE(decode(link(units(u))).ok);
}

CM_TEST(chatlink, an_item_link_has_up_to_five_keys) {
    std::vector<uint8_t> p{0x02, 1, 100, 0, 0, 0x9f, 4, 0, 0, 0};
    for (uint8_t i = 0; i < 5; ++i) p.insert(p.end(), 8, uint8_t(i + 1));
    const Decoded d = decode(link(p));
    CHECK(d.ok && d.refused.empty());
    CHECK_EQ(int(d.item_keys), 0x1f);
    CHECK_EQ(d.key_values.size(), size_t{5});
    CHECK_EQ(d.key_values.back(), uint64_t{0x0505050505050505});
    CHECK_EQ(without_keys(d), encode_item({100, 1, 4, 0, 0}));
    // 0x10 is the name, 0x01 the second upgrade's name.
    p = {0x02, 1, 100, 0, 0, 0x11};
    p.insert(p.end(), 16, uint8_t{9});
    CHECK_EQ(int(decode(link(p)).item_keys), 1 << int(ItemText::Name) | 1 << int(ItemText::Upgrade2));
    p.push_back(0);
    CHECK_FALSE(decode(link(p)).refused.empty());
}

CM_TEST(chatlink, ids_take_four_whole_bytes) {
    for (uint8_t h : {kPointLink, kSkillLink, kTraitLink, kRecipeLink, kSkinLink, kOutfitLink, kAchievementLink}) {
        CHECK_EQ(decode(link({h, 1, 2, 3, 4})).primary_id, 0x04030201u);
        CHECK(decode(link({h, 1, 2, 3, 0})).refused.empty());
        CHECK_FALSE(decode(link({h, 1, 2, 3})).refused.empty());         // it reads, but not in the game
        CHECK_FALSE(decode(link({h, 1, 2, 3, 0, 0})).refused.empty());
    }
    const Decoded d = decode("[&DAYAAAAmAAAA]");
    CHECK_EQ(d.primary_id, 6u);
    CHECK_EQ(field(d, "Map id")->value, uint64_t{38});
    CHECK_EQ(encode_objective(6, 38), std::string("[&DAYAAAAmAAAA]"));
    CHECK_EQ(field(decode("[&Af////8=]"), "Total copper")->value, uint64_t{0xFFFFFFFF});
    CHECK_EQ(encode_coin(10203), std::string("[&AdsnAAA=]"));
}

CM_TEST(chatlink, a_channel_a_match_and_a_player) {
    const Decoded guild = decode(link({0x00, 0x11}));
    CHECK(guild.ok && guild.refused.empty());
    CHECK_EQ(guild.type, std::string("Chat channel"));
    CHECK_FALSE(decode(link({0x00, 0x18})).refused.empty());
    CHECK(encode_channel(0x18).empty());

    std::vector<uint8_t> game(17, 0xAB);
    game[0] = 0x05;
    CHECK(decode(link(game)).ok);
    CHECK_EQ(guid_text(decode(link(game)).game), std::string("ABABABAB-ABAB-ABAB-ABAB-ABABABABABAB"));
    game.pop_back();
    CHECK_FALSE(decode(link(game)).ok);

    const Decoded user = decode("[&CAECAwQFBgcICQoLDA0ODxBFAGEAcwB0AGUAcgAAAA==]");
    CHECK(user.ok && user.refused.empty() && user.user.has_value());
    if (user.user) CHECK(user.user->name == u"Easter");
}

CM_TEST(chatlink, a_build_reads_back_whole) {
    BuildLink b;
    b.profession = BuildLink::kRevenant;
    b.specs = {{{3, {1, 2, 3}}, {15, {0, 3, 1}}, {63, {2, 2, 2}}}};
    b.skills = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
    for (uint8_t i = 0; i < 4; ++i) b.own[i] = static_cast<uint8_t>(i + 1);
    for (size_t i = 0; i < 6; ++i) b.set_inactive(i, static_cast<uint16_t>(4000 + i));
    b.weapons = {90, 265};
    b.variants = {70000};
    const Decoded d = decode(encode_build(b));
    CHECK(d.ok && d.refused.empty());
    CHECK(d.build == b);
    CHECK_EQ(d.build->inactive(5), uint16_t{4005});
    // Links from before June 2023 end after the pets and legends.
    std::vector<uint8_t> raw = d.raw;
    raw.resize(1 + 1 + 6 + 20 + 16);
    const Decoded old = decode(wrap_link(raw));
    CHECK(old.ok && old.refused.empty() && old.build->weapons.empty());
    b.weapons.assign(9, 5);
    CHECK(encode_build(b).empty());
}

CM_TEST(chatlink, templates_end_with_what_is_shown) {
    // The wiki's travel template. Its last two bytes, 0x0FFF, say that all twelve are shown.
    const std::string travel =
        "[&EH4AHQAdAPMETQECAAEAAQABAAEAYQA/BrsBpwY5BYEASwBDANwBVQaYAHsBZACFALwChwHcAS4GPQY7BhgDPwaUBlgCmwYlARkAaQYuBl0G5gI/BkoFSgVtBhEDPwZjAmAF9wSaAXgBAQABAAEAjQEYAAEAAQABAP8P]";
    const Decoded d = decode(travel);
    CHECK(d.ok && d.refused.empty() && d.look.has_value());
    if (!d.look) return;
    CHECK_EQ(d.look->slots.size(), size_t{12});
    CHECK_EQ(d.look->shown, uint16_t{0x0FFF});
    CHECK_EQ(d.look->slots[0].skin, uint16_t{126});
    CHECK(d.look->slots[0].dyes == (std::array<uint16_t, 4>{29, 29, 1267, 333}));
    CHECK_EQ(encode_look(*d.look), travel);

    LookLink w;
    w.slots.resize(look_slots(kWardrobeLink).size());
    w.slots[2] = {188, {2, 7, 1, 1}};
    w.shown = 0x7ffb;
    const Decoded back = decode(encode_look(w));
    CHECK(back.look == w);
    CHECK_EQ(back.raw.size(), size_t{1 + 15 * 2 + 8 * 8 + 2});   // dyes for eight of the fifteen
    w.slots.pop_back();
    CHECK(encode_look(w).empty());
}
