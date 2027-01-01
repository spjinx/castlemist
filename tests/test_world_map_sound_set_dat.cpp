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
#include "castlemist/world/script_start.h"
#include "castlemist/world/sound_choice.h"
#include "castlemist/world/sound_walls.h"
#include "castlemist/world/walk.h"
#include "castlemist/world/water_body.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <random>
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
        CHECK(!d.byDistance.points.empty() && d.byDistance.points.back().second <= 0.05f);
        for (const auto& f : d.files) files.insert(f.fileId);
    }
    // What the sounds say of themselves, and what the water does to them.
    size_t many = 0, drawn = 0, soft = 0, dull = 0;
    for (const cw::MapSoundDef& d : set.sounds) {
        many += d.files.size() > 4;
        drawn += d.volumeLeast < 1;
        soft += d.fadeIn > 0 || d.fadeOut > 0;
        dull += d.waterDull > 0;
        CHECK(d.volumeLeast >= 0 && d.volumeLeast <= 1 && d.waterGain > 0 && d.waterGain <= 1);
    }
    std::printf("  of %zu sounds: %zu have more than 4 files, %zu draw their volume, %zu fade by their own times, %zu get dull under water\n",
                set.sounds.size(), many, drawn, soft, dull);
    CHECK(drawn > 0 && soft > 0 && dull > 0);
    CHECK_EQ(set.waterIn, 1.5f);
    CHECK_EQ(set.waterOut, 1.5f);
    CHECK_EQ(fires, 12);
    CHECK_EQ(falls, 2);
    CHECK(!set.beds.empty());
    for (const cw::MapBedSound& b : set.beds) {
        const cw::MapSoundDef& d = set.sounds[b.sound];
        std::printf("  bed %s %s when %d underwater %d volume %.2f noon %.2f midnight %.2f files %zu wait %.0f..%.0f\n", d.name.c_str(), d.loop ? "loop" : "now and then",
                    static_cast<int>(b.when), b.underwater, d.volume, d.byHour.at(12), d.byHour.at(0), d.files.size(), d.waitMin, d.waitMax);
        for (const auto& f : d.files) files.insert(f.fileId);
    }
    // At a torch the torch is heard first; far above the map nothing is.
    if (torch) {
        const float right[3] = {1, 0, 0}, ahead[3] = {0, 1, 0}, high[3] = {torch->pos[0], torch->pos[1], torch->pos[2] - 100000};
        const auto near = cw::hear_spots(set, torch->pos, right, ahead, 12);
        CHECK(!near.empty());
        if (!near.empty()) CHECK_NEAR(near[0].away, 0, 0.01);
        CHECK(cw::hear_spots(set, high, right, ahead, 12).empty());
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

CM_TEST(map_sound_set_dat, the_sound_areas_of_the_archive) {
    const char* path = castlemist::test_ripper::real_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    CHECK(castlemist::db::open(std::filesystem::path(idx).wstring(), err));
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
    castlemist::db::close();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl || bases.empty()) { CHECK(false); return; }
    auto read = [&](uint32_t id) { return cw::read_file_bytes(dat, id).value_or(std::vector<uint8_t>()); };

    using Clock = std::chrono::steady_clock;
    auto since = [](Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); };
    auto t0 = Clock::now();
    cw::SoundAreaTable table;
    const castlemist::cntc::PackSet packs = cw::read_map_sound_packs(dat, bases, 6, {}, &table);
    size_t regions = 0, sources = 0, named = 0, off = 0, kinds[2][5] = {};
    std::set<uint32_t> scripts[2];
    for (const auto& [folder, list] : table.maps)
        for (const cw::SoundArea& a : list) {
            ++(a.region ? regions : sources);
            ++kinds[a.region][static_cast<int>(a.shape.kind)];
            named += !a.name.empty();
            off += a.offAtStart;
            for (const uint32_t id : {a.script, a.inside})
                if (id) scripts[a.region].insert(id);
            for (const cw::SoundAreaExtra& x : a.extras)
                if (x.script) scripts[a.region].insert(x.script);
        }
    std::printf("  %zu maps, %zu sources, %zu regions, %zu off, %zu named, %zu lost, in %.1f s\n", table.maps.size(), sources, regions, off, named,
                table.lost, since(t0));
    for (const auto& k : kinds) std::printf("  cylinder %zu point %zu prism %zu sphere %zu tube %zu\n", k[0], k[1], k[2], k[3], k[4]);
    CHECK(table.maps.size() > 900 && sources > 25000 && regions > 14000 && named > 0);
    CHECK_EQ(table.lost, 0u);
    std::set<uint32_t> mapFiles;
    const std::vector<uint32_t>& files = packs.shared_file_refs();
    for (const auto& p : packs.packs)
        for (const auto& o : p.objects)
            for (const auto& [field, slot] : o.files)
                if (o.type == cw::kMapObjectType && field == 0x68 && slot < files.size() && files[slot]) mapFiles.insert(files[slot]);
    size_t with = 0;
    for (const uint32_t m : mapFiles) with += cw::sound_areas_of(table, packs, m) != nullptr;
    std::printf("  %zu of %zu map files have areas\n", with, mapFiles.size());
    CHECK(with > 250);
    CHECK(cw::sound_areas_of(table, packs, 191001) == nullptr);

    // What their scripts play once they are started, by their own programs.
    for (const int region : {0, 1}) {
        t0 = Clock::now();
        size_t silent = 0, day = 0, night = 0, both = 0, loops = 0, slowest = 0;
        for (const uint32_t id : scripts[region]) {
            std::vector<cw::StartedSound> got;
            try {
                got = cw::started_sounds(cw::read_script_programs(read(id), read, *tpl), id, [](uint32_t, uint32_t) { return false; });
            } catch (const std::exception&) {}
            silent += got.empty();
            for (const cw::StartedSound& s : got) {
                ++(s.day && s.night ? both : s.day ? day : night);
                loops += s.every == 0;
                slowest = std::max(slowest, static_cast<size_t>(s.every));
            }
        }
        std::printf("  %zu %s scripts: %zu silent, sounds: %zu day, %zu night, %zu both, %zu loops, in %.1f s\n", scripts[region].size(),
                    region ? "region" : "source", silent, day, night, both, loops, since(t0));
        CHECK(day > 0 && night > 0 && both > 0 && silent * 2 < scripts[region].size());
    }

    // Queensdale, Lion's Arch, the map with the most areas, and one with many caves that echo.
    for (const uint32_t map : {192711u, 191000u, 3414888u, 2004704u}) {
        const std::vector<cw::SoundArea>* areas = cw::sound_areas_of(table, packs, map);
        CHECK(areas != nullptr);
        if (!areas) continue;
        const cw::WorldScene scene = cw::load_world(dat, map, *tpl);
        cw::MapDef def;
        cw::read_map_content(packs, scene, def);
        t0 = Clock::now();
        const cw::MapSoundSet set = cw::build_map_sound_set(scene, def, read, *tpl, cw::kAudioSettingsScript, {}, areas);
        const double built = since(t0);

        // They lie on this map's ground, so they are this map's.
        float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
        size_t ground = 0, covered = 0;
        for (const auto& c : scene.terrain.chunks) {
            for (int k = 0; k < 2; ++k) lo[k] = std::min(lo[k], c.rect[k]), hi[k] = std::max(hi[k], c.rect[2 + k]);
            if (c.heights.empty()) continue;
            const float p[3] = {(c.rect[0] + c.rect[2]) / 2, (c.rect[1] + c.rect[3]) / 2, c.heights[c.heights.size() / 2] - 60};
            ++ground;
            covered += cw::mix_sound_areas(set.areas, p, false, false).in >= 0;
        }
        size_t on = 0;
        std::vector<std::array<float, 3>> places;
        for (const cw::SoundArea& a : *areas) {
            const float* p = a.shape.points.empty() ? a.shape.pos : a.shape.points.data();
            on += p[0] >= lo[0] && p[0] <= hi[0] && p[1] >= lo[1] && p[1] <= hi[1];
            places.push_back({p[0], p[1], a.shape.kind == cw::SoundAreaShape::Kind::Prism ? (a.shape.low + a.shape.high) / 2 : a.shape.pos[2]});
        }
        // Walk from one to the next, as the window does ten times a second.
        const float right[3] = {1, 0, 0}, ahead[3] = {0, 1, 0};
        cw::AreaListener l;
        size_t inside = 0, heardSources = 0, quietMap = 0, heardBeds[2] = {0, 0}, mostBeds = 0;
        t0 = Clock::now();
        for (const auto& p : places) {
            for (int i = 0; i < 20; ++i) l.step(set, p.data(), false, 0.1f);
            inside += l.in() >= 0;
            for (const int night : {0, 1}) {
                const size_t n = l.beds(set, night ? cw::kSoundNightHour : cw::kSoundDayHour, 1000).size();
                heardBeds[night] += n;
                mostBeds = std::max(mostBeds, n);
            }
            quietMap += l.map() < 0.01f;
            heardSources += cw::hear_sources(set, p.data(), right, ahead, 12, false).size();
        }
        const double n = static_cast<double>(places.size());
        std::printf("  map %u: %zu areas (%zu on its ground), %zu region sounds, %zu source sounds, %zu scripts unread, %zu indoor shapes, built in %.1f s\n",
                    map, areas->size(), on, set.areaBeds.size(), set.sources.size(), set.unread, set.indoors.size(), built);
        std::printf("    %zu of %zu ground chunks are in an area; at their places %zu are in one, the map's own sound is silent at %zu\n", covered, ground,
                    inside, quietMap);
        const auto echoes = std::count_if(set.areaRooms.begin(), set.areaRooms.end(), [](int room) { return room >= 0; });
        std::printf("    %td areas turn on an echo\n", echoes);
        CHECK_EQ(echoes > 20, map == 2004704);
        std::printf("    region sounds there: %.1f by day, %.1f by night, at most %zu; source sounds %.1f; %.3f ms a step\n",
                    static_cast<double>(heardBeds[0]) / n, static_cast<double>(heardBeds[1]) / n, mostBeds, static_cast<double>(heardSources) / n, since(t0) * 1000 / (20 * n));
        CHECK(on * 100 >= areas->size() * 95);
        CHECK(!set.areaBeds.empty() && !set.sources.empty());
        CHECK(inside > 0 && heardBeds[0] > 0 && heardBeds[1] > 0 && heardSources > 0);
        // What it plays decodes: a few of them, the whole takes long.
        std::set<uint32_t> seen;
        for (const cw::MapAreaBed& b : set.areaBeds)
            for (const auto& f : set.sounds[b.bed.sound].files) {
                if (seen.size() >= 12 || !seen.insert(f.fileId).second) continue;
                const std::vector<uint8_t> raw = read(f.fileId);
                castlemist::snd::Pcm pcm;
                bool ok = false;
                for (const auto& c : castlemist::audio::extract(raw.data(), raw.size()))
                    if (!c.data.empty() && c.codec != castlemist::audio::CODEC_UNKNOWN) {
                        ok = castlemist::snd::decode(c.data.data(), c.data.size(), pcm);
                        break;
                    }
                if (!ok) std::printf("    file %u does not decode\n", f.fileId);
                CHECK(ok);
            }
    }
}

namespace {

/// One sound that reaches a listener, from any list of a map.
struct Reaches {
    uint64_t key = 0;
    int list = 0;                   ///< 0 a prop, 1 a source, 2 the map's own, 3 an area's
    uint32_t sound = 0, prop = UINT32_MAX;
    cw::HeardSpot at;
};

const float kRight[3] = {1, 0, 0}, kAhead[3] = {0, 1, 0};

std::vector<Reaches> all_that_reach(const cw::MapSoundSet& set, const float ear[3]) {
    std::vector<Reaches> out;
    cw::AreaListener area;
    area.step(set, ear, false, 0.1f);
    for (const cw::HeardSpot& h : cw::hear_spots(set, ear, kRight, kAhead, 12)) out.push_back({h.spot, 0, set.spots[h.spot].sound, set.spots[h.spot].prop, h});
    for (const cw::HeardSpot& h : cw::hear_sources(set, ear, kRight, kAhead, 12, false)) out.push_back({uint64_t(1) << 32 | h.spot, 1, set.sources[h.spot].sound, UINT32_MAX, h});
    const auto bed = [&](int list, const cw::HeardBed& b, uint32_t sound, float level) {
        Reaches r{uint64_t(list) << 32 | b.bed, list, sound};
        r.at.gain = b.gain * level;
        if (r.at.gain > 0.001f) out.push_back(r);
    };
    for (const cw::HeardBed& b : cw::pick_heard_beds(set, 12, false)) bed(2, b, set.beds[b.bed].sound, area.map());
    for (const cw::HeardBed& b : area.beds(set, 12, 1000)) bed(3, b, set.areaBeds[b.bed].bed.sound, 1);
    return out;
}

/// What the rule before this one played: the nearest twelve props, four places of a sound; the nearest eight sources, two of a
/// sound; and every background sound.
std::set<uint64_t> nearest_rule(const std::vector<Reaches>& all) {
    std::set<uint64_t> out;
    size_t n[2] = {0, 0};
    std::map<uint32_t, size_t> of[2];
    for (const Reaches& r : all) {
        if (r.list < 2 && (n[r.list] >= (r.list ? 8u : 12u) || of[r.list][r.sound] >= (r.list ? 2u : 4u))) continue;
        if (r.list < 2) ++n[r.list], ++of[r.list][r.sound];
        out.insert(r.key);
    }
    return out;
}

} // namespace

// Who plays in two cities, on the map with the most sounding props, on that where most reaches one place, and on the one with
// the most collision; and what the rays cost there.
CM_TEST(map_sound_set_dat, the_loudest_play_and_none_flickers) {
    const char* path = castlemist::test_ripper::real_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    CHECK(castlemist::db::open(std::filesystem::path(idx).wstring(), err));
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
    castlemist::db::close();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl || bases.empty()) { CHECK(false); return; }
    auto read = [&](uint32_t id) { return cw::read_file_bytes(dat, id).value_or(std::vector<uint8_t>()); };
    cw::SoundAreaTable table;
    const castlemist::cntc::PackSet packs = cw::read_map_sound_packs(dat, bases, 6, {}, &table);
    using Clock = std::chrono::steady_clock;
    const auto ms = [](Clock::time_point t) { return std::chrono::duration<double, std::milli>(Clock::now() - t).count(); };

    for (const uint32_t map : {191000u, 191265u, 520479u, 2645519u, 3316196u}) {
        const cw::WorldScene scene = cw::load_world(dat, map, *tpl);
        cw::MapDef def;
        cw::read_map_content(packs, scene, def);
        const std::vector<cw::SoundArea>* areas = cw::sound_areas_of(table, packs, map);
        const cw::MapSoundSet set = cw::build_map_sound_set(scene, def, read, *tpl, cw::kAudioSettingsScript, {}, areas);
        const cw::CollisionIndex index = cw::CollisionIndex::build(scene, true);
        cw::WaterBody water;
        water.set(scene.water);
        size_t dull = 0, thin = 0, wide = 0, open = 0, rows = 0;
        using By = cw::MapSoundDriven::By;
        for (const cw::MapSoundDef& d : set.sounds) {
            dull += d.dull.by != By::Nothing || d.dull.usual > 0;
            thin += d.thin.by != By::Nothing || d.thin.usual > 0;
            wide += d.around.by != By::Nothing || d.around.usual > 0;
            open += d.passesWalls;
            rows += d.joinMetres > 0;
        }
        std::printf("  map %u: %zu sounds, %zu props, %zu sources; %zu get dull, %zu thin, %zu wide, %zu pass through walls, %zu are rows\n", map, set.sounds.size(),
                    set.spots.size(), set.sources.size(), dull, thin, wide, open, rows);
        CHECK(dull > 0 && thin > 0 && wide > 0);

        // The place where most reaches the ear, and eight others.
        std::vector<std::array<float, 3>> places, ears(1);
        for (size_t i = 0; i < set.spots.size(); ++i) places.push_back({set.spots[i].pos[0], set.spots[i].pos[1], set.spots[i].pos[2] - 70});
        for (const cw::SoundArea& a : areas ? *areas : std::vector<cw::SoundArea>()) {
            const float* p = a.shape.points.empty() ? a.shape.pos : a.shape.points.data();
            places.push_back({p[0], p[1], a.shape.kind == cw::SoundAreaShape::Kind::Prism ? (a.shape.low + a.shape.high) / 2 : a.shape.pos[2]});
        }
        size_t most = 0;
        for (const auto& p : places)
            if (const size_t n = all_that_reach(set, p.data()).size(); n > most) most = n, ears[0] = p;
        std::minstd_rand random(7);
        for (int i = 0; i < 8; ++i) ears.push_back(places[random() % places.size()]);

        size_t before = 0, now = 0, lostBefore = 0, lostNow = 0, fluttered = 0;
        double castAll = 0, castWorst = 0, pickAll = 0, raysAll = 0;
        constexpr int kSteps = 200;   // twenty seconds on one place
        for (size_t e = 0; e < ears.size(); ++e) {
            const float* ear = ears[e].data();
            cw::SoundChoice choice;
            cw::SoundWalls walls{cw::PropHulls(scene)};
            std::vector<Reaches> all;
            std::map<uint64_t, bool> was;
            size_t swaps = 0, plays = 0;
            for (int i = 0; i < kSteps; ++i) {
                auto t = Clock::now();
                all = all_that_reach(set, ear);
                std::vector<cw::SoundAsk> asks;
                for (const Reaches& r : all) asks.push_back({r.key, r.sound, r.at.gain});
                choice.step(set, asks, 0.1f);
                pickAll += ms(t);
                std::vector<cw::WallTarget> targets;
                plays = 0;
                for (const Reaches& r : all) {
                    const bool on = choice.plays(r.key);
                    plays += on;
                    if (const auto it = was.find(r.key); it != was.end() && it->second != on) ++swaps;
                    was[r.key] = on;
                    if (on && r.list < 2) targets.push_back({r.key, {r.at.pos[0], r.at.pos[1], r.at.pos[2]}, r.prop, !set.sounds[r.sound].passesWalls});
                }
                const std::map<uint64_t, float> last = walls.dull();
                t = Clock::now();
                walls.step(&index, set.indoors, &water, ear, targets, cw::kWallMs);
                const double took = ms(t);
                castAll += took;
                castWorst = std::max(castWorst, took);
                raysAll += static_cast<double>(walls.rays());
                for (const cw::WallTarget& w : targets) {
                    const auto a = last.find(w.key), b = walls.dull().find(w.key);
                    fluttered += i > 20 && std::fabs((a == last.end() ? 0 : a->second) - (b == walls.dull().end() ? 0 : b->second)) > 0.25f;
                }
            }
            CHECK_EQ(swaps, size_t(0));   // who stands still hears the same ones
            const std::set<uint64_t> old = nearest_rule(all);
            std::vector<Reaches> loud = all;
            std::stable_sort(loud.begin(), loud.end(), [](const auto& a, const auto& b) { return a.at.gain > b.at.gain; });
            loud.resize(std::min<size_t>(loud.size(), 20));
            for (const Reaches& r : loud) lostBefore += !old.count(r.key), lostNow += !choice.plays(r.key);
            before += old.size();
            now += plays;
            if (e) continue;
            size_t lost[2] = {0, 0};
            for (const Reaches& r : loud) lost[0] += !old.count(r.key), lost[1] += !choice.plays(r.key);
            std::printf("    the fullest place: %zu reach the ear. Before %zu played, %zu of the 20 loudest did not. Now %zu play, %zu do not; %zu are behind walls\n",
                        all.size(), old.size(), lost[0], plays, lost[1], walls.dull().size());
            for (const Reaches& r : all) {
                const bool a = old.count(r.key), b = choice.plays(r.key);
                if (a != b)
                    std::printf("      %s %-14s %-10s %5.1f m, loud %.2f\n", b ? "+" : "-", set.sounds[r.sound].name.c_str(), set.kinds[set.sounds[r.sound].kind].name.c_str(),
                                static_cast<double>(r.at.away), static_cast<double>(r.at.gain));
            }
        }
        const double n = static_cast<double>(ears.size()) * kSteps;
        std::printf("    nine places: before %zu played and %zu loud ones did not, now %zu and %zu; choice %.3f ms, rays %.1f in %.3f ms (worst %.2f), %zu jumps\n",
                    before, lostBefore, now, lostNow, pickAll / n, raysAll / n, castAll / n, castWorst, fluttered);
        CHECK(lostNow <= lostBefore);
        CHECK(castAll / n < 30);   // on a thread of its own, ten times a second
    }
}
