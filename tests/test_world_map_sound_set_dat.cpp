/// @file
/// @brief The Map window's sounds on a real Gw2.dat: Lion's Arch (map 191000) has burning torches and a
///        waterfall that loop, an ambience bed, and every file it names decodes. No sound is played.
///
/// Needs GW2_TEST_DAT, GW2_TEST_TEMPLATE and GW2_TEST_INDEX_DB (the content packs are found through
/// the index); skips without them.

#include "ripper_real_data.h"
#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_sound_set.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace cw = castlemist::world;

CM_TEST(map_sound_set_dat, lions_arch_is_heard) {
    const char* path = castlemist::test_ripper::real_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    CHECK(castlemist::db::open(std::filesystem::path(idx).wstring(), err));
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
    castlemist::db::close();
    CHECK(!bases.empty());

    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto tpl = castlemist::tpl::get_or_auto_load();
    CHECK(tpl != nullptr);
    if (!tpl || bases.empty()) return;
    const cw::WorldScene scene = cw::load_world(dat, 191000, *tpl);

    const auto t0 = std::chrono::steady_clock::now();
    CHECK(cw::read_map_sound_packs(dat, bases, 2, [] { return true; }).packs.empty());   // it can be given up
    const castlemist::cntc::PackSet packs = cw::read_map_sound_packs(dat, bases, 6);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    size_t bytes = 0, refs = 0;
    for (const auto& p : packs.packs) { bytes += p.content.size(); refs += p.file_refs.size(); }
    std::printf("  %zu packs in %.1f s, %zu KB kept, %zu file refs\n", packs.packs.size(), seconds, bytes / 1024, refs);
    CHECK(bytes < size_t(64) * 1024 * 1024);

    cw::MapDef def;
    cw::read_map_content(packs, scene, def);
    auto read = [&](uint32_t id) { return cw::read_file_bytes(dat, id).value_or(std::vector<uint8_t>()); };
    const cw::MapSoundSet set = cw::build_map_sound_set(scene, def, read, *tpl, cw::kAudioSettingsScript);
    std::printf("  %zu sounds, %zu spots, %zu bed sounds\n", set.sounds.size(), set.spots.size(), set.beds.size());

    int fires = 0, falls = 0;
    std::set<uint32_t> files;
    const cw::MapSoundSpot* torch = nullptr;
    for (const cw::MapSoundSpot& s : set.spots) {
        const cw::MapSoundDef& d = set.sounds[s.sound];
        const uint32_t model = scene.models[scene.props[s.prop].model].fileId;
        if (model == 72618 && d.name == "fire" && d.loop) { ++fires; torch = &s; }
        if (model == 1011430 && d.name == "riverfalls" && d.loop) ++falls;
        CHECK(d.maxRange > d.minRange);
        for (const auto& f : d.files) files.insert(f.fileId);
    }
    CHECK_EQ(fires, 12);
    CHECK_EQ(falls, 2);
    CHECK(!set.beds.empty());
    for (const cw::MapBedSound& b : set.beds) {
        const cw::MapSoundDef& d = set.sounds[b.sound];
        std::printf("  bed %s %s when %d underwater %d volume %.2f files %zu wait %.0f..%.0f\n", d.name.c_str(), d.loop ? "loop" : "now and then",
                    static_cast<int>(b.when), b.underwater, d.volume, d.files.size(), d.waitMin, d.waitMax);
        for (const auto& f : d.files) files.insert(f.fileId);
    }
    // At a torch the torch is heard first; far above the map nothing is.
    if (torch) {
        const float right[3] = {1, 0, 0}, high[3] = {torch->pos[0], torch->pos[1], torch->pos[2] - 100000};
        const auto near = cw::pick_heard_spots(set, torch->pos, right, {});
        CHECK(!near.empty() && near.size() <= 12);
        if (!near.empty()) CHECK_NEAR(near[0].metres, 0, 0.01);
        CHECK(cw::pick_heard_spots(set, high, right, {}).empty());
    }
    double longest = 0, total = 0;
    for (uint32_t id : files) {
        const std::vector<uint8_t> raw = read(id);
        castlemist::snd::Pcm pcm;
        bool ok = false;
        for (const auto& c : castlemist::audio::extract(raw.data(), raw.size()))
            if (!c.data.empty() && c.codec != castlemist::audio::CODEC_UNKNOWN) {
                ok = castlemist::snd::decode(c.data.data(), c.data.size(), pcm);
                break;
            }
        if (!ok) std::printf("  file %u does not decode\n", id);
        CHECK(ok);
        longest = std::max(longest, pcm.seconds());
        total += static_cast<double>(pcm.samples.size()) * 2 / 1048576;
    }
    std::printf("  %zu files, longest %.0f s, %.0f MB decoded\n", files.size(), longest, total);
}
