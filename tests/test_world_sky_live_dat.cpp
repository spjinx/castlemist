/// @file
/// @brief Real-data checks for the moving sky (castlemist/render/world_sky_live.h). Needs Gw2.dat only.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/exportgltf/sky_export.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/render/world_sky.h"
#include "castlemist/render/world_sky_live.h"
#include "castlemist/world/dat_read.h"

#include <array>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

using namespace castlemist::render;

namespace {

castlemist::exportgltf::sky::SkyInputs inputs_of(Gw2Dat& dat, uint32_t map) {
    const auto tpl = castlemist::tpl::get();
    const auto bytes = castlemist::world::read_file_bytes(dat, map);
    if (!tpl || !bytes) castlemist::test::fail(__FILE__, __LINE__, "map " + std::to_string(map) + " not read");
    castlemist::model::Extractor ex(*bytes, *tpl);
    castlemist::exportgltf::sky::SkyInputs in;
    in.sky = ex.parseMapSky();
    in.mapFileId = map;
    castlemist::exportgltf::sky::load_sky_textures(dat, *tpl, in, true, true);
    CHECK(in.decodeWarnings.empty());
    return in;
}

std::shared_ptr<const WorldSkyLive> sky_of(Gw2Dat& dat, uint32_t map) {
    std::vector<std::string> notes;
    return make_world_sky_live(inputs_of(dat, map), notes);
}

std::array<int, static_cast<size_t>(SkyLayerKind::Count)> kinds(const WorldSkyLive& s, int mode) {
    const float eye[3] = {0, 0, -500};
    std::array<int, static_cast<size_t>(SkyLayerKind::Count)> n{};
    for (const SkyLayer& l : s.layers(mode, 0, eye)) {
        ++n[static_cast<size_t>(l.kind)];
        CHECK(s.textures.count(l.textures[0]) != 0);
    }
    return n;
}

} // namespace

CM_TEST(world_sky_live_dat, known_maps) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto of = [](const auto& n, SkyLayerKind k) { return n[static_cast<size_t>(k)]; };

    // Enemy of My Enemy: a storm of flowing clouds and lightning.
    const auto storm = sky_of(dat, 1839188);
    CHECK(storm != nullptr);
    if (!storm) return;
    CHECK(storm->live[0] && storm->live[1] && storm->live[2]);
    CHECK(storm->runs[0] && storm->runs[1] && storm->runs[2]);
    const auto day = kinds(*storm, 0);
    CHECK(of(day, SkyLayerKind::Flow) >= 5);
    CHECK(of(day, SkyLayerKind::FlowCells) >= 3);
    CHECK(of(day, SkyLayerKind::Card) >= 5);
    CHECK(of(day, SkyLayerKind::Cloud) >= 1);

    // Queensdale: clouds slide, no card material, no flare.
    const auto fields = sky_of(dat, 192711);
    CHECK(fields != nullptr);
    if (!fields) return;
    CHECK(fields->runs[0]);
    CHECK_FALSE(fields->has_flares(0) || fields->has_flares(1));
    CHECK(of(kinds(*fields, 0), SkyLayerKind::Cloud) >= 1);

    // Draconis Mons: its own sky stands still, but the sun has a flare. None at dusk.
    const auto mons = sky_of(dat, 1682493);
    CHECK(mons != nullptr);
    if (!mons) return;
    CHECK_FALSE(mons->runs[0] || mons->runs[1] || mons->runs[2]);
    CHECK(mons->has_flares(0));
    CHECK_FALSE(mons->flares_run(0) || mons->has_flares(kWorldSkyDusk));
    // Some of its zones have a sky that moves: it runs there only.
    SkyPlace place;
    place.cards = place.clouds = {{nullptr, 1}};
    CHECK_FALSE(mons->runs_at(0, place));
    int moving = 0;
    for (const auto* z : mons->sky.shownZones()) {
        place.cards = place.clouds = {{z, 1}};
        moving += mons->runs_at(0, place);
    }
    CHECK(moving > 0);

    // Honor of the Waves: a still sky.
    if (const auto still = sky_of(dat, 276520)) CHECK_FALSE(still->runs[0] || still->runs[1] || still->runs[2]);
}

// A zone's own sky: Crystal Oasis has places with the other pair of pictures than its map, and a second kind of weather.
CM_TEST(world_sky_live_dat, zones_have_skies_of_their_own) {
    if (castlemist::test::gate_data_free()) SKIP_NO_DATA("needs Gw2.dat");
    const char* path = std::getenv("GW2_TEST_DAT");
    if (!path || !std::filesystem::exists(path)) SKIP_NO_DATA("set GW2_TEST_DAT");
    if (!castlemist::test::gw2::ensure_template()) SKIP_NO_DATA("no struct template (set GW2_TEST_TEMPLATE)");
    Gw2Dat dat;
    load_dat_file(dat, path);

    const auto in = inputs_of(dat, 1794574);
    CHECK(in.sky.hasPlaces());
    CHECK_FALSE(in.sky.params.flags & 1);
    int own = 0, cards = 0, clouds = 0, second = 0, other = 0;
    for (const auto* z : in.sky.shownZones()) {
        own += z->hasSky;
        cards += z->hasCards;
        clouds += z->hasClouds;
        second += in.sky.secondOf(*z) != nullptr;
        other += z->hasSky && (z->params.flags & 1);
        CHECK(z->hasCards || z->cards.empty());
        CHECK(z->hasClouds || z->clouds.empty());
    }
    CHECK(own > 0 && cards > 0 && clouds > 0 && second > 0 && other > 0);

    // Every picture a place can show is made, each once.
    std::vector<std::string> notes;
    const auto live = make_world_sky_live(in, notes);
    CHECK(live != nullptr);
    if (!live) return;
    int sets = 0;
    for (const WorldSkyImage& i : bake_world_sky_live(in, 64, notes, live.get())) {
        CHECK_EQ(sets & i.sets, 0);
        CHECK(i.bare && i.width == 64);
        sets |= i.sets;
    }
    CHECK_EQ(sets & 15, 15);
    // And every texture of a zone's cards and clouds is there.
    for (const auto* z : in.sky.shownZones())
        for (const auto& c : z->clouds)
            if (c.texture && c.attributes.size() >= 2) CHECK(live->textures.count(c.texture) != 0);
}
