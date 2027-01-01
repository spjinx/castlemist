/// @file
/// @brief The creature book (castlemist/npc/creature_book.h) on made-up packs: the rank rule,
///        skills over two packs, families, uses, and its file.

#include "test_framework.h"

#include "castlemist/npc/creature_book.h"

#include <bit>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace npc = castlemist::npc;
namespace cntc = castlemist::cntc;
using npc::Rank;
using npc::SkillFrom;

namespace {

/// A content pack put together object by object.
struct Pack {
    cntc::Pack pack;
    uint32_t add(uint32_t type, uint32_t id, uint32_t size) {
        cntc::Object o;
        o.type = type;
        o.begin = uint32_t(pack.content.size());
        pack.content.resize(pack.content.size() + size, 0);
        o.end = uint32_t(pack.content.size());
        pack.objects.push_back(o);
        put(o.begin + 40, id);
        return o.begin;
    }
    void put(uint32_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) pack.content[at + size_t(k)] = uint8_t(v >> (8 * k));
    }
    void putf(uint32_t at, float v) { put(at, std::bit_cast<uint32_t>(v)); }
    /// A pointer at @p at to @p target of pack @p file; -1: of this one.
    void ref(uint32_t at, uint32_t target, int file = -1) {
        for (auto& o : pack.objects)
            if (at >= o.begin && at < o.end) o.refs.push_back({at - o.begin, uint32_t(file < 0 ? 0 : file), target, file >= 0});
        put(at, target);
    }
    uint32_t skill(uint32_t id, uint32_t name, bool buff = false, uint32_t recharge = 0, float range = 0) {
        const uint32_t s = add(64, id, 104 + 168);
        put(s + 52, name);
        put(s + 88, buff);
        if (!buff) {
            ref(s + 96, s + 104);
            put(s + 104 + 144, recharge);
            putf(s + 104 + 164, range);
        }
        return s;
    }
    /// A weapon whose bar holds @p skills.
    uint32_t weapon(uint32_t id, const std::vector<uint32_t>& skills) {
        const uint32_t w = add(35, id, 272);
        put(w + 44, 24);
        const uint32_t n = uint32_t(skills.size()), bar = add(65, id, 64 + 24 + 112 * n);
        ref(w + 264, bar);
        ref(bar + 48, bar + 64);
        put(bar + 56, 1);
        ref(bar + 64 + 8, bar + 88);
        put(bar + 64 + 16, n);
        for (uint32_t i = 0; i < n; ++i) ref(bar + 88 + 112 * i, skills[i]);
        return w;
    }
    uint32_t rule(float weight) {
        const uint32_t r = add(171, 1, 64);
        putf(r + 56, weight);
        return r;
    }
    struct Entry {
        uint32_t skill, rule, buff = 0;
        bool needs = false;
        uint32_t not_ranks = 0;
    };
    /// A behaviour with one skill list.
    uint32_t brain(const std::vector<Entry>& entries) {
        const uint32_t n = uint32_t(entries.size()), b = add(235, 1, 96), list = add(236, 1, 56 + 56 * n);
        ref(b + 80, list);
        ref(list + 40, list + 56);
        put(list + 48, n);
        for (uint32_t i = 0; i < n; ++i) {
            const uint32_t e = list + 56 + 56 * i;
            ref(e, entries[i].skill);
            ref(e + 8, entries[i].rule);
            put(e + 32, entries[i].needs);
            if (entries[i].buff) ref(e + 40, entries[i].buff);
            put(e + 48, entries[i].not_ranks);
        }
        return b;
    }
    uint32_t creature(uint32_t id, uint32_t flags = 0, float size = 1) {
        const uint32_t c = add(67, id, 432);
        put(c + 256, flags);
        putf(c + 356, size);
        return c;
    }
};

constexpr uint32_t kElite = 1u << 5;

/// Creature 20 (elite) with everything, over two packs; 10 with nothing.
npc::CreatureBook book() {
    Pack a, b;
    const uint32_t family = b.add(192, 700, 64);   // its own word's number stands where the id of others does
    const uint32_t bite = b.skill(501, 9001, false, 12000, 130), howl = b.skill(502, 9002), claw = b.skill(503, 0), fall = b.skill(504, 9004),
                   fury = b.skill(505, 9005, true), hide = b.skill(506, 9006, true);
    const uint32_t weapon = b.weapon(800, {claw, bite});   // the bite is in the list too
    const uint32_t brain = b.brain({{howl, b.rule(1), 0, false, 0}, {bite, b.rule(5), fury, true, 0}, {fall, b.rule(9), 0, false, 1u << 2}});
    const uint32_t c = a.creature(20, kElite, 1.5f);
    a.putf(c + 372, 90);
    a.putf(c + 364, 300);
    a.ref(c + 216, family, 1);
    a.ref(c + 424, brain, 1);
    a.ref(c + 192, weapon, 1);
    a.ref(c + 168, fall, 1);
    a.ref(c + 120, hide, 1);
    a.ref(c + 408, family, 1);
    a.creature(10);
    a.creature(20);   // again: the first stands
    const uint32_t mini = b.add(48, 1, 80);
    b.ref(mini + 48, c, 0);
    npc::CreatureBookScan scan;
    scan.add_pack(0, a.pack);
    scan.add_pack(1, b.pack);
    npc::CreatureBook out = scan.finish();
    out.revision = "today";
    return out;
}

} // namespace

CM_TEST(creature_book, the_first_rank_bit_in_the_games_order_wins) {
    CHECK(npc::rank_of(0) == Rank::Normal);
    CHECK(npc::rank_of(1u << 29) == Rank::Veteran);
    CHECK(npc::rank_of(1u << 5) == Rank::Elite);
    CHECK(npc::rank_of(1u << 1) == Rank::Champion);
    CHECK(npc::rank_of(1u << 11) == Rank::Legendary);
    CHECK(npc::rank_of(1u << 31) == Rank::Ambient);
    CHECK(npc::rank_of((1u << 11) | (1u << 1) | (1u << 31)) == Rank::Legendary);
    CHECK(npc::rank_of((1u << 1) | (1u << 5)) == Rank::Champion);
    CHECK(npc::rank_of(0x7fffffffu & ~((1u << 11) | (1u << 1) | (1u << 5) | (1u << 29))) == Rank::Normal);
    CHECK_EQ(std::string(npc::rank_name(Rank::Legendary)), std::string("Legendary"));
    CHECK_EQ(std::string(npc::rank_name(static_cast<Rank>(9))), std::string());
}

CM_TEST(creature_book, a_creatures_skills_come_from_its_list_its_weapons_and_itself) {
    const npc::CreatureBook b = book();
    CHECK_EQ(b.creatures.size(), size_t(2));
    CHECK(b.creatures[0].id == 10 && b.creatures[1].id == 20);
    const npc::Creature* c = b.find(20);
    CHECK(c && !b.find(15));
    if (!c) return;
    CHECK(c->rank == Rank::Elite && c->size == 1.5f && c->walk == 90 && c->run == 300 && c->break_bar);
    CHECK_EQ(int(c->uses), int(npc::kUsedAsMini));
    CHECK(c->family >= 0 && b.families[size_t(c->family)].name_text == 700);
    const auto skills = b.skills_of(*c);
    CHECK_EQ(skills.size(), size_t(5));
    if (skills.size() != 5) return;
    // The list by weight, what this rank does not use after it; then the weapon's, then its own; effects last.
    CHECK((skills[0] == npc::CreatureSkill{501, SkillFrom::List, false, true, 505, 5}));
    CHECK((skills[1] == npc::CreatureSkill{502, SkillFrom::List, false, false, 0, 1}));
    CHECK((skills[2] == npc::CreatureSkill{504, SkillFrom::List, true, false, 0, 9}));
    CHECK((skills[3] == npc::CreatureSkill{503, SkillFrom::Weapon}));
    CHECK((skills[4] == npc::CreatureSkill{506, SkillFrom::Buff}));
    CHECK_EQ(c->buffs, uint32_t(1));
    const npc::SkillFacts* bite = b.skill(501);
    CHECK(bite && bite->name_text == 9001 && bite->recharge == 12000 && bite->range == 130);
    CHECK(b.skill(505) != nullptr);   // a buff only asked about has its name too
    CHECK((b.texts() == std::vector<uint32_t>{700, 9001, 9002, 9004, 9005, 9006}));

    const npc::Creature* plain = b.find(10);
    CHECK(plain && plain->rank == Rank::Normal && plain->skills == 0 && plain->family == -1 && plain->folder == -1 && !plain->uses && !plain->break_bar);
    CHECK(plain && b.skills_of(*plain).empty());
}

CM_TEST(creature_book, a_damaged_pack_gives_less_and_nothing_wrong) {
    Pack p;
    const uint32_t bite = p.skill(501, 9001);
    const uint32_t brain = p.brain({{bite, p.rule(1)}});
    for (auto& o : p.pack.objects)
        if (o.type == 236) p.put(o.begin + 48, 0xffffffffu);   // a list of four billion
    const uint32_t c = p.creature(20);
    p.ref(c + 424, brain);
    p.ref(c + 216, 0x7fffffff, 90);   // a family in a pack there is not
    p.put(c + 356, 0x7fc00000u);      // not a number
    npc::CreatureBookScan scan;
    scan.failed();
    scan.add_pack(0, p.pack);
    const npc::CreatureBook b = scan.finish();
    CHECK_EQ(b.unread, uint32_t(1));
    CHECK_EQ(b.creatures.size(), size_t(1));
    CHECK(b.creatures[0].family == -1 && b.creatures[0].size == 0);
    CHECK_EQ(b.skills_of(b.creatures[0]).size(), size_t(1));
}

CM_TEST(creature_book, it_comes_back_from_its_file_and_a_damaged_one_does_not) {
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "cm-creature-book-test.bin";
    npc::CreatureBook b = book();
    b.unread = 2;
    b.folders = {"Gw2.Common.Living World"};
    b.creatures[1].folder = 0;
    b.families[0].code_name = "Undead Dragon";
    CHECK(npc::save_creature_book(b, file));
    const auto back = npc::load_creature_book(file, "today");
    CHECK(back && back->creatures == b.creatures && back->skills == b.skills && back->skill_facts == b.skill_facts && back->families == b.families &&
          back->folders == b.folders && back->unread == 2);
    CHECK(!npc::load_creature_book(file, "after a patch"));
    std::string bytes;
    {
        std::ifstream in(file, std::ios::binary);
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    const auto write = [&](const std::string& s) { std::ofstream(file, std::ios::binary | std::ios::trunc).write(s.data(), std::streamsize(s.size())); };
    for (size_t n = 0; n < bytes.size(); n += 3) {
        write(bytes.substr(0, n));
        CHECK(!npc::load_creature_book(file, "today"));
    }
    write(bytes + "x");
    CHECK(!npc::load_creature_book(file, "today"));
    // Any wrong byte gives another book or none, never a place outside it.
    for (size_t n = 8; n < bytes.size(); ++n) {
        std::string bad = bytes;
        bad[n] = static_cast<char>(bad[n] ^ 0xff);
        write(bad);
        if (const auto other = npc::load_creature_book(file, "today"))
            for (const npc::Creature& c : other->creatures) {
                CHECK(c.family < int(other->families.size()) && c.folder < int(other->folders.size()) && c.buffs <= c.skills);
                CHECK_EQ(other->skills_of(c).size(), size_t(c.skills));
            }
    }
    std::filesystem::remove(file);
    CHECK(!npc::load_creature_book(file, "today"));
}

CM_TEST(creature_book, the_part_of_a_folder_a_person_can_read) {
    CHECK_EQ(npc::folder_words("Gw2.Common.Living World.Season 04.Episode 05"), std::string("Living World, Season 04, Episode 05"));
    CHECK_EQ(npc::folder_words("Gw2.Common.Raid.~aBcDe.E1R2"), std::string("Raid"));
    CHECK_EQ(npc::folder_words("Gw2.Common"), std::string());
    CHECK_EQ(npc::folder_words(""), std::string());
}
