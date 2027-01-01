/// @file
/// @brief The recipes, their tree and the raw materials (castlemist/format/recipes.h), on made-up
///        packs.

#include "recipe_fixture.h"
#include "test_framework.h"

#include <atomic>
#include <stdexcept>

using namespace castlemist;
using namespace castlemist::recipes;
using Content = test::RecipeContent;

namespace {

const Recipes& all() {
    static const Recipes got = Content().load();
    return got;
}

const Recipe& one(uint32_t id) {
    static const Recipe none;
    const int at = all().find(id);
    return at < 0 ? none : all().list()[static_cast<size_t>(at)];
}
uint32_t place(uint32_t id) { return static_cast<uint32_t>(all().find(id)); }
Key item(uint32_t id) { return {Kind::Item, id}; }

std::string text(const std::vector<Amount>& list) {
    std::string out;
    for (const Amount& a : list) out += std::to_string(a.count) + " " + kind_word(a.what.kind) + " " + std::to_string(a.what.id) + ", ";
    return out;
}
std::string text(const std::vector<uint32_t>& places) {
    std::string out;
    for (const uint32_t p : places) out += std::to_string(all().list()[p].id) + " ";
    return out;
}
std::string text(const Tree& tree) {
    std::string out;
    for (const Tree::Row& r : tree.rows())
        out += std::string(static_cast<size_t>(r.depth), '.') + std::to_string(r.what.count) + "x" + std::to_string(r.what.what.id) +
               (r.circle ? "o" : r.can_open() ? r.open ? "-" : "+" : "") + " ";
    return out;
}

} // namespace

CM_TEST(recipes, are_read_with_all_they_say) {
    CHECK_EQ(all().list().size(), size_t(9));
    const Recipe& r = one(12);
    CHECK_EQ(r.crafts, 128);
    CHECK_EQ(craft_name(7), "Weaponsmith");
    CHECK(r.from_item);
    CHECK(!r.by_itself);
    CHECK_EQ(text({r.makes}), "1 Item 3, ");
    CHECK_EQ(text(r.parts), "3 Item 1, 1 Item 7, ");
    CHECK_EQ(r.rating, 400u);
    CHECK_EQ(r.ms, 5000u);
    CHECK_EQ(r.text, 300u);
    CHECK_EQ(expansion_name(r.expansion), "End of Dragons");
    CHECK_EQ(std::string(sort_name(r.sort)), "Sword");
    CHECK(r.sheets == (std::vector<uint32_t>{61, 6}));   // the one it names itself first
    CHECK_EQ(r.link(), "[&CQwAAAA=]");
    CHECK_EQ(r.place.offset, 1024u);
    CHECK(one(13).sheets == std::vector<uint32_t>{6});   // from the sheet's list
    CHECK(one(10).by_itself);
    CHECK(one(10).sheets.empty());
}

CM_TEST(recipes, take_currencies_and_guild_upgrades) {
    CHECK_EQ(text(one(11).parts), "8 Item 2, 1 Currency 1, ");
    CHECK_EQ(one(11).makes.count, 5u);
    const Recipe& r = one(17);
    CHECK_EQ(text(r.parts), "10 Item 1, 3 Guild upgrade 70, ");
    CHECK_EQ(r.upgrade, 7u);
    CHECK_EQ(r.progress, 500u);
    CHECK_EQ(text(all().making({Kind::GuildUpgrade, 7})), "17 ");
}

CM_TEST(recipes, a_decoration_is_what_its_recipe_makes) {
    const Recipe& r = one(16);
    CHECK_EQ(text({r.makes}), "1 Decoration 9, ");
    CHECK_EQ(r.item, 60u);
    CHECK_EQ(text(all().making({Kind::Decoration, 9})), "16 ");
    CHECK(all().making(item(60)).empty());
}

CM_TEST(recipes, one_without_ingredients_or_craft) {
    CHECK(one(18).parts.empty());
    CHECK_EQ(one(18).crafts, 0);
    CHECK_EQ(std::string(sort_name(99)), "");
    CHECK_EQ(expansion_name(0), "");
    CHECK_EQ(expansion_name(9), "expansion 9");
    CHECK_EQ(craft_name(10), "");
}

CM_TEST(recipes, know_what_makes_a_thing_and_what_it_goes_into) {
    CHECK_EQ(text(all().making(item(Content::kIngot))), "10 11 ");
    CHECK_EQ(text(all().using_it(item(Content::kIngot))), "12 13 17 ");
    CHECK_EQ(text(all().using_it(item(Content::kOre))), "10 11 13 15 16 ");
    CHECK_EQ(text(all().using_it({Kind::Currency, 1})), "11 ");
    CHECK(all().is_made(item(Content::kIngot)));
    CHECK(!all().is_made({Kind::Currency, 1}));
    CHECK(all().making(item(12345)).empty());
}

CM_TEST(recipes, keep_the_things_they_name) {
    const Thing* sword = all().thing(item(Content::kSword));
    CHECK(sword != nullptr);
    CHECK_EQ(sword->text, 103u);
    CHECK_EQ(sword->about, 113u);
    CHECK_EQ(sword->icon, 300u);   // of its skin
    CHECK_EQ(int(sword->rarity), 5);
    CHECK_EQ(int(sword->level), 80);
    CHECK_EQ(all().thing(item(Content::kIngot))->icon, 100u);
    CHECK_EQ(all().thing({Kind::Currency, 1})->icon, 200u);
    CHECK_EQ(all().thing({Kind::Decoration, 9})->text, 204u);
    CHECK_EQ(all().thing({Kind::Decoration, 9})->icon, 300u);   // not its model
    CHECK_EQ(all().thing({Kind::GuildUpgrade, 70})->text, 203u);
    CHECK_EQ(all().thing(item(8))->text, 108u);   // it has none: its recipe's
    CHECK(all().thing(item(61)) != nullptr);    // a sheet
    CHECK(all().thing(item(999)) == nullptr);
}

CM_TEST(recipes, say_how_they_are_learned) {
    const auto name = [](Key k) { return "sheet " + std::to_string(k.id); };
    CHECK_EQ(learned_text(one(10), name), "Learned by itself");
    CHECK_EQ(learned_text(one(11), name), "Found by trying things out");
    CHECK_EQ(learned_text(one(12), name), "Learned from an item: sheet 61, sheet 6");
    CHECK_EQ(learned_text(one(18), name), "The game's data does not say how it is learned");
    CHECK_EQ(needs_text(one(12)), "Needs End of Dragons");
    CHECK_EQ(needs_text(one(17)), "Needs a step in the game done first (progress 500)");
    CHECK_EQ(needs_text(one(10)), "");
    CHECK_EQ(crafts_text(one(10)), "Armorsmith, Weaponsmith");
    CHECK_EQ(crafts_text(one(18)), "No craft named");
}

CM_TEST(recipes, tree_opens_step_by_step) {
    Tree t(all(), place(12));
    CHECK_EQ(text(t), "1x3 .3x1+ .1x7+ ");
    CHECK_EQ(t.rows()[1].choices, 2u);
    t.toggle(2);
    CHECK_EQ(text(t), "1x3 .3x1+ .1x7- ..2x1+ ..5x2 ");
    t.toggle(3);
    CHECK_EQ(text(t), "1x3 .3x1+ .1x7- ..2x1- ...4x2 ..5x2 ");
    t.toggle(5);   // ore: its recipe names nothing that goes in
    t.toggle(0);   // the top stays open
    t.toggle(2);
    CHECK_EQ(text(t), "1x3 .3x1+ .1x7+ ");
    CHECK(t.open_all());
    CHECK_EQ(text(t), "1x3 .3x1- ..6x2 .1x7- ..2x1- ...4x2 ..5x2 ");
    t.close_all();
    CHECK_EQ(text(t), "1x3 .3x1+ .1x7+ ");
}

CM_TEST(recipes, tree_uses_the_recipe_chosen) {
    Tree t(all(), place(12), {{item(Content::kIngot), 1}});
    t.toggle(1);
    CHECK_EQ(text(t), "1x3 .3x1- ..8x2 ..1x1 .1x7+ ");   // five at a time: one round is enough
    CHECK_EQ(t.rows()[1].choice, 1u);
    CHECK_EQ(recipe_for(all(), item(Content::kIngot), {{item(Content::kIngot), 9}}), static_cast<int>(place(10)));
}

CM_TEST(recipes, tree_of_a_circle_ends) {
    Tree t(all(), place(14));
    CHECK(t.open_all());
    CHECK_EQ(text(t), "1x4 .2x5- ..2x4o ..2x2 ");
    CHECK_EQ(text(Tree(all(), 99)), "");
}

CM_TEST(recipes, raw_materials_add_up) {
    const RawMaterials raw = raw_materials(all(), place(12));
    CHECK_EQ(text(raw.list), "15 Item 2, ");   // 3 + 2 ingots, and 5 ore
    CHECK_EQ(raw.steps, 7u);
    CHECK_EQ(raw.ms, 11000u);
    CHECK(!raw.circle);
    // Five ingots at a time: the one round gives what both steps need.
    const RawMaterials five = raw_materials(all(), place(12), {{item(Content::kIngot), 1}});
    CHECK_EQ(text(five.list), "13 Item 2, 1 Currency 1, ");
    CHECK_EQ(five.steps, 3u);
    CHECK_EQ(text(raw_materials(all(), place(17)).list), "20 Item 2, 3 Guild upgrade 70, ");
}

CM_TEST(recipes, raw_materials_of_a_circle_end) {
    const RawMaterials raw = raw_materials(all(), place(14));
    CHECK(raw.circle);
    CHECK_EQ(text(raw.list), "2 Item 2, 2 Item 4, ");
    CHECK(raw_materials(all(), 99).list.empty());
}

CM_TEST(recipes, names_come_from_what_is_known) {
    const std::vector<Thing>& things = all().things();
    const auto names = name_things(things, {}, [](uint32_t type, uint32_t id) { return type == 35 && id == 1 ? std::string("Iron Ingot") : std::string(); });
    CHECK_EQ(names.size(), things.size());
    CHECK_EQ(collect::shown_name(names[0]), "Iron Ingot");
    CHECK_EQ(content_type(Kind::Decoration), 30u);
}

CM_TEST(recipes, say_why_there_are_none_and_stop) {
    CHECK_EQ(load_recipes([](uint32_t) { return std::vector<uint8_t>(); }).error, "This archive has no content database.");
    const Content content;
    std::atomic<int> asked = 0;
    CHECK(load_recipes([&](uint32_t id) { return content.read(id); }, {}, [&] { return ++asked > 1; }).stopped);
    bool threw = false;
    try {
        load_recipes([&](uint32_t id) -> std::vector<uint8_t> {
            if (id != cschema::CONTENT_ROOT_FILE_ID) throw std::runtime_error("disk");
            return content.root;
        });
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
}

CM_TEST(recipes, a_cut_pack_reads_without_harm) {
    const Content content;
    for (const uint32_t cut : {0u, 1u})
        for (size_t n = 500; n < content.root.size(); n += 97) {
            const Recipes got = load_recipes([&](uint32_t id) {
                auto b = content.read(id);
                if (id == cschema::CONTENT_ROOT_FILE_ID + cut && b.size() > n) b.resize(n);
                return b;
            });
            for (uint32_t i = 0; i < got.list().size(); ++i) raw_materials(got, i);
            if (cut) CHECK_EQ(got.list().size(), size_t(9));
        }
}

CM_TEST(recipes, a_list_that_starts_past_the_pack_is_empty) {
    // The place of the first ingredient's kind is 4 bytes below 4 GB: with 4 added it would be 0.
    const Content content;
    test::PackWriter w;
    w.object_bytes = 512;
    test::PackObject o;
    o.type = 12, o.data_id = 10;
    o.pointers = {{48, 0, 0, 0xFFFFFFF8u}, {64, 1, 0}};
    o.words = {{56, 1}, {72, 1}};
    const std::vector<uint8_t> root = w.write({o}, content.folders, 411, content.files);
    const Recipes got = load_recipes([&](uint32_t id) { return id == cschema::CONTENT_ROOT_FILE_ID ? root : content.read(id); });
    CHECK_EQ(got.list().size(), size_t(1));
    CHECK(!got.list().empty() && got.list()[0].parts.empty());
}
