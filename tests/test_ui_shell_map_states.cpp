/// @file
/// @brief The rows of the Map window's list "What is on the map" (castlemist/ui/shell_map_states.h).

#include "test_framework.h"

#include "castlemist/ui/shell_map_states.h"

namespace cw = castlemist::world;
namespace shell = castlemist::ui::shell;

namespace {

cw::MapChoice choice(cw::MapChoice::Kind kind, const char* name, std::vector<const char*> states, size_t props, size_t lamps, int start) {
    cw::MapChoice c;
    c.kind = kind;
    c.name = name;
    c.hint = std::string("Code ") + name;
    for (const char* s : states) c.states.push_back({s, 0});
    c.props = props;
    c.lamps = lamps;
    c.start = start;
    return c;
}

/// A town of three props: a festival, two buildings and the row that sets both.
struct Town {
    cw::MapChoices c;
    cw::MapShown s;
    Town() {
        using K = cw::MapChoice::Kind;
        c.rows = {choice(K::Festival, "Halloween", {"Off", "On"}, 2204, 1, 0), choice(K::Version, "All buildings", {"Version 1", "Version 2", "Version 3"}, 2, 0, 0),
                  choice(K::Version, "Building 1", {"Version 1", "Version 2", "Version 3"}, 1, 0, 0), choice(K::Light, "Lights 1", {"Off", "On"}, 0, 2, 1)};
        c.rows[1].members = {2};
        s.prop = {1, 0, 1};
        s.picked = {0, 0, 0, 1};
    }
    shell::MapStateList list() const { return shell::map_state_rows(c, s); }
};

} // namespace

CM_TEST(shell_map_states, rows_stand_under_their_headings) {
    const Town t;
    const shell::MapStateList l = t.list();
    std::string names;
    for (const auto& r : l.rows) names += (r.row < 0 ? "[" + r.name + "]" : r.name) + ";";
    CHECK_EQ(names, std::string("[Festivals];Halloween;[Versions];All buildings;Building 1;[Lights];Lights 1;"));
    if (l.rows.size() != 7) return;
    CHECK_EQ(l.rows[1].note, std::string("2,204 props, 1 lamp group"));
    CHECK_EQ(l.rows[4].note, std::string("1 prop"));
    CHECK_EQ(l.rows[6].note, std::string("2 lamp groups"));
    CHECK_EQ(l.rows[1].hint, std::string("Code Halloween"));
    CHECK_EQ(l.rows[6].row, 3);
    CHECK_EQ(l.rows[6].state, 1);
    CHECK_EQ(l.summary, std::string("2 of 3 props are there"));
}

CM_TEST(shell_map_states, a_normal_day_and_everything) {
    Town t;
    CHECK(t.list().normal_day && !t.list().everything);
    t.s.picked[0] = 1;
    CHECK(!t.list().normal_day && !t.list().everything);
    t.s.picked = {-1, 0, -1, -1};   // the row that sets others does not count
    CHECK(!t.list().normal_day && t.list().everything);
    t.s.prop = {1, 1, 1};
    CHECK_EQ(t.list().summary, std::string("All 3 props are there"));
}
