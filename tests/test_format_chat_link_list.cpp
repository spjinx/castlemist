/// @file
/// @brief The list of every chat link (castlemist/format/chat_link_list.h), and item links with parts.

#include "test_framework.h"

#include "castlemist/format/chat_link.h"
#include "chat_link_fixture.h"

#include <string>
#include <vector>

using namespace castlemist;
using namespace castlemist::chat;

CM_TEST(chat_link_list, an_item_link_with_its_parts_is_the_game_s_own) {
    // The wiki's Zojja's Claymore: one, with skin 3709 and upgrades 24575 and 24615.
    const ItemLink claymore{46762, 1, 3709, 24575, 24615};
    CHECK_EQ(encode_item(claymore), std::string("[&AgGqtgDgfQ4AAP9fAAAnYAAA]"));
    const auto back = item_of(decode("[&AgGqtgDgfQ4AAP9fAAAnYAAA]"));
    CHECK(back.has_value());
    if (back) CHECK(*back == claymore);
    CHECK_EQ(encode_item({46762}), encode_id(0x02, 46762));   // nothing added: the plain link
}

CM_TEST(chat_link_list, every_mix_of_parts_reads_back) {
    for (int parts = 0; parts < 8; ++parts) {
        const ItemLink one{76158, static_cast<uint8_t>(parts ? 250 : 1), parts & 1 ? 7562u : 0u, parts & 2 ? 24575u : 0u, parts & 4 ? 24615u : 0u};
        const auto back = item_of(decode(encode_item(one)));
        CHECK(back.has_value());
        if (back) CHECK(*back == one);
    }
    CHECK_FALSE(item_of(decode(encode_id(0x0A, 1))).has_value());
}

CM_TEST(chat_link_list, a_link_of_every_kind_reads_back) {
    for (size_t k = 0; k < kLinkKinds; ++k) {
        const LinkKind& kind = link_kinds()[k];
        CHECK_EQ(link_kind_of_header(kind.header), static_cast<int>(k));
        CHECK_EQ(link_kind_called(kind.many), static_cast<int>(k));
        CHECK_EQ(link_kind_called(kind.name), static_cast<int>(k));
        for (uint32_t id : {1u, 255u, 256u, 70000u, 0xFFFFFFu}) {
            const Decoded d = decode(encode_id(kind.header, id));
            CHECK(d.ok);
            CHECK_EQ(d.header, kind.header);
            CHECK_EQ(d.primary_id, id);
        }
    }
    CHECK_EQ(link_kind_called("map-points"), static_cast<int>(kMapPointLinks));
    CHECK_EQ(link_kind_called("coins"), -1);
    CHECK_EQ(link_kind_of_header(0x01), -1);
}

CM_TEST(chat_link_list, only_whole_folder_names_and_plain_words_mean_a_test) {
    CHECK(test_folder("Gw2.Common.Item.Test.MTX") == "Test");
    CHECK(test_folder("QA.Skills") == "QA");
    CHECK(test_folder("Gw2.Skill.Deprecated") == "Deprecated");
    CHECK(test_folder("Gw2.Contest.Tester").empty());
    CHECK(test_folder("").empty());
    CHECK(test_name("Copper Pick (Unused)"));
    CHECK(test_name("[DO NOT LOCALIZE] x"));
    CHECK_FALSE(test_name("Test Subject Captivity"));
}

CM_TEST(chat_link_list, a_mark_says_what_the_files_prove) {
    LinkRow r;
    CHECK(LinkList::mark(r, "") == LinkMark::NoName);
    CHECK(LinkList::mark(r, "Bolt") == LinkMark::Named);
    r.text = 5;
    CHECK(LinkList::mark(r, "") == LinkMark::Locked);
    r.users = 2;
    CHECK(LinkList::mark(r, "") == LinkMark::Locked);
    CHECK(LinkList::mark(r, "Bolt") == LinkMark::Used);
    CHECK(LinkList::mark(r, "Bolt (Unused)") == LinkMark::Test);
    r.test = true;
    CHECK(LinkList::mark(r, "Bolt") == LinkMark::Test);
}

CM_TEST(chat_link_list, lists_the_objects_of_every_pack_with_who_uses_them) {
    const test::LinkContent content;
    const LinkListLoad got = content.load();
    CHECK(got.error.empty());
    CHECK(got.list != nullptr);
    if (!got.list) return;
    const LinkList& l = *got.list;
    std::string all;
    for (const LinkRow& r : l.rows()) all += std::string(link_kinds()[r.kind].name) + " " + std::to_string(r.id) + ";";
    CHECK_EQ(all, std::string("Item 100;Item 101;Item 102;Skill 500;Skill 501;Recipe 300;Skin 200;Achievement 800;Map point 400;Trait 600;Outfit 700;"));
    CHECK_EQ(l.of_kind(kSkillLinks).first, size_t{3});
    CHECK_EQ(l.of_kind(kSkillLinks).second, size_t{5});
    CHECK_EQ(l.find(kItemLinks, 103), -1);

    const auto row = [&](size_t kind, uint32_t id) -> const LinkRow& { return l.rows()[static_cast<size_t>(l.find(kind, id))]; };
    const LinkRow& item = row(kItemLinks, 100);
    CHECK_EQ(int(item.what), 24);
    CHECK_EQ(int(item.rarity), 5);
    CHECK_EQ(int(item.level), 80);
    CHECK_EQ(l.link(item), encode_id(0x02, 100));
    CHECK_EQ(row(kRecipeLinks, 300).target, 100u);
    CHECK_EQ(row(kMapPointLinks, 400).target, 15u);
    CHECK_EQ(std::string(map_point_name(row(kMapPointLinks, 400).what)), std::string("Waypoint"));
    CHECK(row(kItemLinks, 102).test);
    CHECK_EQ(std::string(l.folder(row(kItemLinks, 102))), std::string("Gw2.Common.Test"));
    CHECK_FALSE(item.test);

    // By type, then id; an object without a data id by its uid. A part counts as its whole.
    const auto users = [&](const LinkRow& r) {
        std::string s;
        for (const LinkUser& u : l.users(r)) s += std::to_string(u.type) + (u.data_id ? " " : " uid ") + std::to_string(u.id) + ";";
        return s;
    };
    CHECK_EQ(users(item), std::string("12 300;106 uid 77;"));
    CHECK_EQ(users(row(kSkinLinks, 200)), std::string("64 501;"));
    CHECK_EQ(users(row(kItemLinks, 101)), std::string("64 501;"));
    CHECK_EQ(users(row(kAchievementLinks, 800)), std::string("35 100;"));   // of a pack read later
    CHECK_EQ(users(row(kSkillLinks, 501)), std::string());                  // its own part does not count
    CHECK(l.object(row(kAchievementLinks, 800)) == (cschema::ContentObjectId{cschema::CONTENT_ROOT_FILE_ID + 1, 3 * 128}));
}

CM_TEST(chat_link_list, says_why_there_is_no_list) {
    const LinkListLoad none = load_link_list([](uint32_t) { return std::vector<uint8_t>(); });
    CHECK(!none.list);
    CHECK_FALSE(none.error.empty());
    const test::LinkContent content;
    const LinkListLoad stopped = load_link_list([&](uint32_t id) { return content.read(id); }, {}, [] { return true; });
    CHECK(!stopped.list);
    CHECK(stopped.stopped);
}
