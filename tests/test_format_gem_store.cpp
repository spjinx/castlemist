/// @file
/// @brief The Gem Store reader (castlemist/format/gem_store.h) over a made-up content database.

#include "gem_store_fixture.h"
#include "test_framework.h"

#include <algorithm>
#include <atomic>
#include <stdexcept>

using namespace castlemist;
using namespace castlemist::gems;

namespace {

const GemStore& all() {
    static const GemStore a = test::GemStoreContent().load();
    return a;
}
const Offer& offer(uint32_t item) {
    static const Offer none;
    const uint32_t at = all().find_item(item);
    return at == kNone ? none : all().offers[at];
}
const Thing& item(uint32_t id) { return all().things.at(offer(id).thing); }
const Thing& thing(uint32_t at) { return all().things.at(at); }
std::vector<const Offer*> of(Offer::Kind kind) {
    std::vector<const Offer*> out;
    for (const Offer& o : all().offers)
        if (o.kind == kind) out.push_back(&o);
    return out;
}

} // namespace

CM_TEST(gem_store, one_offer_for_both_shops) {
    CHECK(all().error.empty());
    CHECK_EQ(all().entries, 16u);
    CHECK_EQ(all().offers.size(), 13u);   // 9 items, 2 packages, a story, an upgrade
    const Offer& o = offer(70);
    CHECK_EQ(int(o.shops), kMainShop | kOtherShop);
    CHECK_EQ(o.headline_text, 404u);   // the first shop's words
    CHECK_EQ(o.about_text, 402u);      // it has none here, the other does
    CHECK_EQ(o.needs_text, 403u);
    CHECK_EQ(o.icon, 100u);
    CHECK_EQ(int(offer(79).shops), int(kOtherShop));
    CHECK_EQ(int(offer(71).shops), int(kMainShop));
    CHECK_EQ(all().find_item(60), kNone);   // not sold
    CHECK_EQ(all().find_item(5), kNone);    // a story's number
}

CM_TEST(gem_store, groups_come_from_what_a_thing_is) {
    CHECK(offer(70).group == Group::Armor);
    CHECK(offer(71).group == Group::Supplies);     // half of a box is not more than half
    CHECK(offer(72).group == Group::Supplies);
    CHECK(offer(73).group == Group::Minis);        // a box of minis
    CHECK(offer(75).group == Group::Mounts);
    CHECK(offer(76).group == Group::Emotes);       // its folder
    CHECK(offer(77).group == Group::Home);
    CHECK(offer(78).group == Group::Outfits);      // its table
    CHECK(offer(79).group == Group::Outfits);
    CHECK(of(Offer::Kind::Story).at(0)->group == Group::Stories);
    CHECK(of(Offer::Kind::Upgrade).at(0)->group == Group::Upgrades);
    CHECK(of(Offer::Kind::Package).at(0)->group == Group::Packages);
    std::vector<std::string> keys;
    for (size_t g = 0; g < kGroups; ++g) {
        CHECK(group_name(static_cast<Group>(g))[0] != 0);
        keys.push_back(group_key(static_cast<Group>(g)));
    }
    std::ranges::sort(keys);
    CHECK(std::ranges::adjacent_find(keys) == keys.end());
}

CM_TEST(gem_store, what_an_item_unlocks) {
    const Thing& t = item(70);
    CHECK_EQ(t.name_text, 101u);
    CHECK_EQ(t.about_text, 102u);
    CHECK_EQ(t.rarity, 4u);
    CHECK_EQ(t.offer, all().find_item(70));
    CHECK_EQ(t.link(), "[&AgFGAAAA]");
    const Thing& skin = thing(t.opens);
    CHECK(skin.kind == Thing::Kind::Skin);
    CHECK_EQ(skin.id, 80u);
    CHECK_EQ(skin.model, 400u);
    CHECK_EQ(skin.icon, 500u);
    CHECK_EQ(skin.armor_slot, 3u);
    CHECK_EQ(skin.armor_weight, 1u);
    CHECK(!skin.link().empty());
    CHECK_EQ(content_type(skin.kind), 66u);
    CHECK(all().worn_skins(offer(70)) == (std::vector<uint32_t>{t.opens}));
    CHECK(all().worn_skins(offer(71)) == (std::vector<uint32_t>{t.opens}));   // it is in the box
    CHECK(all().worn_skins(offer(72)).empty());
    CHECK_EQ(thing(all().outfit(offer(79))).id, 92u);
    CHECK_EQ(all().outfit(offer(70)), kNone);
}

CM_TEST(gem_store, what_is_in_a_box) {
    const Thing& fixed = item(71);
    CHECK(!fixed.some);
    CHECK_EQ(fixed.inside.size(), 1u);
    CHECK_EQ(fixed.inside[0].things.size(), 2u);
    CHECK_EQ(thing(fixed.inside[0].things[0].at).id, 70u);
    CHECK_EQ(thing(fixed.inside[0].things[1].at).id, 72u);
    CHECK_EQ(fixed.inside[0].things[1].count, 5u);

    const Thing& choice = item(73);
    CHECK(choice.some);
    CHECK_EQ(choice.inside.size(), 2u);
    CHECK_EQ(choice.inside[0].title_text, 302u);
    CHECK_EQ(choice.inside[1].title_text, 303u);
    CHECK_EQ(choice.inside[1].things[0].count, 3u);
    const Thing& mini_item = thing(choice.inside[0].things[0].at);
    CHECK_EQ(mini_item.id, 74u);
    CHECK_EQ(mini_item.offer, kNone);
    const Thing& mini = thing(mini_item.opens);
    CHECK(mini.kind == Thing::Kind::Mini);
    CHECK_EQ(mini.name_text, 106u);   // its item's
    CHECK_EQ(mini.icon, 300u);
    CHECK(mini.link().empty());

    const Thing& licence = item(75);
    CHECK(licence.some);
    CHECK_EQ(licence.inside.size(), 1u);
    CHECK_EQ(licence.inside[0].title_text, 304u);
    CHECK(thing(licence.inside[0].things[0].at).kind == Thing::Kind::MountSkin);

    const Thing& table = item(78);
    CHECK(table.some);
    CHECK_EQ(table.inside[0].things[0].count, 2u);
    CHECK_EQ(thing(table.inside[0].things[0].at).id, 79u);
}

CM_TEST(gem_store, packages_and_their_parts) {
    const auto packages = of(Offer::Kind::Package);
    CHECK_EQ(packages.size(), 2u);   // the other shop's has the same in it
    const Offer& p = *packages[0];
    CHECK_EQ(p.name_text, 501u);
    CHECK_EQ(p.headline_text, 502u);
    CHECK_EQ(p.about_text, 503u);
    CHECK_EQ(int(p.shops), kMainShop | kOtherShop);
    CHECK(p.parts == (std::vector<Many>{{all().find_item(70), 1}, {all().find_item(72), 2}}));
    CHECK_EQ(p.icon, 100u);
    CHECK_EQ(p.id, 0u);
    CHECK_EQ(packages[1]->parts.size(), 2u);   // a part that is nothing is left out
    CHECK(all().offers[packages[1]->parts[1].at].kind == Offer::Kind::Upgrade);
    CHECK_EQ(offer(70).packages.size(), 2u);
    CHECK_EQ(offer(72).packages.size(), 1u);
    CHECK(&all().offers[offer(72).packages[0]] == packages[0]);
    CHECK_EQ(all().worn_skins(p).size(), 1u);
}

CM_TEST(gem_store, stories_and_upgrades) {
    const auto stories = of(Offer::Kind::Story);
    CHECK_EQ(stories.size(), 1u);
    CHECK_EQ(stories[0]->id, 5u);
    CHECK_EQ(stories[0]->name_text, 171u);
    CHECK_EQ(stories[0]->about_text, 172u);
    CHECK_EQ(stories[0]->needs_text, 405u);
    CHECK_EQ(int(stories[0]->shops), kMainShop | kOtherShop);
    const auto upgrades = of(Offer::Kind::Upgrade);
    CHECK_EQ(upgrades.size(), 1u);
    CHECK_EQ(upgrades[0]->name_text, 181u);
    CHECK_EQ(upgrades[0]->about_text, 182u);
    CHECK_EQ(upgrades[0]->id, 0u);
}

CM_TEST(gem_store, names_that_are_known_need_no_text) {
    const auto names = name_gem_store(all(), {}, [](uint32_t type, uint32_t id) { return type == 35 && id == 70 ? std::string("Known") : std::string(); });
    CHECK_EQ(names.offers.size(), all().offers.size());
    CHECK_EQ(names.offers[all().find_item(70)].text, "Known");
    CHECK(names.offers[all().find_item(70)].from == Name::From::Known);
    CHECK_EQ(shown_name(names.offers[all().find_item(71)]), "No name");
    CHECK(name_gem_store(all(), {}, {}, [] { return true; }).offers.empty());
    CHECK(is_placeholder("[[1123203]]"));
    CHECK(!is_placeholder("[&AgFGAAAA]"));
}

CM_TEST(gem_store, says_why_there_is_none) {
    const auto none = load_gem_store([](uint32_t) { return std::vector<uint8_t>(); });
    CHECK_EQ(none.error, "This archive has no content database.");
    const test::GemStoreContent content;
    const auto bare = load_gem_store([&](uint32_t id) { return id == cschema::CONTENT_ROOT_FILE_ID ? content.root : std::vector<uint8_t>(); });
    CHECK_EQ(bare.error, "This archive has no Gem Store.");
}

CM_TEST(gem_store, stops_and_passes_errors_on) {
    const test::GemStoreContent content;
    std::atomic<int> asked = 0;
    const auto got = load_gem_store([&](uint32_t id) { return content.read(id); }, {}, [&] { return ++asked > 1; });
    CHECK(got.stopped);
    CHECK(got.offers.empty());
    bool threw = false;
    try {
        load_gem_store([&](uint32_t id) -> std::vector<uint8_t> {
            if (id != cschema::CONTENT_ROOT_FILE_ID) throw std::runtime_error("disk");
            return content.root;
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

CM_TEST(gem_store, a_cut_or_wild_pack_reads_without_harm) {
    const test::GemStoreContent content;
    const auto whole = [](const GemStore& got) {
        for (const Offer& o : got.offers) {
            for (const Many& m : o.parts) CHECK(m.at < got.offers.size());
            CHECK(o.thing == kNone || o.thing < got.things.size());
            got.worn_skins(o), got.outfit(o);
        }
        for (const Thing& t : got.things) CHECK(t.opens == kNone || t.opens < got.things.size());
    };
    for (const uint32_t cut : {0u, 1u})
        for (size_t n = 0; n < (cut ? content.second : content.root).size(); n += 97)
            whole(load_gem_store([&](uint32_t id) {
                auto b = content.read(id);
                if (id == cschema::CONTENT_ROOT_FILE_ID + cut && b.size() > n) b.resize(n);
                return b;
            }));
    for (const uint32_t wild : {0xFFFFFFFFu, 4097u, 4096u}) {
        auto second = content.second;
        for (size_t at = 4096; at + 4 <= second.size(); at += 4) {
            uint32_t v = 0;
            std::memcpy(&v, second.data() + at, 4);
            if (v == 2 || v == 3) std::memcpy(second.data() + at, &wild, 4);
        }
        whole(load_gem_store([&](uint32_t id) { return id == cschema::CONTENT_ROOT_FILE_ID + 1 ? second : content.read(id); }));
    }
}

CM_TEST(gem_store, a_box_in_itself_ends) {
    test::GemStoreContent content;
    using C = test::GemStoreContent;
    test::PackWriter w;
    w.object_bytes = 512;
    w.pack = 0;
    content.root = w.write({C::object(35, 1, {{184, 0, 0, 320}, {328, 0, 0}}, {{44, 5}, {192, 1}, {320, 1}}),
                            C::object(200, 7, {{48, 0, 0}}, {{0, 1}})}, content.folders, 411, content.files);
    content.second.clear();
    const GemStore got = content.load();
    CHECK_EQ(got.offers.size(), 1u);
    CHECK_EQ(got.things.size(), 1u);
    CHECK_EQ(got.things[0].inside[0].things[0].at, 0u);
    CHECK(got.worn_skins(got.offers[0]).empty());
}
