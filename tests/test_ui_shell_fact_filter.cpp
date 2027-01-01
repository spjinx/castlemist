/// @file
/// @brief The Filters panel (ui/shell_fact_filter.h): what fits a category, what the rows ask
///        for, and the list they leave.

#include "test_framework.h"

#include "castlemist/db/index_builder.h"
#include "castlemist/ui/shell_fact_filter.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <numeric>
#include <string>
#include <vector>

namespace shell = castlemist::ui::shell;
namespace db = castlemist::db;
using db::Fact;
using db::FactOp;

namespace {

shell::CatalogInput row(uint32_t base, const char* type, const char* container, bool geom, uint64_t size) {
    shell::CatalogInput e;
    e.base_id = base;
    e.type = type;
    e.container = container;
    e.magic = std::string(type) == "texture" ? "ATEX" : "";
    e.geom = geom;
    e.size = size;
    return e;
}

/// Models 1 to 5, pictures 6 and 7, and a sound.
std::shared_ptr<const shell::Catalog> sample() {
    std::vector<shell::CatalogInput> rows;
    for (uint32_t b = 1; b <= 5; ++b) rows.push_back(row(b, "packfile", "MODL", true, b * 1024));
    rows.push_back(row(6, "texture", "", false, 9000));
    rows.push_back(row(7, "texture", "", false, 100));
    rows.push_back(row(8, "packfile", "ASND", false, 50000));
    return shell::build_catalog(std::move(rows), {}, true);
}

/// Model 1 has 100 triangles, 2 has 200 and so on; 4 could not be read; 5 has clips alone.
std::shared_ptr<db::FactTable> facts() {
    auto t = std::make_shared<db::FactTable>();
    for (uint32_t b = 1; b <= 5; ++b) {
        db::ModelFactsClue m;
        if (b != 4) {
            m.meshes = b == 5 ? 0 : 1;
            m.triangles = b * 100;
            m.clips = b == 5 ? 9 : 0;
            m.imports = 0;
        }
        t->add_model(b, m);
    }
    t->add_picture(6, 2048, 1024, "DXT5");
    t->add_picture(7, 64, 64, "DXT1");
    t->finish();
    t->has_models = t->has_pictures = true;
    return t;
}

std::vector<uint32_t> bases(const shell::Catalog& c, const std::vector<uint32_t>& view) {
    std::vector<uint32_t> out;
    for (uint32_t r : view) out.push_back(c.base_id[r]);
    return out;
}
std::vector<uint32_t> all_rows(const shell::Catalog& c) {
    std::vector<uint32_t> v(c.rows());
    std::iota(v.begin(), v.end(), 0u);
    return v;
}
using Ids = std::vector<uint32_t>;

} // namespace

CM_TEST(shell_fact_filter, only_facts_of_the_category_are_offered) {
    const auto c = sample();
    shell::FactPanel p;
    p.set_place(c.get(), shell::node_by_path(*c, "Models"));
    CHECK(p.fits(Fact::Triangles) && p.fits(Fact::FileSize) && !p.fits(Fact::Width));
    p.set_place(c.get(), shell::node_by_path(*c, "Models / Meshes"));
    CHECK(p.fits(Fact::Triangles) && !p.fits(Fact::Width));
    p.set_place(c.get(), shell::node_by_path(*c, "Textures"));
    CHECK(!p.fits(Fact::Triangles) && p.fits(Fact::Width) && p.fits(Fact::Format));
    p.set_place(c.get(), shell::node_by_path(*c, "Sounds"));
    CHECK(p.offered() == std::vector<Fact>{Fact::FileSize});
    p.set_place(c.get(), 0);
    CHECK_EQ(p.offered().size(), db::kFacts);
    // Favorites holds files of every kind.
    p.set_place(c.get(), shell::node_by_path(*c, "Favorites"));
    CHECK_EQ(p.offered().size(), db::kFacts);
    const auto sorts = p.sorts();
    CHECK(std::find(sorts.begin(), sorts.end(), Fact::Triangles) != sorts.end());
    CHECK(std::find(sorts.begin(), sorts.end(), Fact::HasGlow) == sorts.end());
}

CM_TEST(shell_fact_filter, a_row_filters_once_it_has_a_value) {
    const auto c = sample();
    shell::FactPanel p;
    p.set_place(c.get(), shell::node_by_path(*c, "Models"));
    p.add();
    CHECK(p.rows().size() == 1 && p.rows()[0].fact == Fact::Triangles);
    CHECK_FALSE(p.query().any());
    CHECK_FALSE(p.rows()[0].bad());
    p.set_text(0, "lots");
    CHECK(p.rows()[0].bad());
    CHECK_FALSE(p.query().any());
    p.set_text(0, "50,000");
    CHECK(p.query().filters == (std::vector<db::FactFilter>{{Fact::Triangles, FactOp::AtLeast, 50000, {}}}));
    p.set_op(0, FactOp::AtMost);
    CHECK(p.query().filters[0].op == FactOp::AtMost);
    p.add();
    CHECK(p.rows()[1].fact == Fact::Vertices);   // not the same one twice
    p.set_fact(1, Fact::HasGlow);
    p.set_yes(1, false);
    CHECK_EQ(p.query().filters.size(), size_t{2});
    // Another fact starts without the old number.
    p.set_fact(0, Fact::Size);
    CHECK(p.rows()[0].text.empty());
    p.remove(0);
    CHECK(p.query().filters == (std::vector<db::FactFilter>{{Fact::HasGlow, FactOp::Is, 0, {}}}));
    // In another category the row rests, and comes back with its own.
    p.sort = Fact::Triangles;
    p.set_place(c.get(), shell::node_by_path(*c, "Textures"));
    CHECK_FALSE(p.query().any());
    p.set_place(c.get(), 0);
    CHECK(p.query().filters.size() == 1 && p.query().sort == Fact::Triangles);
    p.clear();
    CHECK(p.rows().empty() && !p.query().any());
}

CM_TEST(shell_fact_filter, the_list_keeps_what_fits_and_counts_what_was_not_read) {
    const auto c = sample();
    const auto t = facts();
    shell::FactQuery q;
    q.filters = {{Fact::Triangles, FactOp::AtLeast, 200, {}}};
    auto v = all_rows(*c);
    auto o = shell::apply_facts(*c, q, t, v);
    CHECK(bases(*c, v) == (Ids{2, 3}));
    CHECK_EQ(o.unread, size_t{1});
    CHECK(shell::fact_note(o, q) == "1 model could not be read.");
    CHECK(shell::matches_text(v.size()) == "2 matches");
    CHECK(shell::matches_text(1) == "1 match" && shell::matches_text(0) == "No matches" && shell::matches_text(1234) == "1,234 matches");
    // Only within the view it is given: the search and the category came first.
    v = {c->row_of_base.find(1)->second, c->row_of_base.find(3)->second};
    o = shell::apply_facts(*c, q, t, v);
    CHECK(bases(*c, v) == Ids{3});
    CHECK_EQ(o.unread, size_t{0});
    CHECK(shell::fact_note(o, q).empty());
    q.filters = {{Fact::FileSize, FactOp::AtLeast, 5, {}}};
    v = all_rows(*c);
    shell::apply_facts(*c, q, t, v);
    CHECK(bases(*c, v) == (Ids{5, 6, 8}));
}

CM_TEST(shell_fact_filter, sorting_puts_files_without_the_fact_last) {
    const auto c = sample();
    const auto t = facts();
    shell::FactQuery q;
    q.sort = Fact::Triangles;
    auto v = all_rows(*c);
    auto o = shell::apply_facts(*c, q, t, v);
    CHECK(o.column == Fact::Triangles);
    CHECK(bases(*c, v) == (Ids{3, 2, 1, 4, 5, 6, 7, 8}));
    q.most_first = false;
    v = all_rows(*c);
    shell::apply_facts(*c, q, t, v);
    CHECK(bases(*c, v) == (Ids{1, 2, 3, 4, 5, 6, 7, 8}));
}

CM_TEST(shell_fact_filter, an_old_index_says_it_needs_an_update) {
    const auto c = sample();
    auto t = facts();
    t->has_models = false;
    shell::FactQuery q;
    q.filters = {{Fact::Triangles, FactOp::AtLeast, 1, {}}};
    auto v = all_rows(*c);
    auto o = shell::apply_facts(*c, q, t, v);
    CHECK(o.stale && v.empty());
    CHECK(shell::fact_note(o, q).find("Update it once") != std::string::npos);
    // The other filters work.
    q.filters = {{Fact::Width, FactOp::AtLeast, 2048, {}}};
    v = all_rows(*c);
    o = shell::apply_facts(*c, q, t, v);
    CHECK(!o.stale && bases(*c, v) == Ids{6});
    // The order alone leaves the list as it is.
    q.filters.clear();
    q.sort = Fact::Triangles;
    v = all_rows(*c);
    o = shell::apply_facts(*c, q, t, v);
    CHECK(!o.column && v == all_rows(*c));
    CHECK(shell::fact_note(o, q).find("to sort by it") != std::string::npos);
    // Without an index nothing is claimed.
    q.sort.reset();
    q.filters = {{Fact::Width, FactOp::AtLeast, 1, {}}};
    o = shell::apply_facts(*c, q, nullptr, v);
    o.trouble = "There is no index yet.";
    CHECK(v.empty());
    CHECK(shell::fact_note(o, q) == "There is no index yet.");
}
