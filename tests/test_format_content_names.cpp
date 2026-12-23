/// @file
/// @brief Tests for the known-name table of content namespaces (content_names.h): a name
/// counts only when it hashes to a row's stored code under a verified parent.

#include "test_framework.h"

#include "castlemist/format/content_names.h"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

using namespace castlemist::cschema;

namespace {

// Gw2 > {Common > Item, World}: rows whose codes are the real hashes of those names.
std::vector<ContentNamespace> small_tree() {
    return {
        {mangle_name(u"Gw2"), 1, std::nullopt},
        {mangle_name(u"Gw2.Common"), 2, 0},
        {mangle_name(u"Gw2.World"), 2, 0},
        {mangle_name(u"Gw2.Common.Item"), 2, 1},
    };
}

} // namespace

CM_TEST(content_name_table, parses_names_and_refuses_a_malformed_table) {
    const auto good = parse_namespace_table("Gw2\nGw2.Common\r\n\nGw2.Strike Mission\nGw2.Common._Dialog");
    CHECK(good.has_value());
    if (good)
        CHECK(*good == (std::vector<std::u16string>{u"Gw2", u"Gw2.Common", u"Gw2.Strike Mission",
                                                    u"Gw2.Common._Dialog"}));
    CHECK(parse_namespace_table("").has_value());
    CHECK(parse_namespace_table("\n\n")->empty());

    for (const char* bad : {"Gw2..Common", "Gw2.Common.", ".Gw2", " Gw2", "Gw2.Common ", "Gw2. Common",
                            "Gw2.Tab\tName", "Gw2.Caf\xC3\xA9", "Gw2.Common\nGw2..Item\n"}) {
        CHECK_FALSE(parse_namespace_table(bad).has_value());
    }
    CHECK_FALSE(parse_namespace_table(std::string("Gw2\0.Common", 11)).has_value());
    CHECK(parse_namespace_table("Gw2." + std::string(64, 'a')).has_value());
    CHECK_FALSE(parse_namespace_table("Gw2." + std::string(65, 'a')).has_value());  // a segment is at most 64

    std::string long_name = "Gw2";
    while (long_name.size() + 61 <= 300) long_name += "." + std::string(60, 'a');
    CHECK(parse_namespace_table(long_name).has_value());
    CHECK_FALSE(parse_namespace_table(long_name + "." + std::string(60, 'a')).has_value());  // over 300 units

    std::string many;
    for (int i = 0; i < 100'000; ++i) many += "Gw2\n";
    CHECK(parse_namespace_table(many).has_value());
    CHECK_FALSE(parse_namespace_table(many + "Gw2\n").has_value());
}

CM_TEST(content_name_table, a_true_name_passes_and_a_near_miss_fails) {
    const auto rows = small_tree();
    // "Comon", "world" and "Items" are near misses. "Gw2.World.Item" is a real segment under
    // the wrong parent. "Gw2.Missing.Item" has no verified parent.
    const auto result = verify_namespace_names(
        rows, u"Gw2", {}, 0,
        "Gw2.Common\nGw2.Comon\nGw2.world\nGw2.Common.Item\nGw2.Common.Items\nGw2.World.Item\nGw2.Missing.Item\n");
    CHECK(result.names == (std::vector<std::u16string>{u"Gw2", u"Gw2.Common", u"", u"Gw2.Common.Item"}));
    CHECK_EQ(result.known_names, 2u);
    CHECK_FALSE(result.known_table_refused);
    CHECK_EQ(result.attempts, 0u);  // table names are outside the candidate budget
    CHECK(result.has_verified_child == (std::vector<bool>{true, true, false, false}));
    // Four names were hashed under Gw2 (two child codes), three under Gw2.Common (one).
    CHECK_EQ(result.expected_incidental_matches, (3 * 2 + 2 * 1) * 0x1p-30);
    CHECK_EQ(result.ambiguous_rows, 0u);
}

CM_TEST(content_name_table, a_name_needs_its_parent_verified_first) {
    // Gw2.Common's own row is missing its true code, so the true name of its child proves nothing.
    auto rows = small_tree();
    rows[1].name_code = u"AAAAA";
    const auto result = verify_namespace_names(rows, u"Gw2", {}, 0, "Gw2.Common\nGw2.Common.Item\nGw2.World\n");
    CHECK(result.names == (std::vector<std::u16string>{u"Gw2", u"", u"Gw2.World", u""}));
    // And nothing at all without the root.
    CHECK(verify_namespace_names(rows, u"GW2", {}, 0, "GW2.World\nGw2.World\n").names ==
          std::vector<std::u16string>(rows.size()));
}

CM_TEST(content_name_table, a_malformed_table_is_refused_whole) {
    const auto rows = small_tree();
    const std::vector<std::u16string> words{u"World"};
    const auto result = verify_namespace_names(rows, u"Gw2", words, 100, "Gw2.Common\nGw2.Common..Item\n");
    CHECK(result.known_table_refused);
    CHECK_EQ(result.known_names, 0u);
    // The good first line was not used either; the candidates still are.
    CHECK(result.names == (std::vector<std::u16string>{u"Gw2", u"", u"Gw2.World", u""}));
}

CM_TEST(content_name_table, works_beside_candidates_and_past_a_spent_budget) {
    const auto rows = small_tree();
    // The same spelling from both sides is one match, not an ambiguity.
    const std::vector<std::u16string> words{u"Common", u"World"};
    const auto both = verify_namespace_names(rows, u"Gw2", words, 100, "Gw2.Common\n");
    CHECK(both.names == (std::vector<std::u16string>{u"Gw2", u"Gw2.Common", u"Gw2.World", u""}));
    CHECK_EQ(both.ambiguous_rows, 0u);
    CHECK_EQ(both.known_names, 1u);

    // No budget for candidates: the table still names its rows, at every depth.
    const auto spent = verify_namespace_names(rows, u"Gw2", words, 1, "Gw2.Common\nGw2.Common.Item\n");
    CHECK(spent.attempt_budget_limited);
    CHECK_EQ(spent.attempts, 0u);
    CHECK(spent.names == (std::vector<std::u16string>{u"Gw2", u"Gw2.Common", u"", u"Gw2.Common.Item"}));

    // An empty table leaves the search as it was.
    const auto none = verify_namespace_names(rows, u"Gw2", words, 100, {});
    CHECK(none.names == (std::vector<std::u16string>{u"Gw2", u"Gw2.Common", u"Gw2.World", u""}));
    CHECK_EQ(none.known_names, 0u);
    CHECK_FALSE(none.known_table_refused);
}

CM_TEST(content_name_table, two_spellings_of_one_code_stay_blank) {
    // Word7895 and Word13644 share the code o4+6I under Gw2.
    const std::vector<ContentNamespace> rows{{u"PhM58", 1, std::nullopt}, {u"o4+6I", 2, 0}};
    const std::vector<std::u16string> words{u"Word13644"};
    const auto result = verify_namespace_names(rows, u"Gw2", words, 100, "Gw2.Word7895\n");
    CHECK(result.names[1].empty());
    CHECK_EQ(result.ambiguous_rows, 1u);
    CHECK(verify_namespace_names(rows, u"Gw2", {}, 0, "Gw2.Word7895\n").names[1] == u"Gw2.Word7895");
}

CM_TEST(content_name_table, the_shipped_table_is_well_formed) {
    const auto names = parse_namespace_table(known_namespace_table());
    CHECK(names.has_value());
    if (!names) return;
    CHECK(names->size() >= 4500);
    CHECK(std::is_sorted(names->begin(), names->end()));
    CHECK(std::adjacent_find(names->begin(), names->end()) == names->end());
    const std::set<std::u16string> all(names->begin(), names->end());
    CHECK(all.contains(u"Gw2"));
    CHECK(all.contains(u"Gw2.World"));
    CHECK(all.contains(u"Gw2.Common"));
    // Every name's parent is in the table too: no name can be orphaned.
    size_t orphans = 0;
    for (const auto& name : *names) {
        const size_t dot = name.rfind(u'.');
        if (dot == std::u16string::npos) CHECK(name == u"Gw2");
        else if (!all.contains(name.substr(0, dot))) ++orphans;
    }
    CHECK_EQ(orphans, 0u);
}

CM_TEST(content_name_table, names_by_code_uses_only_verified_rows) {
    auto rows = small_tree();
    rows.push_back({mangle_name(u"Gw2.Common.Item"), 2, 2});  // the same code again, under Gw2.World
    const auto by_code = known_namespace_names_by_code(rows);
    CHECK_EQ(by_code.size(), 3u);
    const auto name_of = [&](std::u16string_view full) {
        const std::u16string code = mangle_name(full);
        const auto it = by_code.find(std::string(code.begin(), code.end()));
        return it == by_code.end() ? std::string() : it->second;
    };
    CHECK_EQ(name_of(u"Gw2"), std::string("Gw2"));
    CHECK_EQ(name_of(u"Gw2.Common"), std::string("Gw2.Common"));
    CHECK_EQ(name_of(u"Gw2.World"), std::string("Gw2.World"));
    CHECK(name_of(u"Gw2.Common.Item").empty());  // two rows carry that code: neither is offered
}
