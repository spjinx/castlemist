/// @file
/// @brief Tests for the content object store (content_object_store.h): folders, parts,
/// order, files and ids. Synthetic packs only.

#include "castlemist/format/content_text_names.h"
#include "content_pack_fixture.h"
#include "test_framework.h"

#include <algorithm>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace castlemist::cschema;
using castlemist::test::code_text;
using castlemist::test::PackFolder;
using castlemist::test::PackObject;
using castlemist::test::PackWriter;
using castlemist::test::SmallContent;

namespace {

constexpr uint32_t kNone = ContentObjectStore::kNone;
using Ids = std::vector<uint32_t>;

Ids list(std::span<const uint32_t> s) { return {s.begin(), s.end()}; }

/// A database of one pack, with nothing named.
ContentStoreLoad load_root(const std::vector<uint8_t>& root) {
    return load_content_objects([&](uint32_t id) { return id == CONTENT_ROOT_FILE_ID ? root : std::vector<uint8_t>{}; }, {}, {}, "", "");
}

} // namespace

CM_TEST(content_object_store, reads_every_pack_into_folders_and_parts) {
    const auto got = SmallContent().load();
    CHECK_EQ(got.error, std::string());
    CHECK(got.store != nullptr);
    if (!got.store) return;
    const ContentObjectStore& s = *got.store;
    CHECK_EQ(s.size(), 9u);
    CHECK_EQ(s.pack_file_ids().size(), 2u);
    CHECK_EQ(s.part_count(), 1u);
    CHECK(list(s.types()) == (Ids{45, 64, 87, 88}));

    // Six folders, and one for objects whose folder is not in the table.
    CHECK_EQ(s.folder_count(), 7u);
    CHECK(list(s.root_folders()) == (Ids{0, 6}));
    CHECK(s.folder(6).name == "(no folder)");
    CHECK_FALSE(s.folder(6).name_proven);
    CHECK(list(s.child_folders(0)) == (Ids{5, 4, 1}));  // Empty, Skills, World
    CHECK(list(s.child_folders(1)) == (Ids{2, 3}));     // the code last
    CHECK(s.folder(3).name == "~Zz9+/");
    CHECK_FALSE(s.folder(3).path_proven);
    CHECK(s.folder_path(2) == "Gw2.World.Tyria");
    CHECK_EQ(s.folders_top_down().size(), 7u);

    // Readable names in a person's order; the part is not among them.
    CHECK(list(s.folder_objects(2)) == (Ids{1, 0}));     // Cave 9, Cave 10
    CHECK(list(s.folder_objects(4)) == (Ids{3, 4}));
    CHECK(list(s.folder_objects(3)) == (Ids{6, 5, 7}));  // a name, a code, nothing
    CHECK(list(s.folder_objects(6)) == (Ids{8}));
    CHECK(list(s.parts(0)) == (Ids{2}));
    CHECK(s.parts(1).empty());
    CHECK_EQ(s.top(2), 0u);
    CHECK_EQ(s.top(0), uint32_t{kNone});

    CHECK_EQ(s.label(0).name, std::string("Cave 10"));
    CHECK(s.name_proven(0));
    CHECK_EQ(s.label(4).name, "~" + code_text(u"Secret"));
    CHECK_EQ(s.name_code(4), code_text(u"Secret"));
    CHECK_FALSE(s.name_proven(4));
    CHECK_EQ(s.label(2).name, std::string("#3"));
    CHECK(s.label(7).name.empty());
    CHECK(s.data_id(3) == 5501u);
    CHECK_FALSE(s.uid(7).has_value());
    CHECK(s.memory_bytes() > 9 * 32);
}

CM_TEST(content_object_store, ids_and_files_lead_both_ways) {
    const auto got = SmallContent().load();
    CHECK(got.store != nullptr);
    if (!got.store) return;
    const ContentObjectStore& s = *got.store;
    for (uint32_t i = 0; i < s.size(); ++i) CHECK_EQ(s.find(s.id(i)), i);
    CHECK(s.id(5) == (ContentObjectId{CONTENT_ROOT_FILE_ID + 1, 0}));
    CHECK_EQ(s.find({CONTENT_ROOT_FILE_ID, 5}), uint32_t{kNone});
    CHECK_EQ(s.find({7, 0}), uint32_t{kNone});

    CHECK(s.files(0) == (Ids{100, 70000}));
    CHECK(s.files(1).empty());               // an unset slot
    CHECK(s.files(2) == (Ids{300, 100}));    // the part's own
    CHECK(s.files(3) == (Ids{300}));         // used twice, listed once
    CHECK(s.users_of(100) == (Ids{0, 2}));
    CHECK(s.users_of(300) == (Ids{2, 3}));
    CHECK(s.users_of(1).empty());
    CHECK(s.users_of(0).empty());

    // The search text leads back to the object.
    const size_t at = s.lower_names().find("fireball");
    CHECK(at != std::string_view::npos);
    if (at == std::string_view::npos) return;
    CHECK_EQ(s.object_at(at), 3u);
    CHECK_EQ(s.object_at(at + 7), 3u);
    CHECK_EQ(s.object_at(0), 0u);
}

CM_TEST(content_object_store, chains_and_loops_of_parts_are_cut) {
    const std::vector<PackFolder> folders{{u"Gw2", std::nullopt}};
    const auto part = [](std::optional<uint32_t> of) {
        PackObject o;
        o.type = 64;
        o.part_of = of;
        return o;
    };
    // 1 is a part of 0, 2 of 1 (a chain); 3 and 4 of each other; 5 of itself; 6 of no row.
    const auto got = load_root(PackWriter().write(
        {part(std::nullopt), part(0u), part(1u), part(4u), part(3u), part(5u), part(99u)}, folders, 110));
    CHECK(got.store != nullptr);
    if (!got.store) return;
    const ContentObjectStore& s = *got.store;
    CHECK(list(s.parts(0)) == (Ids{1, 2}));
    CHECK_EQ(s.top(5), uint32_t{kNone});
    CHECK_EQ(s.top(6), uint32_t{kNone});
    size_t shown = 0;
    for (uint32_t i = 0; i < s.size(); ++i) {
        if (s.top(i) != kNone) CHECK_EQ(s.top(s.top(i)), uint32_t{kNone});
        shown += s.top(i) == kNone;
    }
    CHECK_EQ(shown + s.part_count(), s.size());
    CHECK_EQ(s.folder_objects(0).size(), shown);
}

CM_TEST(content_object_store, folder_loops_and_deep_folders_stay_in_the_tree_once) {
    std::vector<PackFolder> folders{{u"AAAAA", 1u, true}, {u"BBBBB", 0u, true}, {u"CCCCC", 2u, true}};
    for (uint32_t i = 0; i < 200; ++i)
        folders.push_back({u"Zz9+/", i == 0 ? std::optional<uint32_t>() : std::optional<uint32_t>(2 + i), true});
    std::vector<PackObject> objects(folders.size());
    for (uint32_t i = 0; i < objects.size(); ++i) {
        objects[i].type = 64;
        objects[i].folder = i;
    }
    const auto got = load_root(PackWriter().write(objects, folders, 110));
    CHECK_EQ(got.error, std::string());
    CHECK(got.store != nullptr);
    if (!got.store) return;
    const ContentObjectStore& s = *got.store;
    struct At {
        uint32_t folder;
        size_t depth;
    };
    std::vector<int> seen(s.folder_count(), 0);
    std::vector<At> open;
    size_t deepest = 0, steps = 0;
    for (const uint32_t f : s.root_folders()) open.push_back({f, 1});
    while (!open.empty() && ++steps < 10000) {
        const At a = open.back();
        open.pop_back();
        ++seen[a.folder];
        deepest = std::max(deepest, a.depth);
        for (const uint32_t c : s.child_folders(a.folder)) open.push_back({c, a.depth + 1});
    }
    CHECK(std::all_of(seen.begin(), seen.end(), [](int n) { return n == 1; }));
    CHECK(deepest <= 64);
}

CM_TEST(content_object_store, a_missing_or_damaged_database_says_so_and_a_stop_stops) {
    const SmallContent content;
    const auto none = load_root({});
    CHECK(none.store == nullptr);
    CHECK_FALSE(none.error.empty());
    const auto damaged = load_root(std::vector<uint8_t>(500, 7));
    CHECK(damaged.store == nullptr);
    CHECK_FALSE(damaged.error.empty());

    // The progress counts packs; a stop after the first gives no store and no error.
    size_t packs = 0;
    const auto stopped = load_content_objects([&](uint32_t id) { return content.read(id); }, [&](size_t n) { packs = n; },
                                              [&] { return packs >= 1; });
    CHECK_EQ(packs, 1u);
    CHECK(stopped.stopped);
    CHECK(stopped.store == nullptr);
    CHECK(stopped.error.empty());

    // Every cut of the root pack reads or fails; none leaves its bytes.
    for (size_t n = 0; n < content.root.size(); n += 7) {
        const auto cut = load_root({content.root.begin(), content.root.begin() + static_cast<std::ptrdiff_t>(n)});
        CHECK(cut.store || !cut.error.empty());
    }
}

CM_TEST(content_object_store, numbers_in_names_sort_by_value) {
    CHECK(natural_less("cave 9", "cave 10"));
    CHECK_FALSE(natural_less("cave 10", "cave 9"));
    CHECK(natural_less("cave", "cave 1"));
    CHECK(natural_less("cave 2b", "cave 2c"));
    CHECK(natural_less("a 99999999999999999999998", "a 99999999999999999999999"));
    CHECK_FALSE(natural_less("cave 07", "cave 07"));
    CHECK(natural_less("cave 07", "cave 7") != natural_less("cave 7", "cave 07"));  // one order
}

CM_TEST(content_object_store, one_type_label_for_everyone) {
    CHECK_EQ(content_type_label(64), std::string("Skill"));
    CHECK_EQ(content_type_label(87), std::string("Type 87"));
    CHECK(known_content_type_name(87) == nullptr);
    CHECK_EQ(content_type_label(castlemist::cmap::CONTENT_TYPE_ITEM), std::string("Item"));
    CHECK_EQ(content_type_label(castlemist::cmap::CONTENT_TYPE_SKIN), std::string("Skin"));
    CHECK_EQ(content_type_label(castlemist::cmap::CONTENT_TYPE_OUTFIT), std::string("Outfit"));
    CHECK_EQ(content_type_label(castlemist::cmap::CONTENT_TYPE_MOUNT_SKIN), std::string("Mount Skin"));
    // The basic values (whole number, text, time, ...) are not kinds of objects.
    CHECK(known_content_type_name(436) == nullptr);
    // A name that is not proven says so wherever it is shown as text.
    CHECK_EQ(content_type_text(64), std::string("Skill"));
    CHECK_EQ(content_type_text(109), std::string("Army (?)"));
    CHECK_EQ(content_type_text(87), std::string("Type 87"));
}

/// The kinds that were found out from their links and texts. A proven name has no "(?)", and a
/// kind that is only a good guess has no name at all (docs/research/gw2-content-objects.md).
CM_TEST(content_object_store, kinds_known_by_their_links_have_a_proven_name) {
    const std::pair<uint32_t, const char*> known[] = {
        {158, "Content Function"},  {169, "Creature Decision List"}, {170, "Creature Decision"},
        {209, "WvW Objective Upgrades"}, {227, "Fractal"},           {242, "Item Stats Choice"},
        {272, "Map Layer Effect"},  {273, "Map Layer Switch"},       {387, "Creature Strength"},
        {402, "Step Effect List"},  {403, "Footprint List"},         {485, "Story Chapter"},
    };
    for (const auto& [type, name] : known) CHECK_EQ(content_type_text(type), std::string(name));
    for (const uint32_t guess : {135u, 205u, 258u, 357u, 417u}) CHECK(known_content_type_name(guess) == nullptr);
}

CM_TEST(content_object_store, the_type_names_are_whole) {
    const auto names = content_type_names();
    for (size_t i = 0; i < names.size(); ++i) {
        const std::string name = names[i].name;
        CHECK(!name.empty() && name.front() != ' ' && name.back() != ' ' && name.find("Type ") != 0);
        CHECK(find_content_type_name(names[i].type) == &names[i]);
        // Two types under one name could not be told apart in a list or a --type filter.
        for (size_t k = 0; k < i; ++k) CHECK(name != names[k].name);
    }
    // Every type whose objects have a name in the game's text has one here too.
    for (const auto& f : castlemist::cmap::text_name_fields()) CHECK(known_content_type_name(f.type) != nullptr);
}
