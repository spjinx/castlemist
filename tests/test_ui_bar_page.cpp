/// @file
/// @brief The skill bar of the Skill preview in words (castlemist/ui/bar_page.h).

#include "test_framework.h"

#include "castlemist/ui/bar_page.h"
#include "castlemist/ui/shell_skills.h"
#include "detail/skill_poses.h"

namespace {
using namespace castlemist;
using namespace castlemist::ui::shell;
namespace fx = castlemist::skillfx;

fx::BarChoice one(uint32_t skill, uint32_t buff = 0) {
    fx::BarChoice c;
    c.skill = skill, c.buff = buff;
    return c;
}

/// A thief with a dagger: a hidden first skill, two nameless boons for the second, a kit as utility.
struct Thief {
    fx::SkillBars bars;
    fx::SkillBook book;
    fx::BarSetup setup;
    Thief() {
        const auto slot = [](uint8_t place, std::vector<fx::BarChoice> c) { return fx::BarSlot{5, place, std::move(c)}; };
        bars.bars.push_back({1, 2, 5, {slot(3, {one(2, 13017), one(1)}), slot(4, {one(4, 901), one(5, 902), one(5, 903), one(3)})}});
        bars.bars.push_back({2, 0, fx::kAnyWeapon, {slot(17, {one(11, 950), one(10)})}});
        bars.bars.push_back({3, 0, fx::kAnyWeapon, {slot(17, {one(12)})}});
        bars.bars.push_back({4, 0, fx::kAnyWeapon, {slot(3, {one(20)})}});
        bars.weapon_bars = {{5, 1}};
        bars.picks = {{2, 5, 17, false}, {3, 5, 17, true}};
        bars.forms.push_back({10, {950}, 0, 4});
        bars.specs.push_back({58, 5, true, 700, {}});
        bars.boon_names = {{13017, 800}, {901, 801}, {903, 802}};
        for (uint32_t s : {1, 2, 3, 4, 5, 10, 11, 12, 20}) {
            bars.on_land.insert(s);
            fx::BookSkill b;
            b.id = s, b.sequence[0] = s == 3 ? 0 : s;
            book.skills.push_back(b);
        }
        setup.profession = 5;
        bars.settle(setup);
    }
    static std::string skill(uint32_t id) {
        return id == 1 ? "Stab" : id == 2 ? "Backstab" : id == 4 ? "Vault" : id == 10 ? "Bomb Kit" : id == 12 ? "Healing Seed" : id == 5 ? "Ambush" : "";
    }
    static std::string text(uint32_t id) { return id == 700 ? "Deadeye" : id == 800 ? "Stealth" : id == 801 ? "Vault Self Buff" : ""; }
    BarPage page() const { return bar_page(bars, setup, book, skill, text); }
};
} // namespace

CM_TEST(bar_page, what_the_boxes_offer) {
    const Thief t;
    const BarPage p = t.page();
    CHECK_EQ(p.specs.rows.size(), size_t(2));
    CHECK_EQ(p.specs.rows[1].name, std::string("Deadeye"));
    CHECK_EQ(p.specs.current, 0);
    CHECK_EQ(p.main.rows.size(), size_t(1));
    CHECK_EQ(p.main.rows[0].name, std::string("Dagger"));
    CHECK(p.off.rows.empty());
    CHECK(p.states.rows.empty() && p.seconds.rows.empty() && p.pets.rows.empty());
    CHECK_EQ(p.forms.rows.size(), size_t(2));
    CHECK_EQ(p.forms.rows[1].name, std::string("Bomb Kit"));
    // Stealth first; a boon the makers named for themselves is called by its skill, and twins show once.
    CHECK_EQ(p.boons.size(), size_t(3));
    CHECK_EQ(p.boons[0].name, std::string("Stealth"));
    CHECK_EQ(p.boons[1].name, std::string("Ambush"));
    CHECK_EQ(p.boons[2].name, std::string("Vault"));
}

CM_TEST(bar_page, what_the_places_show) {
    Thief t;
    BarPage p = t.page();
    CHECK_EQ(p.buttons[0].name, std::string("Stab"));
    CHECK(p.buttons[0].playable);
    CHECK_EQ(p.buttons[1].name, std::string("Skill 3"));
    CHECK(!p.buttons[1].playable);
    CHECK_EQ(p.buttons[4].skill, 0u);
    CHECK_EQ(p.buttons[6].name, std::string("Bomb Kit"));
    CHECK(p.buttons[6].changes && !p.buttons[0].changes);
    CHECK_EQ(std::string(bar_key(6)), std::string("7"));
    CHECK_EQ(longest_word("Summon Bone Fiend"), std::string("Summon"));
    CHECK_EQ(longest_word("Flamethrower"), std::string("Flamethrower"));
    CHECK_EQ(longest_word("Fl\xc3\xbcster nach Hause"), std::string("Fl\xc3\xbcster"));
    CHECK_EQ(longest_word("\xe9\xaa\xa8\xe9\xad\x94"), std::string());
    CHECK_EQ(longest_word(""), std::string());
    CHECK_EQ(std::string(bar_key(10)), std::string("F1"));
    t.setup.form = 10;
    t.setup.buffs = {13017};
    p = t.page();
    CHECK_EQ(p.buttons[0].skill, 20u);
    CHECK(p.buttons[6].on);   // it shows the way out now
    CHECK_EQ(p.buttons[6].skill, 11u);
    CHECK_EQ(p.forms.current, 1);
    CHECK(p.boons.empty() || p.boons[0].on);
}

CM_TEST(bar_page, what_can_go_into_a_place) {
    const Thief t;
    const auto rows = bar_pick_rows(t.bars, t.setup, 6, Thief::skill);
    CHECK_EQ(rows.size(), size_t(2));
    CHECK_EQ(rows[0].name, std::string("Bomb Kit"));
    CHECK(!rows[0].race && rows[0].now);
    CHECK(rows[1].race && !rows[1].now);
    CHECK(bar_pick_rows(t.bars, t.setup, 5, Thief::skill).empty());
    CHECK(bar_pick_rows(t.bars, t.setup, 0, Thief::skill).empty());
}

// What the program keeps from one start to the next.
CM_TEST(bar_page, the_last_choice_comes_back) {
    BarKept k;
    CHECK_EQ(bar_to_text(k), std::string("open=0"));
    k.open = k.chosen = true;
    k.setup.profession = 3, k.setup.spec = 70, k.setup.main = 10, k.setup.off = 12, k.setup.in_water = true;
    k.setup.lines = {{{38, {1, 2, 3}}, {0, {}}, {70, {3, 0, 1}}}};
    k.setup.picks = {11, 12, 13, 14, 15};
    k.setup.state = 2, k.setup.second = 3, k.setup.pet = 59;
    k.skins = {{10, 7001}, {12 + 256, 0xFFFFFFFF}};
    CHECK(bar_from_text(bar_to_text(k)) == k);
    // A new user, and texts nobody wrote: nothing is chosen, nothing breaks.
    CHECK(bar_from_text("") == BarKept{});
    CHECK(bar_from_text("open=2 profession=77 main") == BarKept{});
    const BarKept odd = bar_from_text("  profession=4 spec=9999 main=x lines=8,1,2 picks=5 what=1 skins=5 open=1");
    CHECK(odd.open && odd.chosen && odd.skins.empty());
    CHECK_EQ(int(odd.setup.profession), 4);
    CHECK_EQ(int(odd.setup.spec), 0);
    CHECK_EQ(odd.setup.picks[0], 5u);
    CHECK_EQ(int(odd.setup.lines[0].id), 0);
}

// What the game does not have any more is changed for something it has.
CM_TEST(bar_page, a_lost_choice_falls_back) {
    const Thief t;
    fx::BarSetup s = bar_from_text("open=1 profession=5 spec=77 main=9 off=9 state=7 pet=3 lines=44,1,1,1,0,0,0,0,77,1,2,3 picks=1,99,98,97,96").setup;
    t.bars.settle(s);
    CHECK_EQ(int(s.profession), 5);
    CHECK_EQ(int(s.spec), 0);
    CHECK_EQ(int(s.main), 5);
    CHECK_EQ(int(s.off), int(fx::kNoWeapon));
    CHECK_EQ(s.pet, 0u);
    CHECK_EQ(int(s.lines[0].id) + s.lines[2].id, 0);
    CHECK_EQ(s.picks[1], 2u);
    CHECK_EQ(s.picks[2], 3u);
    CHECK(!bar_page(t.bars, s, t.book, Thief::skill, Thief::text).buttons[0].name.empty());
}

// A kit is in the hands while it is on.
CM_TEST(bar_page, a_kit_in_the_hands) {
    StageOrder o;
    o.main.emplace().skin_id = 1, o.off.emplace().skin_id = 2;
    o.stance = 'w', o.skin = 1;
    fx::BarForm kit;
    kit.bar = 4;
    kit.main = {.skin = 6000, .model = 56437, .weapon = 17, .stance = 'r', .left = false};
    CHECK(kit.takes_hands() && !form_lacks_model(kit));
    hold_form(o, kit);
    CHECK(o.main && !o.off);
    CHECK((o.main->file_ids == std::vector<uint32_t>{56437}));
    CHECK_EQ(o.stance, 'r');
    CHECK(!o.main_left);
    CHECK_EQ(o.skin, 0u);
    kit.main = {.skin = 6752, .model = 0, .weapon = 17, .stance = 0, .left = false};   // the files name no model
    CHECK(form_lacks_model(kit));
    hold_form(o, kit);
    CHECK(!o.main && !o.off);
    CHECK_EQ(o.stance, 'u');
    kit.main.stance = 'u';   // held with empty hands
    CHECK(!form_lacks_model(kit));
    kit.main = {.skin = 13196, .model = 3672014, .weapon = 17, .stance = 'b', .left = true};
    hold_form(o, kit);
    CHECK(o.main_left);
    CHECK(!fx::BarForm{}.takes_hands());
}

// The effects of a boon that is on all the time, such as a shroud's: from before the start to the end.
CM_TEST(bar_page, a_shroud_on_the_body) {
    fx::BookSkill boon;
    const auto part = [&](uint32_t moment, uint32_t model, uint8_t side = fx::kFriends | fx::kFoes) {
        fx::SkillPart p;
        p.moment = moment, p.model = model, p.side = side;
        boon.parts.push_back(p);
    };
    part(fx::moment::kBuff, 100);
    part(fx::moment::kBuffFirst, 101);         // only as it starts
    part(fx::moment::kBuffMain, 102, fx::kFoes);
    part(fx::moment::kBuff, 0);                // a sound
    fx::SkillShow show;
    show.total = 2;
    show.casts.emplace_back();
    stage_wear(show, boon, false);
    const fx::SkillTimeline& line = show.casts[0].line;
    CHECK_EQ(line.items.size(), size_t(1));
    CHECK_EQ(line.parts[0].model, 100u);
    CHECK(line.items[0].begin < 0 && line.items[0].end > show.total && line.items[0].stopped);
    CHECK(line.items[0].on == fx::On::Caster);
    stage_wear(show, boon, true);
    CHECK_EQ(line.items.size(), size_t(3));
    fx::SkillShow none;
    stage_wear(none, boon, false);
    CHECK(none.casts.empty());
}
