/// @file
/// @brief The game's 45 look numbers, face codes (format/saved_look.h) and what a homestead stand
///        holds (format/stand_payload.h). Every code and payload here is made up.

#include "test_framework.h"

#include "castlemist/format/saved_look.h"
#include "castlemist/format/stand_payload.h"

#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::look;

namespace {

SavedLook made_up(uint8_t race = 2, uint8_t sex = 1) {
    SavedLook s;
    for (size_t i = 0; i < s.bytes.size(); ++i) s.bytes[i] = static_cast<uint8_t>(i * 5 + 3);
    s.bytes[look_byte::kRace] = race;
    s.bytes[look_byte::kSex] = sex;
    return s;
}

std::string base64(const std::vector<uint8_t>& b) {
    static const char* k = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    for (size_t i = 0; i < b.size(); i += 3) {
        const uint32_t v = uint32_t(b[i]) << 16 | (i + 1 < b.size() ? uint32_t(b[i + 1]) << 8 : 0) | (i + 2 < b.size() ? b[i + 2] : 0);
        s += k[v >> 18];
        s += k[v >> 12 & 63];
        s += i + 1 < b.size() ? k[v >> 6 & 63] : '=';
        s += i + 2 < b.size() ? k[v & 63] : '=';
    }
    return s;
}

std::string figure(const SavedLook& look, const std::string& pose, size_t skin_bytes = 28, size_t dye_bytes = 56) {
    std::vector<uint8_t> skins(skin_bytes), dyes(dye_bytes);
    for (size_t i = 0; i < skins.size(); i += 4) skins[i] = static_cast<uint8_t>(i / 4 + 1);
    if (skins.size() > 5) skins[5] = 1;   // the second skin: 2 + 256
    for (size_t i = 0; i < dyes.size(); i += 2) dyes[i] = static_cast<uint8_t>(i / 2);
    return base64({look.bytes.begin(), look.bytes.end()}) + ";" + base64(skins) + ";" + base64(dyes) + ";" + pose;
}

} // namespace

CM_TEST(saved_look, a_face_code_keeps_all_45_numbers) {
    for (uint8_t race = 0; race < 5; ++race)
        for (uint8_t sex = 0; sex < 2; ++sex) {
            const SavedLook was = made_up(race, sex);
            const std::string code = face_code(was);
            CHECK_EQ(code.size(), kFaceCodeLetters);
            CHECK(code.starts_with("CFP1-"));
            SavedLook now;
            std::string why;
            CHECK(read_face_code(code, now, why));
            CHECK(now == was);
        }
}

CM_TEST(saved_look, a_code_is_found_in_a_text_with_line_ends) {
    const SavedLook was = made_up();
    std::string code = face_code(was);
    code.insert(60, "\r\n  ");
    SavedLook now;
    std::string why;
    CHECK(read_face_code("My face:\r\n" + code + "\r\nbye", now, why));
    CHECK(now == was);
}

CM_TEST(saved_look, broken_codes_are_refused_and_change_nothing) {
    const std::string good = face_code(made_up());
    SavedLook now = made_up(4, 0);
    const SavedLook before = now;
    std::vector<std::string> bad = {"", "CFP1-", "hello", good.substr(0, 112), "CFP2-" + good.substr(5), "CFP1-" + std::string(108, 'A'),
                                    std::string("CFP1-\0", 6) + good.substr(5), "CFP1-" + std::string(108, '='), std::string(100000, 'C')};
    for (size_t at = 5; at < good.size(); at += 9) {   // one letter wrong
        std::string s = good;
        s[at] = s[at] == 'A' ? 'B' : 'A';
        bad.push_back(s);
    }
    for (const std::string& s : bad) {
        std::string why;
        CHECK(!read_face_code(s, now, why));
        CHECK(!why.empty() && why.back() == '.');
    }
    CHECK(now == before);
    std::string why;
    CHECK(!read_face_code(face_code(made_up(5, 0)), now, why));   // the checksum is right, the race is not
    CHECK(!read_face_code(face_code(made_up(0, 2)), now, why));
}

CM_TEST(saved_look, race_sex_and_height) {
    CHECK_EQ(made_up(0, 0).race_key(), std::string("AsuraMale"));
    CHECK_EQ(made_up(4, 1).race_key(), std::string("SylvariFemale"));
    CHECK(!made_up(9, 0).usable());
    for (uint8_t r = 0; r < 5; ++r) CHECK_EQ(saved_look_race(made_up(r).race()), int(r));
    CHECK_EQ(saved_look_race("Skritt"), -1);
    SavedLook s = made_up();
    s.bytes[look_byte::kHeight] = 0;
    CHECK(std::fabs(s.height() - 0.9f) < 1e-6f);
    s.bytes[look_byte::kHeight] = 15;
    CHECK(std::fabs(s.height() - 1.1f) < 1e-6f);
    s.bytes[look_byte::kHeight] = 200;
    CHECK(s.height() == 1.0f);
}

CM_TEST(saved_look, every_option_has_a_place_of_its_own) {
    std::set<int> places;
    for (uint32_t o = 0; o < 40; ++o) {
        const int at = look_byte_of_option(o);
        CHECK(at >= 0 && at < int(kSavedLookBytes));
        CHECK(places.insert(at).second);
    }
    CHECK_EQ(look_byte_of_option(40), -1);
    CHECK_EQ(look_byte_of_option(UINT32_MAX), -1);
    // The five no option has: the variants of beard, ears, face and hair, and the race.
    for (int at : {1, 5, 13, 17, 27}) CHECK(!places.count(at));
}

CM_TEST(saved_look, base64_both_alphabets) {
    std::vector<uint8_t> out;
    CHECK(decode_base64("+/-_", out));
    CHECK(out == (std::vector<uint8_t>{0xfb, 0xff, 0xbf}));
    CHECK(decode_base64("QQ==", out) && out == std::vector<uint8_t>{'A'});
    CHECK(decode_base64("QQ", out) && out == std::vector<uint8_t>{'A'});
    CHECK(decode_base64("", out) && out.empty());
    for (const char* bad : {"Q", "Q===", "QQ=", "Q Q=", "QQ==QQ==", "\xff\xfe"}) CHECK(!decode_base64(bad, out));
}

CM_TEST(stand_payload, a_figure) {
    const SavedLook look = made_up(3, 0);
    const StandPayload p = read_stand_payload(2, 1, "\n  " + figure(look, "statuecheer") + "  \n");
    CHECK(p.kind == StandKind::Armor);
    CHECK(p.shows());
    CHECK(p.look == look);
    CHECK_EQ(p.skins[0], 1u);
    CHECK_EQ(p.skins[1], 258u);
    CHECK_EQ(p.skins[6], 7u);
    CHECK_EQ(int(p.dyes[0][3]), 3);
    CHECK_EQ(int(p.dyes[6][0]), 24);
    CHECK_EQ(p.pose, std::string("statuecheer"));
    CHECK_EQ(std::string(stand_pose(p.pose).clip), std::string("StatueCheer"));
}

CM_TEST(stand_payload, poses) {
    CHECK_EQ(std::string(stand_pose("").clip), std::string("StatueSalute"));   // the game's first
    CHECK(stand_pose("").known);
    CHECK(!stand_pose("dance").known);
    CHECK_EQ(std::string(stand_pose("dance").clip), std::string("StatueSalute"));
    CHECK(stand_pose("statueattack").at[1] == -5);
    const StandPayload none = read_stand_payload(2, 1, figure(made_up(), ""));
    CHECK(none.kind == StandKind::Armor && none.pose.empty());
    CHECK(read_stand_payload(2, 1, figure(made_up(), "No Such Pose!")).pose.empty());   // no name of the game's
}

CM_TEST(stand_payload, a_weapon_and_a_sign) {
    const StandPayload w = read_stand_payload(3, 1, " 1234 ");
    CHECK(w.kind == StandKind::Weapon && w.weapon == 1234u && w.shows());
    CHECK(!read_stand_payload(3, 1, "0").shows());
    CHECK(read_stand_payload(1, 1, "Hello; world").kind == StandKind::Text);
    CHECK(read_stand_payload(1, 9, "Hello").kind == StandKind::Text);
    CHECK(read_stand_payload(0, 0, "").kind == StandKind::None);
    CHECK(read_stand_payload(2, 1, "").kind == StandKind::None);
}

CM_TEST(stand_payload, what_does_not_read_is_an_empty_stand) {
    const std::string good = figure(made_up(), "statuerelax");
    std::vector<std::string> bad = {"x", ";", ";;;", ";;;;", good + ";more", "statuerelax", figure(made_up(7, 0), ""), figure(made_up(0, 9), ""),
                                    figure(made_up(), "", 24), figure(made_up(), "", 32), figure(made_up(), "", 28, 54), figure(made_up(), "", 0, 0),
                                    std::string(1 << 20, 'A'), std::string(5000, ';'), std::string("\0\0;\0;\0", 6)};
    for (size_t n = 0; n < good.find_last_of(';'); n += 7) bad.push_back(good.substr(0, n));
    for (const std::string& s : bad) {
        const StandPayload p = read_stand_payload(2, 1, s);
        CHECK(!p.shows());
        CHECK(s.empty() || (p.kind == StandKind::Unknown && !p.problem.empty()));
    }
    for (const char* s : {"-1", "12a", "99999999999", "1.5", "0x10", "1 2"}) CHECK(read_stand_payload(3, 1, s).kind == StandKind::Unknown);
    CHECK(read_stand_payload(2, 2, good).kind == StandKind::Unknown);   // a later version
    CHECK(read_stand_payload(4, 1, "5").kind == StandKind::Unknown);    // a kind of its own
    CHECK(read_stand_payload(-3, 1, "5").kind == StandKind::Unknown);
}
