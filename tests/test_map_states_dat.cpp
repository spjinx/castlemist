/// @file
/// @brief What comes and goes on the maps of a real Gw2.dat (world/map_states.h): the counts of
///        docs/research/gw2-engine-map-drawing.md. Skips when the archive is missing.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/world/load_world.h"
#include "castlemist/world/map_states.h"
#include "castlemist/world/prop_places.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>

namespace cw = castlemist::world;

namespace {

Gw2Dat& archive() {
    static Gw2Dat dat;
    const char* path = castlemist::test::gate_data_free() ? nullptr : std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (dat.mft_data_list.empty()) load_dat_file(dat, path);
    castlemist::test::gw2::ensure_template();
    return dat;
}

struct Loaded {
    cw::WorldScene scene;
    cw::MapChoices choices;
};

Loaded load(uint32_t file) {
    Gw2Dat& dat = archive();
    Loaded m{cw::load_world(dat, file, *castlemist::tpl::get()), {}};
    m.choices = cw::map_choices(m.scene, cw::read_map_states(dat, 8));
    return m;
}

const cw::MapChoice* row(const cw::MapChoices& c, const std::string& code) {
    for (const cw::MapChoice& r : c.rows)
        if (r.code == code) return &r;
    return nullptr;
}

} // namespace

CM_TEST(map_states_dat, the_festivals_are_off_on_a_normal_day) {
    const auto t0 = std::chrono::steady_clock::now();
    const auto table = cw::read_map_states(archive(), 8);
    std::printf("    table read in %.2f s: %zu effects, %zu switches\n",
                std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), table->effects.size(), table->switches.size());
    CHECK(table->effects.size() >= 496 && table->switches.size() >= 159);
    // Props of each festival on two towns, as the note has them.
    const std::map<uint32_t, std::map<std::string, size_t>> want = {
        {191000, {{"G2iza.sO5Pp", 1905}, {"ZkHqR.tP5zD", 244}, {"ZkHqR.QC2U/", 70}}},
        {191265, {{"ZkHqR.tMoC0", 1078}, {"ZkHqR.05Wjn", 726}, {"ZkHqR.QC2U/", 183}, {"ZkHqR.YgFnj", 151}}},
        {198272, {{"ZkHqR.eEz3I", 48}}},
    };
    for (const auto& [file, festivals] : want) {
        const Loaded m = load(file);
        const cw::MapShown day = cw::show_normal_day(m.scene, m.choices);
        size_t rows = 0;
        for (const cw::MapChoice& r : m.choices.rows) rows += r.kind == cw::MapChoice::Kind::Festival;
        CHECK_EQ(rows, festivals.size());
        for (const auto& [code, props] : festivals) {
            const cw::MapChoice* r = row(m.choices, code);
            CHECK(r != nullptr);
            if (!r) continue;
            CHECK_EQ(r->props, props);
            size_t shown = 0, lit = 0;
            for (const uint32_t t : r->tags) {
                for (const uint32_t p : m.choices.tags[t].props) shown += day.shows(p);
                for (const uint32_t l : m.choices.tags[t].lamps) lit += day.lit(l);
            }
            CHECK_EQ(shown, size_t(0));
            CHECK_EQ(lit, size_t(0));
        }
    }
}

// Find a prop reads the prop list alone, not the map: it must come to the same day.
CM_TEST(map_states_dat, the_prop_list_alone_knows_what_is_there) {
    const Loaded m = load(191000);
    const cw::MapShown day = cw::show_normal_day(m.scene, m.choices);
    const cw::MapChoice* halloween = row(m.choices, "G2iza.sO5Pp");
    CHECK(halloween != nullptr);
    if (!halloween) return;
    const uint32_t prop = m.choices.tags[halloween->tags.front()].props.front();
    const std::vector<uint32_t> files{m.scene.models[m.scene.props[prop].model].fileId};
    const auto words = [&](Gw2Dat& dat, const cw::WorldScene& scene) {
        const cw::MapChoices c = cw::map_choices(scene, cw::read_map_states(dat, 8));
        const cw::MapShown s = cw::show_normal_day(scene, c);
        CHECK_EQ(c.rows.size(), m.choices.rows.size());
        CHECK(s.prop == day.prop);
        std::vector<std::string> out;
        for (size_t i = 0; i < scene.props.size(); ++i) out.push_back(s.shows(i) ? "" : "not now");
        return out;
    };
    const auto got = cw::read_prop_places(archive(), *castlemist::tpl::get(), 191000, files, words);
    CHECK(got.has_value());
    if (!got) return;
    const auto at = std::ranges::find(got->places, prop, &cw::PropPlace::prop);
    CHECK(at != got->places.end());
    if (at != got->places.end()) CHECK_EQ(at->state, std::string("not now"));
    // Flown to, it comes with its festival.
    cw::MapShown now = day;
    const int brought = cw::bring_prop(m.choices, prop, now);
    CHECK(brought >= 0 && m.choices.rows[static_cast<size_t>(brought)].code == "G2iza.sO5Pp");
    CHECK(now.shows(prop));
}

CM_TEST(map_states_dat, keeps_and_halls_stand_once) {
    // Alpine Borderlands: one of three styles; every prop's collision finds its prop.
    const Loaded keep = load(1918037);
    CHECK(!keep.choices.rows.empty() && !keep.choices.rows[0].members.empty());
    const cw::MapShown day = cw::show_normal_day(keep.scene, keep.choices);
    const size_t gone = static_cast<size_t>(std::count(day.prop.begin(), day.prop.end(), uint8_t(0)));
    std::printf("    Alpine Borderlands: %zu of %zu props are not there on a normal day\n", gone, day.prop.size());
    CHECK(gone >= 500 && gone <= 1000);

    const Loaded hall = load(1255378);   // Gilded Hollow
    bool done = false;
    for (const cw::MapChoice& r : hall.choices.rows)
        done = done || (r.states[static_cast<size_t>(r.start)].name == "Done" && r.states.size() == 4);
    CHECK(done);
    const cw::MapShown built = cw::show_normal_day(hall.scene, hall.choices);
    CHECK_EQ(built.areas.size(), size_t(4));   // the sound areas of its two halls

    for (const Loaded* m : {&keep, &hall}) {
        std::map<uint64_t, size_t> own;
        for (const cw::PropInstance& p : m->scene.props) ++own[p.own];
        size_t placed = 0, found = 0;
        for (const cw::CollisionInstance& c : m->scene.collision.instances)
            if (c.group == "prop") ++placed, found += own.count(c.token);
        std::printf("    %u: %zu of %zu prop hulls name a prop\n", m->scene.mapFileId, found, placed);
        CHECK(found * 100 >= placed * 99);
    }
}
