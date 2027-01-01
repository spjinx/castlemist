/// @file
/// @brief The join from transformations to their creature, armor, skills and what starts them
///        (castlemist/format/transformations.h), on made-up packs.

#include "test_framework.h"
#include "transformation_fixture.h"

#include <atomic>
#include <stdexcept>

using namespace castlemist;
using namespace castlemist::transform;

namespace {

const std::vector<Transformation>& list() {
    static const Transformations got = test::TransformationContent().load();
    return got.list;
}

const Transformation& one(uint32_t number) {
    static const Transformation none;
    for (const Transformation& t : list())
        if (t.number == number) return t;
    return none;
}

std::string bar(const Transformation& t) {
    std::string out;
    for (const BarSkill& s : t.skills) out += std::to_string(s.key) + (s.other ? "+" : ":") + std::to_string(s.skill.id) + " ";
    return out;
}

std::string causes(const Transformation& t) {
    std::string out;
    for (const Cause& c : t.causes)
        out += std::string(kind_name(c.kind)) + " " + std::to_string(c.what.type) + "/" + std::to_string(c.what.id) + (c.skill ? " by " + std::to_string(c.skill) : "") +
               (c.item ? " item " + std::to_string(c.item.id) : "") + (c.rule.empty() ? "" : " " + c.rule) + ", ";
    return out;
}

} // namespace

CM_TEST(transformations, are_listed_by_number) {
    CHECK_EQ(list().size(), size_t(5));
    for (uint32_t i = 0; i < list().size(); ++i) CHECK_EQ(list()[i].number, i);
}

CM_TEST(transformations, creature_and_size) {
    const Transformation& t = one(0);
    CHECK_EQ(t.creature.id, 1000u);
    CHECK_EQ(t.creature.text, 20u);
    CHECK_EQ(t.body, 300u);
    CHECK(t.look.empty());
    CHECK(t.size == 2.0f);   // in place of the creature's 1.5
    CHECK(t.own_size);
    CHECK(t.camera);
    CHECK(!t.stats);
    CHECK_EQ(t.place.offset, 0u);
    const Transformation& times = one(3);
    CHECK(times.size == 3.0f);   // twice the creature's own
    CHECK_EQ(times.body, 0u);
    CHECK_EQ(times.look.size(), size_t(512));
    CHECK(times.has_model());
}

CM_TEST(transformations, skills_of_its_own_bar_and_the_weapons) {
    // Key 1: its own bar first, there the skill that asks for nothing. Key 2 comes from the weapon.
    CHECK_EQ(bar(one(0)), "1:902 1+901 2:901 10:902 0:902 ");
    CHECK_EQ(one(0).skills.front().skill.icon, 200u);
    CHECK_EQ(one(0).weapons.size(), size_t(1));
}

CM_TEST(transformations, one_with_only_locked_skills_is_empty) {
    const Transformation& t = one(1);
    CHECK_EQ(bar(t), "2:15732 ");   // the locked one is no skill, the way out says nothing
    CHECK(t.empty());
    CHECK(!t.has_model());
    CHECK_EQ(t.hints.size(), size_t(1));   // a skill that names its buff is no proof
    CHECK_EQ(t.hints[0].id, 905u);
    for (const uint32_t n : {0u, 2u, 3u, 4u}) CHECK(!one(n).empty());
}

CM_TEST(transformations, armor) {
    const Transformation& t = one(2);
    CHECK_EQ(t.worn.size(), size_t(2));
    CHECK_EQ(t.worn[0].item.id, 71u);
    CHECK_EQ(t.worn[0].item.icon, 400u);
    CHECK_EQ(t.worn[0].skin, 300u);
    CHECK_EQ(t.worn[1].skin, 0u);
    CHECK(t.has_model());
    CHECK_EQ(t.given, "Armored");
}

CM_TEST(transformations, what_starts_them) {
    CHECK_EQ(causes(one(0)), "Tonic or item 410/20 item 72, ");
    CHECK_EQ(causes(one(1)), "");
    CHECK_EQ(causes(one(2)), "Tonic or item 35/73 by 904, Skill 64/904, ");
    CHECK_EQ(causes(one(3)), "Mount or glider 302/5, ");
    CHECK_EQ(causes(one(4)), "Mount or glider 150/9 Gliding Transform, Creature 67/1002, ");
    CHECK(one(0).has(Kind::Item));
    CHECK(one(0).has(Kind::Story));   // by its folder
    CHECK_EQ(int(one(0).kinds), 1 << int(Kind::Item));
    CHECK(!one(1).has(Kind::Story));
}

CM_TEST(transformations, words_of_a_folder) {
    CHECK_EQ(int(kinds_of_folder("Gw2.Common.Transformation.Tonic")), 1 << int(Kind::Item));
    CHECK_EQ(int(kinds_of_folder("Gw2.Common.Living World.Season 03.Episode 06.Transform")), 1 << int(Kind::Story));
    CHECK_EQ(int(kinds_of_folder("Gw2.Common.Living World.Season 05.Item")), 1 << int(Kind::Item));   // an item of the story
    CHECK_EQ(int(kinds_of_folder("Gw2.Common.Transformation.~EYS97")), 0);
    CHECK_EQ(int(kinds_of_folder("")), 0);
    CHECK_EQ(int(kinds_of_folder("...")), 0);
}

CM_TEST(transformations, names_come_from_what_is_open) {
    const auto known = [](uint32_t type, uint32_t id) -> std::string {
        if (type == 67 && id == 1000) return "Bear";
        if (type == 410 && id == 20) return "Bear Tonic";
        if (type == 302 && id == 5) return "Raptor";
        return {};
    };
    const Names names = read_names(list(), {}, known);
    CHECK_EQ(shown_name(names.of(one(0))), "Bear");
    CHECK_EQ(shown_name(names.of(one(0).causes[0].what)), "Bear Tonic");
    CHECK_EQ(shown_name(names.of(one(1))), "No name");
    CHECK_EQ(shown_name(names.of(one(2))), "Armored");   // the name in the files
    CHECK_EQ(shown_name(names.of(one(3))), "Raptor");
    CHECK_EQ(shown_name(names.of(one(4))), "Gliding Transform");
    CHECK_EQ(shown_name(Name{"", 12}), "Locked (text 12)");
    CHECK(names.of(Named{}) == Name{});
    // The buff's name wins, where few share the buff.
    const Names buff = read_names(list(), {}, [&](uint32_t type, uint32_t id) { return type == 64 && id == 900 ? std::string("Wild") : known(type, id); });
    CHECK_EQ(shown_name(buff.of(one(0))), "Wild");
}

CM_TEST(transformations, a_name_that_many_share_comes_last) {
    // Fourteen of an unseen creature; one of them is from a novelty.
    std::vector<Transformation> many(14);
    for (uint32_t i = 0; i < many.size(); ++i) {
        many[i].number = i;
        many[i].creature = {67, 100 + i, 0, 0};
        many[i].buff = {64, 200 + i, 0, 0};
    }
    many[3].causes.push_back({Kind::Item, {410, 7, 0, 0}, {}, {}, 0});
    many[5].buff.id = 999;
    const Names names = read_names(many, {}, [](uint32_t type, uint32_t id) -> std::string {
        return type == 67 ? "Nobody" : type == 410 ? "Box Tonic" : id == 999 ? "Rage" : "Transformation";
    });
    CHECK_EQ(shown_name(names.of(many[0])), "Nobody");   // better than none
    CHECK_EQ(shown_name(names.of(many[3])), "Box Tonic");
    CHECK_EQ(shown_name(names.of(many[5])), "Rage");
    CHECK_EQ(names.of_buff(many[5]), "Rage");
    CHECK_EQ(names.of_buff(many[0]), "");
}

CM_TEST(transformations, says_why_there_are_none) {
    const auto none = load_transformations([](uint32_t) { return std::vector<uint8_t>(); });
    CHECK_EQ(none.error, "This archive has no content database.");
    const auto junk = load_transformations([](uint32_t) { return std::vector<uint8_t>(64, 7); });
    CHECK_EQ(junk.error, "The first content pack did not read.");
}

CM_TEST(transformations, stops_and_passes_errors_on) {
    const test::TransformationContent content;
    std::atomic<int> asked = 0;
    const auto got = load_transformations([&](uint32_t id) { return content.read(id); }, {}, [&] { return ++asked > 1; });
    CHECK(got.stopped);
    CHECK(got.list.empty());
    bool threw = false;
    try {
        load_transformations([&](uint32_t id) -> std::vector<uint8_t> {
            if (id != cschema::CONTENT_ROOT_FILE_ID) throw std::runtime_error("disk");
            return content.root;
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

CM_TEST(transformations, a_cut_pack_reads_without_harm) {
    // Every length of either pack: a list, or none, but no read past its end.
    const test::TransformationContent content;
    for (const uint32_t cut : {0u, 1u})
        for (size_t n = 0; n < content.root.size(); n += 97) {
            const auto got = load_transformations([&](uint32_t id) {
                auto b = content.read(id);
                if (id == cschema::CONTENT_ROOT_FILE_ID + cut && b.size() > n) b.resize(n);
                return b;
            });
            CHECK(got.list.size() <= 5);
            if (cut) CHECK_EQ(got.list.size(), size_t(5));
        }
}
