/// @file
/// @brief Chat links in words and changed by hand (castlemist/format/chat_link_words.h), the
///        keys inside a link (chat_link_texts.h) and what a build's numbers stand for
///        (chat_link_facts.h). The sample links are the Guild Wars 2 Wiki's.

#include "test_framework.h"

#include "castlemist/format/chat_link_texts.h"
#include "castlemist/format/chat_link_words.h"
#include "castlemist/format/strs_keys.h"
#include "chat_link_fixture.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>

using namespace castlemist;
using namespace castlemist::chat;
using castlemist::test::LinkFactsContent;
using castlemist::test::LinkTexts;

namespace {

// Two professions' worth of facts and names.
struct Words {
    LinkFacts facts;
    std::map<std::pair<uint32_t, uint32_t>, std::string> names{
        {{64, 900}, "Quick Shot"}, {{64, 901}, "Long Shot"}, {{64, 902}, "Long Nap"}, {{77, 11}, "Top One"}, {{77, 12}, "Middle One"}, {{77, 13}, "Bottom One"},
        {{386, 8}, "Marksmanship"}, {{386, 30}, "Skirmishing"}, {{66, 4}, "Apprentice Coat"}, {{66, 7}, "Apprentice Boots"},
        {{9, 2}, "Black"}, {{9, 7}, "Ocean"}, {{35, 46762}, "Zojja's Claymore"}, {{45, 38}, "Eternal Battlegrounds"}};
    Words() {
        using Use = LinkFacts::Use;
        facts.skills = {{77, 4, 0, Use::Utility, 900}, {78, 4, 0, Use::Utility, 901}, {79, 4, 0, Use::Heal, 902},
                        {80, 9, 1, Use::Heal, 901},    {80, 9, 2, Use::Heal, 902},    {81, 9, 2, Use::Utility, 900}};
        facts.specializations = {{8, {11, 12, 13, 21, 22, 23, 31, 32, 33}}, {30, {}}};
        facts.pets = {{5, 500}};
        facts.objectives = {{6, 38, 501, 502}};
    }
    LinkWords words() const {
        LinkWords w;
        w.facts = &facts;
        w.name = [this](uint32_t type, uint32_t id) {
            const auto it = names.find({type, id});
            return it == names.end() ? std::string() : it->second;
        };
        w.text = [](uint32_t text) {
            static const std::map<uint32_t, std::string> texts{{500, "Brown Bear"}, {501, "Red Mill"}, {502, "Speldan Clearcut"}, {9751, "Fight <c=@flavor>on</c>.[s]"}};
            const auto it = texts.find(text);
            return it == texts.end() ? std::string() : it->second;
        };
        w.all = [this](uint32_t type) {
            std::vector<std::pair<uint32_t, std::string>> out;
            for (const auto& [key, name] : names)
                if (key.first == type) out.emplace_back(key.second, name);
            return out;
        };
        return w;
    }
};

const LinkPart* find(const std::vector<LinkPart>& parts, const std::string& label) {
    const auto it = std::ranges::find(parts, label, &LinkPart::label);
    return it == parts.end() ? nullptr : &*it;
}
std::string value(const std::string& link, const std::string& label, const LinkWords& w) {
    const auto parts = link_parts(decode(link), w);
    const LinkPart* p = find(parts, label);
    return p ? p->value : "(no such line)";
}
/// The link with one line changed; what is wrong when it did not work.
std::string changed(const std::string& link, const std::string& label, const std::string& typed, const LinkWords& w) {
    const Decoded d = decode(link);
    const auto parts = link_parts(d, w);
    const LinkPart* p = find(parts, label);
    if (!p) return "(no such line)";
    const LinkChange c = change_part(d, p->change, typed, w);
    return c.link.empty() ? c.wrong : c.link;
}

} // namespace

CM_TEST(chat_link_words, every_kind_says_what_it_is) {
    const Words all;
    const LinkWords w = all.words();
    const std::string easter = "[&CAECAwQFBgcICQoLDA0ODxBFAGEAcwB0AGUAcgAAAA==]";
    CHECK_EQ(link_title(decode("[&AdsnAAA=]"), w), std::string("1 gold 2 silver 3 copper"));
    CHECK_EQ(link_title(decode("[&AgGqtgDgfQ4AAP9fAAAnYAAA]"), w), std::string("Zojja's Claymore"));
    CHECK_EQ(link_title(decode("[&AxcnAAA=]"), w), std::string("Fight on."));
    CHECK_EQ(link_title(decode("[&DAYAAAAmAAAA]"), w), std::string("Speldan Clearcut (Red Mill)"));
    CHECK_EQ(value("[&DAYAAAAmAAAA]", "Map", w), std::string("Eternal Battlegrounds"));
    CHECK_EQ(link_title(decode(easter), w), std::string("Easter"));
    CHECK_EQ(value(easter, "Account", w), std::string("04030201-0605-0807-090A-0B0C0D0E0F10"));
    CHECK_EQ(link_title(decode(encode_id(kAchievementLink, 910)), w), std::string("Achievement 910"));
    CHECK_EQ(link_title(decode(encode_channel(0x12)), w), std::string("Guild 1 chat"));
    CHECK_EQ(link_title(decode(wrap_link(std::vector<uint8_t>(17, 0x05))), w), std::string("PvP game"));
    // A title, lines that are not blank, and a report.
    std::vector<std::string> links{easter, "[&AgGqtgDgfQ4AAP9fAAAnYAAA]", encode_id(kSkillLink, 900), encode_id(kPointLink, 56), encode_channel(0x11)};
    for (const LinkStart& s : link_starts()) links.push_back(s.link);
    for (const std::string& link : links) {
        const Decoded d = decode(link);
        CHECK(d.ok && d.refused.empty());
        CHECK_FALSE(link_title(d, w).empty());
        CHECK_FALSE(link_parts(d, w).empty());
        for (const LinkPart& p : link_parts(d, w)) CHECK_FALSE(p.label.empty() || p.value.empty());
        CHECK(link_report(d, w).starts_with(d.type));
    }
}

CM_TEST(chat_link_words, a_build_names_its_traits_skills_pets_and_weapons) {
    const Words all;
    const LinkWords w = all.words();
    BuildLink b;
    b.profession = BuildLink::kRanger;
    b.specs[0] = {8, {1, 3, 0}};
    b.skills[0] = 79;
    b.skills[2] = 77;
    b.skills[3] = 78;
    b.skills[4] = 1234;
    b.own[0] = 5;
    b.weapons = {5, 35};
    b.variants = {901};
    const std::string link = encode_build(b);
    CHECK(decode(link).build == b);
    CHECK_EQ(link_title(decode(link), w), std::string("Ranger build"));
    CHECK_EQ(value(link, "Specialization 1", w), std::string("Marksmanship"));
    CHECK_EQ(value(link, "Trait 1", w), std::string("Top One"));
    CHECK_EQ(value(link, "Trait 2", w), std::string("Trait 23"));   // no name for it
    CHECK_EQ(value(link, "Trait 3", w), std::string("None"));
    CHECK_EQ(value(link, "Heal", w), std::string("Long Nap"));
    CHECK_EQ(value(link, "Utility 1", w), std::string("Quick Shot"));
    CHECK_EQ(value(link, "Utility 1, under water", w), std::string("Long Shot"));
    CHECK_EQ(value(link, "Utility 2", w), std::string("Skill place 1234"));
    CHECK_EQ(value(link, "Pet 1", w), std::string("Brown Bear"));
    CHECK_EQ(value(link, "Weapons", w), std::string("Axe, Longbow"));
    CHECK_EQ(value(link, "Changed weapon skill", w), std::string("Long Shot"));
    CHECK_EQ(value(link, "Legend 1", w), std::string("(no such line)"));

    // A revenant's skills follow the legend; those of the other legend have their own lines.
    BuildLink r;
    r.profession = BuildLink::kRevenant;
    r.own[0] = 1, r.own[1] = 2;
    r.skills[0] = 80;
    r.set_inactive(1, 81);
    const std::string rev = encode_build(r);
    CHECK_EQ(value(rev, "Legend 1", w), std::string("Legendary Dragon Stance"));
    CHECK_EQ(value(rev, "Heal", w), std::string("Long Shot"));
    CHECK_EQ(value(rev, "Legend 2, utility 2", w), std::string("Quick Shot"));
    r.own[0] = 2;
    CHECK_EQ(value(encode_build(r), "Heal", w), std::string("Long Nap"));
    r.own[0] = 14;   // links of 2019 counted from 13: which skill it was is not known
    CHECK_EQ(value(encode_build(r), "Legend 1", w), std::string("Legend 14"));
    CHECK_EQ(value(encode_build(r), "Heal", w), std::string("Skill place 80"));
}

CM_TEST(chat_link_words, a_build_can_be_put_together_by_hand) {
    const Words all;
    const LinkWords w = all.words();
    std::string link = link_starts()[3].link;
    link = changed(link, "Profession", "ranger", w);
    link = changed(link, "Specialization 1", "marks", w);
    link = changed(link, "Trait 1", "bottom one", w);
    link = changed(link, "Trait 2", "2", w);
    link = changed(link, "Utility 1", "quick", w);
    link = changed(link, "Heal", encode_id(kSkillLink, 902), w);
    link = changed(link, "Pet 1", "bear", w);
    link = changed(link, "Weapons", "axe, longbow", w);
    BuildLink want;
    want.profession = BuildLink::kRanger;
    want.specs[0] = {8, {3, 2, 0}};
    want.skills[2] = 77;
    want.skills[0] = 79;
    want.own[0] = 5;
    want.weapons = {5, 35};
    CHECK(decode(link).build == want);
    // What does not fit says why, and gives no link.
    const std::pair<const char*, const char*> wrong[] = {
        {"Heal", "quick shot"}, {"Utility 1", "nothing like it"}, {"Profession", "Bard"}, {"Weapons", "spoon"}, {"Trait 1", "nope"},
        {"Specialization 2", "Marksmanship"}, {"Utility 2", "Quick Shot"}, {"Pet 1", "99"}, {"Utility 1", "[&AgH1WQAA]"}};
    for (const auto& [label, typed] : wrong) CHECK_FALSE(changed(link, label, typed, w).starts_with("[&"));
    CHECK_EQ(value(changed(link, "Utility 1", "none", w), "Utility 1", w), std::string("None"));
    // Another profession starts anew.
    CHECK(decode(changed(link, "Profession", "9", w)).build->skills == BuildLink{}.skills);
}

CM_TEST(chat_link_words, templates_name_their_skins_and_dyes) {
    const Words all;
    const LinkWords w = all.words();
    const auto line = [&](const std::string& of, const char* label) { return *find(link_parts(decode(of), w), label); };
    std::string link = changed(link_starts()[4].link, "Chest", "apprentice coat", w);
    link = change_dyes(decode(link), line(link, "Chest").change, "black, none, 7", w).link;
    const LinkPart chest = line(link, "Chest");
    CHECK_EQ(chest.value, std::string("Apprentice Coat"));
    CHECK(chest.dyes == (std::array<uint16_t, 4>{2, 1, 7, 1}));
    CHECK_EQ(chest.dye_names[0], std::string("Black"));
    CHECK_EQ(chest.dye_names[2], std::string("Ocean"));
    CHECK(chest.dye_names[1].empty());
    CHECK_FALSE(chest.hidden);
    CHECK_FALSE(line(link, "Water weapon 1").has_dyes);
    link = change_shown(decode(link), chest.change, false).link;
    CHECK(line(link, "Chest").hidden);
    CHECK_FALSE(line(link, "Boots").hidden);
    CHECK_FALSE(change_dyes(decode(link), chest.change, "black, black, black, black, black", w).wrong.empty());
    CHECK_FALSE(change_dyes(decode(link), chest.change, "no such colour", w).wrong.empty());
    CHECK_EQ(value(changed(link, "Chest", encode_id(kSkinLink, 7), w), "Chest", w), std::string("Apprentice Boots"));
    CHECK_EQ(value(changed(link, "Chest", "", w), "Chest", w), std::string("None"));
    CHECK_FALSE(changed(link, "Chest", "Apprentice", w).starts_with("[&"));   // two begin so
}

CM_TEST(chat_link_words, coins_texts_and_objectives_can_be_typed) {
    const Words all;
    const LinkWords w = all.words();
    uint32_t c = 0;
    const std::pair<const char*, uint32_t> amounts[] = {
        {"1g 2s 3c", 10203}, {"10203", 10203}, {"1 gold, 2 silver, 3 copper", 10203}, {"5s", 500}, {"429496g 72s 95c", 0xFFFFFFFF}};
    for (const auto& [typed, copper] : amounts) {
        CHECK(read_coins(typed, c));
        CHECK_EQ(c, copper);
    }
    for (const char* typed : {"", "gold", "1x", "1g 5", "5 1g", "429496g 72s 96c", "-1"}) CHECK_FALSE(read_coins(typed, c));
    CHECK_EQ(changed(encode_coin(1), "Amount", "1g 2s 3c", w), std::string("[&AdsnAAA=]"));
    CHECK_EQ(changed(encode_id(kTextLink, 1), "Text 1", "9751", w), std::string("[&AxcnAAA=]"));
    CHECK_EQ(changed(encode_objective(1, 1), "Objective", "clearcut", w), std::string("[&DAYAAAAmAAAA]"));
}

CM_TEST(chat_link_words, notes_say_what_the_game_does_with_a_link) {
    const auto notes = [](const std::string& link) {
        std::string s;
        for (const std::string& n : link_notes(decode(link))) s += n + "\n";
        return s;
    };
    for (uint8_t h = 0; h < kHeaders; ++h)
        CHECK_EQ(no_longer_shown(h), h == kCoinLink || h == kTextLink || h == kUserLink || h == kAchievementLink);
    CHECK(notes("[&AdsnAAA=]").find("no longer shows") != std::string::npos);
    CHECK(notes(encode_id(kItemLink, 46762)).find("bags") != std::string::npos);
    CHECK(notes(encode_id(kSkillLink, 743)).empty());
    // The wiki's build with one skill twice: the game leaves such a link as it is.
    CHECK(notes("[&DQg1OSc5AjkAAAAAmQEAAJkBAAAAAJkBAAAAAAAAAAAAAAAAAAAAAAAAAAA=]").find("same skill twice") != std::string::npos);
}

CM_TEST(chat_link_facts, are_read_from_the_content_packs) {
    const LinkFactsContent content{{800}};
    const LinkListLoad got = content.load();
    CHECK(got.list != nullptr && got.facts != nullptr);
    if (!got.facts) return;
    const LinkFacts& f = *got.facts;
    const auto skill = [&](uint16_t palette, uint8_t profession, uint8_t legend = 0) {
        const auto* s = f.skill(palette, profession, legend);
        return s ? s->skill : 0u;
    };
    CHECK_EQ(skill(77, 4), 900u);
    CHECK(f.skill(77, 4) && f.skill(77, 4)->use == LinkFacts::Use::Utility);
    CHECK_EQ(skill(77, 5), 0u);
    CHECK_EQ(skill(78, 9, 1), 900u);
    CHECK_EQ(skill(78, 9, 2), 901u);
    CHECK_EQ(skill(79, 4), 0u);
    const auto* spec = f.specialization(8);
    CHECK(spec && spec->traits == (std::array<uint32_t, 9>{950, 951, 950, 951, 950, 951, 950, 951, 950}));
    CHECK(f.pet(5) && f.pet(5)->text == content.texts.at(LinkTexts::Plain));
    const auto* o = f.objective(6);
    CHECK(o && o->map == 38 && o->text == content.texts.at(LinkTexts::Plain) && o->area == content.texts.at(LinkTexts::Marked));
    CHECK(f.suffixes.size() == 1 && f.suffixes.contains(101) && f.suffixes.at(101) == content.texts.at(LinkTexts::Suffix));

    const auto number = [&](ItemText t) { return item_text_number(*got.list, f, {100, 1, 0, 101, 0}, t); };
    CHECK_EQ(number(ItemText::Name), content.texts.at(LinkTexts::Name));
    CHECK_EQ(number(ItemText::Description), content.texts.at(LinkTexts::About));
    CHECK_EQ(number(ItemText::Suffix), content.texts.at(LinkTexts::Suffix));
    CHECK_EQ(number(ItemText::Upgrade1), content.texts.at(LinkTexts::Upgrade));
    CHECK_EQ(number(ItemText::Upgrade2), 0u);
}

CM_TEST(chat_link_keys, open_the_texts_of_their_own_link_and_no_others) {
    const LinkFactsContent content{{808}};
    const LinkListLoad got = content.load();
    CHECK(got.list != nullptr);
    if (!got.list) return;
    const cmap::TextSource source = content.texts.source();
    const auto text = [&](uint32_t which) { return read_texts(source, {{content.texts.at(which), 0}}).front(); };
    CHECK(text(LinkTexts::Name).state == TextAnswer::State::Locked);
    CHECK_EQ(text(LinkTexts::Plain).words, std::string("Iron Plate"));

    const Decoded link = decode(LinkFactsContent::item_link());
    CHECK(link.ok && link.refused.empty() && link.has_keys());
    const auto item = item_of(link);
    CHECK(item.has_value());
    if (!item) return;
    const auto keys = item_keys(link, [&](ItemText what) { return item_text_number(*got.list, *got.facts, *item, what); });
    CHECK_EQ(keys.size(), size_t{4});
    std::string said;
    for (const ItemKey& k : keys) said += key_words(k.what, read_texts(source, {k.ask}).front()) + "\n";
    CHECK_EQ(said, std::string("The link opened the item's name: Old Lamp.\nThe link opened the item's description: It glows a little. Keep it dry.\n"
                               "The link opened the words the upgrade adds to the name: of the Lantern.\nThe link opened the name of upgrade 1: Quiet Gem.\n"));
    CHECK_EQ(text(LinkTexts::Name).words, std::string("Old Lamp"));   // from now on, without the key
    CHECK(text(LinkTexts::Secret).state == TextAnswer::State::Locked);
}

CM_TEST(chat_link_keys, a_text_the_item_lacks_takes_no_key) {
    const Decoded link = decode(LinkFactsContent::item_link());
    const auto keys = item_keys(link, [](ItemText what) { return what == ItemText::Description ? 0u : 10u + static_cast<uint32_t>(what); });
    CHECK_EQ(keys.size(), size_t{3});
    if (keys.size() != 3) return;
    CHECK(keys[1].what == ItemText::Suffix);
    CHECK_EQ(keys[1].ask.key, LinkTexts::kAboutKey);   // the second key in the link
}

CM_TEST(chat_link_keys, a_key_that_does_not_fit_changes_nothing) {
    const LinkTexts texts{816};
    const cmap::TextSource source = texts.source();
    const auto ask = [&](uint32_t which, uint64_t key) { return read_texts(source, {{texts.at(which), key}}).front(); };
    size_t opened = 0;
    for (uint64_t key = 1; key < 200; ++key) {
        const TextAnswer a = ask(LinkTexts::About, key * 0x9E3779B97F4A7C15ull);
        opened += !a.bad_key || a.by_link || a.state != TextAnswer::State::Locked || !a.words.empty();
    }
    CHECK_EQ(opened, size_t{0});
    TextAnswer a = ask(LinkTexts::Plain, 77);   // a plain text needs none
    CHECK_FALSE(a.bad_key || a.by_link);
    CHECK_EQ(a.words, std::string("Iron Plate"));
    CHECK(ask(LinkTexts::Name, LinkTexts::kNameKey).by_link);
    a = ask(LinkTexts::Name, 77);   // the one that opened it stays
    CHECK_FALSE(a.bad_key || a.by_link);
    CHECK_EQ(a.words, std::string("Old Lamp"));
    CHECK(read_texts(source, {{texts.first + 8, 5}}).front().state == TextAnswer::State::Missing);
}

CM_TEST(chat_link_keys, a_text_with_nothing_in_it_is_no_error) {
    cmap::TextSource source = LinkTexts{832}.source();
    source.read = [](uint32_t) { return std::vector<uint8_t>{'s', 't', 'r', 's', 6, 0, 0, 0, 0, 0}; };
    const TextAnswer a = read_texts(source, {{832, 77}}).front();
    CHECK(a.state == TextAnswer::State::Blank);
    CHECK_FALSE(a.bad_key || a.by_link);
    CHECK_EQ(key_words(ItemText::Description, a), std::string("The link has a key for the item's description, but the game has no words there."));
}

CM_TEST(chat_link_keys, a_loaded_key_stays_unless_it_opens_nothing) {
    const LinkTexts texts{824};
    const auto csv = std::filesystem::temp_directory_path() / "cm_chat_link_keys.csv";
    std::ofstream(csv) << "textId,key\n" << texts.at(LinkTexts::Name) << ',' << std::hex << LinkTexts::kNameKey << '\n'
                       << std::dec << texts.at(LinkTexts::Upgrade) << ",1234\n";
    CHECK(skeys::load_keys(csv.wstring()) >= 2);
    std::error_code ec;
    std::filesystem::remove(csv, ec);
    const cmap::TextSource source = texts.source();
    const TextAnswer name = read_texts(source, {{texts.at(LinkTexts::Name), 99}}).front();
    CHECK_FALSE(name.by_link || name.bad_key);
    CHECK_EQ(name.words, std::string("Old Lamp"));
    const TextAnswer gem = read_texts(source, {{texts.at(LinkTexts::Upgrade), LinkTexts::kUpgradeKey}}).front();
    CHECK(gem.by_link);
    CHECK_EQ(gem.words, std::string("Quiet Gem"));
}

CM_TEST(chat_link_keys, never_show) {
    const Decoded d = decode(LinkFactsContent::item_link(0x4142434445464748ull));
    const LinkWords none;
    const std::string plain = without_keys(d);
    CHECK_EQ(plain, encode_item({100, 1, 0, 101, 0}));
    CHECK_FALSE(decode(plain).has_keys());
    for (const std::string& out : {to_report(d), link_report(d, none)}) {   // as bytes, hexadecimal or decimal
        CHECK(out.find("48 47 46") == std::string::npos);
        CHECK(out.find("4142434445464748") == std::string::npos);
        CHECK(out.find("4702394921427289928") == std::string::npos);
    }
    for (const Field& f : d.fields) CHECK(f.value != 0x4142434445464748ull);
    const Decoded text = decode(wrap_link(text_payload(9751, 0x4142434445464748ull)));
    CHECK(text.ok && text.has_keys() && text.primary_id == 9751);
    CHECK_EQ(without_keys(text), encode_id(kTextLink, 9751));
    CHECK_EQ(text.texts.front().key, uint64_t{0x4142434445464748});
    CHECK_EQ(text.fields.size(), size_t{1});
}

CM_TEST(chat_link_keys, a_stored_text_reads_without_its_marks) {
    CHECK_EQ(plain_text("Hello, <c=@flavor>friend</c>[s]"), std::string("Hello, friend"));
    CHECK_EQ(plain_text("One<br>two [lbracket]three[rbracket] [Four]"), std::string("One\ntwo [three] [Four]"));
}
