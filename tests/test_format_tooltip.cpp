/// @file
/// @brief Tests for the game's tooltips (tooltip.h). Made-up objects and texts only.

#include "castlemist/format/content_schema.h"
#include "castlemist/format/tooltip.h"
#include "castlemist/format/skill_search.h"
#include "test_framework.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <string>

namespace tip = castlemist::tooltip;
namespace cntc = castlemist::cntc;
namespace cmap = castlemist::cmap;

namespace {

constexpr uint32_t kPerFile = 1024;

/// One content pack and the texts of the game, filled place by place.
struct World {
    cntc::Pack pack;
    std::map<uint32_t, std::wstring> texts{
        {0xb986, L"%str1%: %str2%"}, {0x1fb3d, L"%str1%(%num1%x)"}, {0xc034, L"%str1% second[pl:\"seconds\"]"}, {0xc1da, L"%str1%(%str2%s)"},
        {0xc1dc, L"+%num1%"}, {0x115ab, L"%str2% %str1%"}, {0x1424d, L"+%str2%%% %str1%"}, {0x11757, L"-%str2%%% %str1%"},
        {0xb757, L"Power"}, {0xb737, L"Precision"}, {0xb972, L"Toughness"}, {0x22890, L"Combo Field"}, {0x29185, L"Fire"}, {0x36b2c, L"Range"},
        {0xbfff, L"Breaks Stun"}, {0x3eb4f, L"Evade"}, {0xc2e72, L"This skill is unique per game mode."}, {277884, L"Recharge Time"},
        {47839, L"Guardian"}, {48987, L"Elementalist"}, {46743, L"Staff"}, {28096, L"Fire"}, {29380, L"Critical Chance"}, {558245, L"Condition Damage"},
        {48694, L"Weapon Strength: %num1% - %num2%"}, {47342, L"Exotic"}, {48398, L"Required Level: %num1%"}, {23748, L"Greatsword"},
        {46816, L"Defense: %num1%"}, {46946, L"Damage"},
    };
    std::vector<uint32_t> locked;
    uint32_t next_text = 500;

    /// A new object; where it begins.
    uint32_t object(uint32_t type, uint32_t size, uint32_t id = 0) {
        cntc::Object o;
        o.type = type;
        o.begin = pack.objects.empty() ? 0 : pack.objects.back().end;
        o.end = o.begin + size;
        o.data_id = id;
        pack.content.resize(o.end);
        pack.objects.push_back(o);
        put(o.begin + 16, type);
        put(o.begin + 40, id);
        return o.begin;
    }
    cntc::Object& of(uint32_t at) {
        return *std::find_if(pack.objects.begin(), pack.objects.end(), [at](const cntc::Object& o) { return at >= o.begin && at < o.end; });
    }
    void put(uint32_t at, uint32_t v) { std::memcpy(pack.content.data() + at, &v, 4); }
    void real(uint32_t at, float v) { std::memcpy(pack.content.data() + at, &v, 4); }
    void point(uint32_t at, uint32_t to) {
        cntc::Object& o = of(at);
        o.refs.push_back({at - o.begin, 0, to, false});
        std::sort(o.refs.begin(), o.refs.end(), [](const cntc::Ref& a, const cntc::Ref& b) { return a.field < b.field; });
    }
    void list(uint32_t at, uint32_t to, uint32_t count) { point(at, to); put(at + 8, count); }
    void file(uint32_t at, uint32_t id) {
        cntc::Object& o = of(at);
        o.files.emplace_back(at - o.begin, static_cast<uint32_t>(pack.file_refs.size()));
        pack.file_refs.push_back(id);
    }
    uint32_t text(const std::wstring& s) { texts[next_text] = s; return next_text++; }

    void whole(uint32_t at, int v) { put(at, 436); put(at + 8, static_cast<uint32_t>(v)); }
    void factor(uint32_t at, float v) { put(at, 439); real(at + 8, v); }
    void time(uint32_t at, uint32_t ms) { put(at, 446); put(at + 8, ms); }
    void skill_link(uint32_t at, uint32_t to) { put(at, 64); point(at + 8, to); }

    /// The label object of a line.
    uint32_t label(const std::wstring& s, uint32_t order, uint32_t icon) {
        const uint32_t o = object(377, 80);
        put(o + 40, text(s));
        put(o + 56, order);
        put(o + 60, 900 + order);
        file(o + 48, icon);
        return o;
    }

    tip::Tooltips tips() const {
        cmap::TextSource s;
        s.manifest.per_file = kPerFile;
        s.manifest.languages.resize(1);
        const uint32_t last = std::max(next_text, texts.empty() ? 0 : texts.rbegin()->first);
        for (uint32_t i = 0; i <= last / kPerFile; ++i) s.manifest.languages[0].push_back(1 + i);
        s.read = [texts = texts, locked = locked](uint32_t file) {
            std::vector<uint8_t> b{'s', 't', 'r', 's'};
            for (uint32_t i = 0; i < kPerFile; ++i) {
                const uint32_t id = (file - 1) * kPerFile + i;
                const auto it = texts.find(id);
                const std::wstring t = it == texts.end() ? std::wstring() : it->second;
                const size_t len = 6 + t.size() * 2;
                const uint8_t packed = std::find(locked.begin(), locked.end(), id) != locked.end() ? 5 : 16;
                for (uint8_t v : {uint8_t(len), uint8_t(len >> 8), uint8_t(0), uint8_t(0), packed, uint8_t(0)}) b.push_back(v);
                for (wchar_t c : t) b.push_back(uint8_t(c)), b.push_back(uint8_t(c >> 8));
            }
            return b;
        };
        return tip::Tooltips({std::make_shared<const cntc::Pack>(pack)}, 0, std::move(s));
    }

    // Places of a skill object of 2400 bytes: its part at +200, the detail at +800, the tooltip at
    // +900, the lines from +1000 (104 each), the values from +1500.
    static constexpr uint32_t kPart = 200, kDetail = 800, kTip = 900, kLines = 1000, kValues = 1500;
    uint32_t skill(uint32_t id, const std::wstring& name, bool buff = false) {
        const uint32_t o = object(64, 2400, id);
        put(o + 52, text(name));
        put(o + 44, 13);
        put(o + 48, 8);
        put(o + 88, buff ? 1 : 0);
        file(o + 80, 1000 + id);
        point(o + 96, o + kPart);
        list(o + kPart + (buff ? 32 : 168), o + kDetail, 1);
        point(o + kDetail + (buff ? 8 : 0), o + kTip);
        return o;
    }
    uint32_t line(uint32_t skill, uint32_t i, uint32_t kind, uint32_t label) {
        const uint32_t at = skill + kLines + 104 * i, values = skill + kValues + 200 * i;
        put(at + 72, kind);
        point(at + 40, label);
        point(at + 64, values);
        return values;
    }
    void lines(uint32_t skill, uint32_t count) { list(skill + kTip + 32, skill + kLines, count); }
    /// Changes of a buff, 72 bytes each, from +1500.
    void change(uint32_t buff, uint32_t i, uint32_t kind, uint32_t formula, float a, float b, uint32_t mode) {
        const uint32_t at = buff + kValues + 72 * i;
        put(at, kind);
        put(at + 4, formula);
        real(at + 8, a);
        real(at + 12, b);
        put(at + 20, mode);
        if (!i) point(buff + kDetail + 16, buff + kValues);
        put(buff + kDetail + 24, i + 1);
    }
};

/// Fireball: damage, a buff, a line for each game mode, two recharges, one skill bar.
struct Fireball : World {
    uint32_t burning, fireball;
    Fireball() {
        burning = skill(737, L"Burning", true);
        put(burning + kPart + 12, 4);
        change(burning, 0, 0x47, 1, 7.0f, 1.55f, 0);
        texts[171560] = L"Damage";
        fireball = skill(5491, L"Fireball");
        put(fireball + kTip + 52, text(L"Cast a <c=@abilitytype>fireball</c>.<br>It burns."));
        const uint32_t radius = label(L"Radius", 9, 31), damage = label(L"Damage", 1, 32), effect = label(L"Effect", 2, 33);
        uint32_t v = line(fireball, 0, 5, radius);
        factor(v, 180);
        v = line(fireball, 1, 13, damage);
        whole(v, 0);
        factor(v + 48, 1.4f);
        whole(v + 96, 1);
        v = line(fireball, 2, 2, effect);
        whole(v, 2);
        skill_link(v + 48, burning);
        time(v + 96, 1500);
        v = line(fireball, 3, 13, damage);   // only in WvW
        whole(v, 0);
        factor(v + 48, 0.7f);
        whole(v + 96, 1);
        put(fireball + kLines + 104 + 96, 2 | 4);
        put(fireball + kLines + 104 * 3 + 96, 8);
        lines(fireball, 4);
        put(fireball + 44, 2);           // a fire field
        put(fireball + 56, 1u << 26 | 1u << 5);
        real(fireball + kPart + 0xa4, 1200);
        put(fireball + kPart + 0x90, 6000);
        list(fireball + kPart + 0x160, fireball + 2320, 1);
        put(fireball + 2320, 3);
        put(fireball + 2320 + 8, 7500);

        const uint32_t bar = object(65, 400);
        put(bar + 0x40, 2);
        put(bar + 0x44, 12);
        list(bar + 0x30, bar + 120, 1);
        put(bar + 120, 6);
        list(bar + 128, bar + 160, 1);
        point(bar + 160, fireball);
        put(bar + 160 + 0x24, 1);
        list(fireball + 136, fireball + 2360, 1);
        point(fireball + 2360, bar);
    }
};

const tip::Line* row(const tip::Tooltip& t, const std::string& start) {
    for (const tip::Line& l : t.lines)
        if (l.text.starts_with(start)) return &l;
    return nullptr;
}

} // namespace

CM_TEST(tooltip, a_stored_text_is_filled) {
    CHECK_EQ(tip::fill_text("%str1%: %str2%", {"Range", "900"}), std::string("Range: 900"));
    CHECK_EQ(tip::fill_text("%str1% second[pl:\"seconds\"]", {"3"}, true), std::string("3 seconds"));
    CHECK_EQ(tip::fill_text("%str1% second[pl:\"seconds\"]", {"1"}), std::string("1 second"));
    CHECK_EQ(tip::fill_text("[M]Mur[s] de feu[f:\"x\"] +10%%[null]"), std::string("Mur de feu +10%"));
    CHECK_EQ(tip::fill_text("<c=@flavor>A</c><br><br><br>B<ins=emdash>C  D [lbracket]E[rbracket]"), std::string("A\n\nB—C D [E]"));
    CHECK_EQ(tip::fill_text("%str1%(%num1%x)", {"Damage", "3"}), std::string("Damage(3x)"));
    CHECK_EQ(tip::fill_text("You drop %num1% gold"), std::string("You drop … gold"));
    CHECK_EQ(tip::fill_text("50% off, a < b"), std::string("50% off, a < b"));
    CHECK_EQ(tip::fill_text("[plur]%str1% blade[s]", {"2"}), std::string("2 blades"));
}

CM_TEST(tooltip, numbers_are_whole_or_in_quarters) {
    CHECK_EQ(tip::whole_text(1234567.4), std::string("1,234,567"));
    CHECK_EQ(tip::whole_text(-1200, 3), std::string("-1.200"));
    CHECK_EQ(tip::quarter_text(0.75), std::string("¾"));
    CHECK_EQ(tip::quarter_text(1.5), std::string("1½"));
    CHECK_EQ(tip::quarter_text(0.01), std::string("¼"));
    CHECK_EQ(tip::quarter_text(0), std::string("0"));
    CHECK_EQ(tip::quarter_text(-2), std::string("-2"));
}

CM_TEST(tooltip, a_skill_has_its_lines_in_the_games_order) {
    Fireball w;
    tip::Tooltips tips = w.tips();
    const tip::Tooltip t = tips.make(tip::kSkill, 5491);
    CHECK(t.found && !t.buff);
    CHECK_EQ(t.title(), std::string("Fireball"));
    CHECK_EQ(t.text, std::string("Cast a fireball.\nIt burns."));
    CHECK_EQ(t.icon, 6491u);
    std::string all;
    for (const tip::Line& l : t.lines) all += (l.stacks > 1 ? std::to_string(l.stacks) + "x " : "") + l.text + "\n";
    // Damage: a staff's strength (759.5 x 1000) / 2597 x 1.4. Burning: (7 + 1.55 x 80) x 2 stacks x 1.5 s.
    CHECK_EQ(all, std::string("Damage: 409\n2x Burning(1½s): 393 Damage\nRadius: 180\nBreaks Stun\nCombo Field: Fire\nRange: 1,200\n"));
    CHECK(t.lines[0].icon == 32 && t.lines[1].icon == 1737 && t.lines[1].link_id == 737);
    CHECK(t.corner.size() == 1 && t.corner[0].value == "6 seconds" && !t.corner[0].differs);
    CHECK_EQ(t.mode_note, std::string("This skill is unique per game mode."));
    CHECK(t.needs.size() == 3);
    CHECK_EQ(t.needs.size() == 3 ? t.needs[0] + "|" + t.needs[1] + "|" + t.needs[2] : std::string(),
             std::string("Only for: Elementalist|Needs: Staff, Fire|Not under water"));
    CHECK(!tips.make(tip::kSkill, 1).found && !tips.make(66, 5491).found);
    CHECK(tips.ids(tip::kSkill) == std::vector<uint32_t>{5491} && tips.ids(tip::kSkill, true) == std::vector<uint32_t>{737});
}

CM_TEST(tooltip, another_mode_marks_what_differs) {
    Fireball w;
    tip::Tooltips tips = w.tips();
    const tip::Tooltip t = tips.make(tip::kSkill, 5491, {tip::Mode::WvW, {}, {}});
    const tip::Line* damage = row(t, "Damage");
    CHECK(damage && damage->text == "Damage: 205" && damage->differs && damage->pve == "Damage: 409");
    CHECK(damage && damage->modes == 8);
    CHECK(row(t, "Radius") && !row(t, "Radius")->differs);
    CHECK(t.corner.size() == 1 && t.corner[0].value == "7½ seconds" && t.corner[0].differs && t.corner[0].pve == "6 seconds");
    const std::string s = tip::plain_text(t);
    CHECK(s.find("Damage: 205 (PvE: Damage: 409)") != std::string::npos);
    CHECK(s.find("Recharge Time: 7½ seconds (PvE: 6 seconds)") != std::string::npos);
    // Any: the lines of all modes, as the web API lists them.
    CHECK_EQ(tips.make(tip::kSkill, 5491, {tip::Mode::Any, {}, {}}).lines.size(), size_t{7});
}

CM_TEST(tooltip, your_numbers_change_the_lines) {
    Fireball w;
    tip::Tooltips tips = w.tips();
    tip::Options o;
    o.numbers = {2000, 0, 1000, 80};
    w.real(w.burning + World::kValues + 16, 0.155f);
    const tip::Tooltip t = tips.make(tip::kSkill, 5491, o);
    CHECK(row(t, "Damage") && row(t, "Damage")->text == "Damage: 819");
    CHECK(t.your_numbers);
    tip::Tooltips again = w.tips();   // with a share of the Condition Damage
    const tip::Tooltip b = again.make(tip::kSkill, 5491, o);
    CHECK(row(b, "Burning") && row(b, "Burning")->text == "Burning(1½s): 858 Damage");
    o.evade = [](uint64_t, uint64_t) { return 750; };
    CHECK(row(again.make(tip::kSkill, 5491, o), "Evade: ¾ seconds") != nullptr);
}

CM_TEST(tooltip, a_buff_says_what_it_does) {
    World w;
    const uint32_t fury = w.skill(725, L"Fury", true);
    w.put(fury + World::kPart + 12, 1);
    w.put(fury + World::kPart + 112, 30000);
    w.change(fury, 0, 0x26, 6, 25, 0, 4);
    w.change(fury, 1, 0x26, 6, 20, 0, 2);
    w.change(fury, 2, 0x26, 6, 20, 0, 3);
    w.change(fury, 3, 0x26, 6, 15, 0, 0);
    const uint32_t trait = w.object(77, 160, 1719);
    w.put(trait + 100, w.text(L"Heightened Focus"));
    w.point(fury + World::kValues + 72 * 3 + 48, trait);
    tip::Tooltips tips = w.tips();
    const tip::Tooltip pve = tips.make(tip::kSkill, 725);
    CHECK(pve.buff && pve.lines.size() == 2);
    CHECK(!pve.your_numbers);   // none of its lines follows them
    CHECK(pve.lines.size() == 2 && pve.lines[0].text == "+25% Critical Chance" && pve.lines[0].kind == tip::kChange);
    CHECK(pve.lines.size() == 2 && pve.lines[1].text == "+15% Critical Chance" && pve.lines[1].condition == "with Heightened Focus" && pve.lines[1].trait == 1719);
    CHECK(pve.notes.size() == 1 && pve.notes[0] == "Longest time: 30 seconds");
    const tip::Tooltip pvp = tips.make(tip::kSkill, 725, {tip::Mode::PvP, {}, {}});
    CHECK(pvp.lines.size() == 2 && pvp.lines[0].text == "+20% Critical Chance" && pvp.lines[0].pve == "+25% Critical Chance");
    CHECK(pvp.lines.size() == 2 && !pvp.lines[1].differs);
}

CM_TEST(tooltip, a_locked_name_shows_its_number_and_is_not_guessed) {
    Fireball w;
    w.locked = {500, w.next_text - 1};   // Burning's name, and the last text made
    w.locked.push_back(501);             // Fireball's name
    tip::Tooltips tips = w.tips();
    const tip::Tooltip t = tips.make(tip::kSkill, 5491);
    CHECK(t.name.empty() && t.name_locked && t.name_text == 501);
    CHECK_EQ(t.title(), std::string("Skill 5491 (name locked)"));
    CHECK(row(t, "Buff 737(1½s)") != nullptr);
}

CM_TEST(tooltip, a_trait_shows_the_lines_of_its_buff) {
    World w;
    const uint32_t radius = w.label(L"Radius", 9, 31);
    const uint32_t buff = w.skill(1, L"One", true);
    w.factor(w.line(buff, 0, 5, radius), 180);
    w.lines(buff, 1);
    w.put(buff + World::kPart + 48, 10000);
    const uint32_t trait = w.object(77, 200, 1657);
    w.put(trait + 100, w.text(L"Burst Mastery"));
    w.put(trait + 104, w.text(L"Bursts are better."));
    w.point(trait + 64, trait + 160);   // the number after it stays 0: it is no count
    w.point(trait + 160, buff);
    const tip::Tooltip t = w.tips().make(tip::kTrait, 1657);
    CHECK_EQ(t.title(), std::string("Burst Mastery"));
    CHECK_EQ(t.text, std::string("Bursts are better."));
    CHECK(t.lines.size() == 1 && t.lines[0].text == "Radius: 180" && t.lines[0].section.empty());
    CHECK(t.corner.size() == 1 && t.corner[0].value == "10 seconds");
    w.put(trait + 104, 0);   // no text of its own: its buff has it
    w.put(buff + World::kTip + 52, w.text(L"Bursts hit harder."));
    CHECK_EQ(w.tips().make(tip::kTrait, 1657).text, std::string("Bursts hit harder."));
}

CM_TEST(tooltip, a_weapon_has_strength_and_attributes) {
    World w;
    const uint32_t points = w.object(391, 600);
    w.point(points + 48, points + 56);
    w.list(points + 56, points + 100, 101);
    for (uint32_t i = 0; i <= 100; ++i) w.put(points + 100 + 4 * i, i == 84 ? 1000 : 0);
    const uint32_t layout = w.object(252, 100);
    w.put(layout, 0xC696AF7Du);
    w.put(layout + 4, 0x4D714ABFu);
    w.point(layout + 48, points);
    const uint32_t set = w.object(37, 200, 161);
    w.put(set + 44, w.text(L"Berserker's"));
    w.list(set + 48, set + 100, 2);
    w.put(set + 100, 1);
    w.real(set + 104, 0.35f);
    w.put(set + 108, 2);
    w.real(set + 112, 0.25f);
    const uint32_t item = w.object(35, 400, 77);
    w.put(item + 44, 24);
    w.put(item + 76, 80);
    w.put(item + 96, 5);
    w.put(item + 112, 1u << 8 | 1u << 9);
    w.put(item + 116, 80);
    w.put(item + 128, w.text(L"Sword of [lbracket]Tests[rbracket]"));
    w.point(item + 48, item + 200);
    w.put(item + 200 + 12, 6);
    w.put(item + 200 + 48, 1);
    w.point(item + 200 + 96, set);
    const tip::Tooltip t = w.tips().make(tip::kItem, 77);
    std::string all;
    for (const tip::Line& l : t.lines) all += l.text + "\n";
    // Item level 84: 922 x 1.1 +- 5 %; 1000 points x 0.16 x the share.
    CHECK_EQ(all, std::string("Weapon Strength: 964 - 1,065\n+56 Power\n+40 Precision\n"));
    CHECK_EQ(t.title(), std::string("Sword of [Tests]"));
    CHECK(t.about == (std::vector<std::string>{"Exotic", "Greatsword", "Berserker's"}));
    CHECK(t.needs == (std::vector<std::string>{"Only for: Elementalist or Guardian", "Required Level: 80"}));
}

CM_TEST(tooltip, an_item_without_a_name_is_called_after_its_skin) {
    World w;
    const uint32_t skin = w.object(66, 200, 341);
    w.put(skin + 104, w.text(L"[PF]Musleras%str3%%str4%%str2%%str1%"));
    w.file(skin + 88, 780928);
    const uint32_t set = w.object(37, 200, 161);
    w.put(set + 44, w.text(L"poderoso[f:\"poderosa\"][pl:\"poderosos\"][pf:\"poderosas\"]"));
    const uint32_t jewel = w.object(35, 400, 24516);
    w.put(jewel + 44, 23);
    w.put(jewel + 128, w.text(L"Zafiro"));
    w.point(jewel + 48, jewel + 200);
    w.put(jewel + 200 + 8, w.text(L"de zafiro"));
    const uint32_t rune = w.object(238, 200);
    w.list(rune + 48, rune + 100, 2);
    w.put(rune + 100 + 8, w.text(L"+25 Power"));
    w.put(rune + 116 + 8, w.text(L"+35 Precision"));
    w.point(jewel + 200, rune);
    const uint32_t item = w.object(35, 400, 82201);
    w.put(item + 44, 2);
    w.file(item + 64, 61220);
    w.point(item + 48, item + 200);
    w.point(item + 200, skin);
    w.point(item + 200 + 40, set);
    w.point(item + 200 + 72, jewel);

    const tip::Tooltip t = w.tips().make(tip::kItem, 82201);
    CHECK_EQ(t.name, std::string("Musleras de zafiro poderosas"));
    CHECK_EQ(t.icon, 780928u);
    CHECK(t.lines.size() == 2 && t.lines[1].text == "(2) +35 Precision" && t.lines[1].section == "Zafiro");

    w.put(item + 56, 1u << 9);   // that alone says nothing about a name from the skin
    CHECK_EQ(w.tips().make(tip::kItem, 82201).name, std::string("Musleras de zafiro poderosas"));
    w.put(skin + 80, 1u << 4);
    CHECK_EQ(w.tips().make(tip::kItem, 82201).name, std::string("Musleras"));
    w.put(item + 56, 0);   // the skin's name takes nothing in front
    CHECK_EQ(w.tips().make(tip::kItem, 82201).name, std::string("Musleras de zafiro"));
    w.put(skin + 80, 1u << 4 | 1u << 5);   // nor behind
    CHECK_EQ(w.tips().make(tip::kItem, 82201).name, std::string("Musleras"));
    w.put(item + 128, w.text(L"Mochila"));   // a name of its own has the stat set in it
    CHECK_EQ(w.tips().make(tip::kItem, 82201).name, std::string("Mochila de zafiro"));
    w.put(item + 56, 1u << 9);
    CHECK_EQ(w.tips().make(tip::kItem, 82201).name, std::string("Mochila"));
    w.put(item + 128, 0);
    w.locked.push_back(w.pack.content[skin + 104] | uint32_t{w.pack.content[skin + 105]} << 8);
    const tip::Tooltip shut = w.tips().make(tip::kItem, 82201);
    CHECK(shut.name_locked && shut.title() == "Item 82201 (name locked)");
}

CM_TEST(tooltip, a_broken_object_gives_what_can_be_read) {
    Fireball w;
    for (cntc::Object& o : w.pack.objects)
        for (cntc::Ref& r : o.refs)
            if (r.field % 3 == 1) r.target_offset = 0xFFFFFFF0u;
    w.put(w.fireball + World::kTip + 40, 0x7FFFFFFFu);
    w.pack.content.resize(w.pack.content.size() - 300);
    tip::Tooltips tips = w.tips();
    CHECK(tips.make(tip::kSkill, 5491).found);
    CHECK(tips.make(tip::kSkill, 737).found);
}

namespace search = castlemist::skills;

CM_TEST(skill_search, facts_from_the_archive_and_stop) {
    Fireball w;
    w.put(w.burning + w.kPart + 24, 2);
    auto tips = w.tips();
    const auto table = search::read(tips, [](uint64_t, uint64_t) { return search::Timing{0, 750}; });
    CHECK_EQ(table.size(), size_t(1));
    const auto& s = table.at(5491);
    CHECK(search::matches(&s, "", search::terms(std::vector<std::string>{"Burning", "elementalist", "fire", "field", "stun", "break"})));
    CHECK(search::matches(&s, "", {}, std::vector<std::string>{"Staff", "Damage", "Range", "Cast time", "Recharge"}));
    CHECK(!search::matches(&s, "water", search::terms(std::vector<std::string>{"water", "field"})));
    CHECK(search::matches(&s, "might of the sun", std::vector<std::string>{"might"}));
    CHECK(!search::matches(&s, "might of the sun", {}, std::vector<std::string>{"Might"}));
    CHECK(search::read(tips, {}, [] { return true; }).empty());
}

CM_TEST(skill_search, full_words_find_the_short_buff_names) {
    tip::Tooltip t;
    const auto buff = [&](const char* label, int group) {
        tip::Line l;
        l.kind = tip::kBuff;
        l.label = label;
        l.buff_group = group;
        t.lines.push_back(l);
    };
    buff("Regen(5s)", 0);
    buff("Immobilize(2s)", 2);
    buff("Stealth(3s)", 1);
    const auto s = search::describe(t);
    const auto finds = [&](const char* word) { return search::matches(&s, "", std::vector<std::string>{word}); };
    CHECK(finds("regen") && finds("regeneration") && finds("immobilized") && finds("stealth"));
    CHECK(!finds("poisoned") && !finds("superspeed"));
    CHECK(search::shown_tag("Regen") == "Regen / Regeneration" && search::shown_tag("Might") == "Might");
    CHECK((s.tags == std::vector<std::string>{"Regen", "Immobilize", "Stealth"}));   // no second filter for the same thing
}

CM_TEST(skill_search, filters_only_include_applied_effects) {
    tip::Tooltip t;
    tip::Line l;
    l.kind = tip::kRemoves;
    l.label = "Burning";
    t.lines.push_back(l);
    l.kind = tip::kFinisher;
    l.attribute = 1;
    t.lines.push_back(l);
    l.kind = tip::kField;
    l.attribute = 9;
    t.lines.push_back(l);
    auto s = search::describe(t);
    CHECK(!search::matches(&s, "", std::vector<std::string>{"burning"}));
    CHECK(search::matches(&s, "", {}, std::vector<std::string>{"Water field", "Blast finisher"}));
}

CM_TEST(skill_search, align_repeated_rows_and_compare_totals) {
    Fireball w;
    auto tips = w.tips();
    auto t = tips.make(tip::kSkill, 5491);
    auto a = search::describe(t);
    t.lines[0].amount = 500;
    t.lines[0].text = "Damage: 500";
    t.lines.push_back(t.lines[0]);
    t.corner.clear();
    const auto rows = search::compare(a, search::describe(t));
    CHECK_EQ(rows.size(), a.lines.size() + 1);
    CHECK(rows.back().left.empty() && rows.back().right == "Damage: 500");
    CHECK(std::ranges::any_of(rows, [](const auto& r) { return r.left == "Damage: 409" && r.higher == 1; }));
    CHECK(std::ranges::any_of(rows, [](const auto& r) { return r.right.empty() && r.left.starts_with("Recharge"); }));
}
