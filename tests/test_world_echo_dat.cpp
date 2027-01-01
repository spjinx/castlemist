/// @file
/// @brief The game's echoes on a real Gw2.dat: the numbers of the audio settings, the scripts that turn
///        one on, what the surfaces of a map are made of, and the echo of places in Lion's Arch. Then a
///        real sound through each echo, checked by its samples. No sound is played.
///
/// Needs GW2_TEST_DAT and GW2_TEST_TEMPLATE; the beds also GW2_TEST_INDEX_DB. Skips without them.

#include "ripper_real_data.h"
#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/echo_settings.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/reverb.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/echo_scan.h"
#include "castlemist/world/frame.h"
#include "castlemist/world/load_world.h"
#include "castlemist/world/map_sound_set.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace cw = castlemist::world;
namespace ex = castlemist::extract;

namespace {

struct Archive {
    Gw2Dat dat;
    std::shared_ptr<const nlohmann::json> tpl;
    std::vector<uint8_t> read(uint32_t id) { return cw::read_file_bytes(dat, id).value_or(std::vector<uint8_t>()); }
};

const ex::EchoRoom* room(const ex::EchoSettings& e, const char* label) {
    for (const ex::EchoRoom& r : e.rooms)
        if (r.label == label) return &r;
    return nullptr;
}

} // namespace

CM_TEST(echo_dat, the_settings_hold_the_games_echoes) {
    Archive a;
    load_dat_file(a.dat, castlemist::test_ripper::real_dat());
    a.tpl = castlemist::tpl::get_or_auto_load();
    CHECK(a.tpl != nullptr);
    if (!a.tpl) return;
    const std::vector<uint8_t> bytes = a.read(ex::kAudioSettingsFile);
    const ex::EchoSettings e = ex::read_echo_settings(bytes, *a.tpl);
    CHECK(e.ok);
    CHECK_EQ(e.rooms.size(), size_t(11));
    CHECK_EQ(e.materials.size(), size_t(22));
    CHECK_EQ(e.busses.size(), size_t(5));
    CHECK_EQ(e.categories.size(), size_t(30));
    for (const ex::EchoRoom& r : e.rooms) {
        std::printf("  %-10s %-12s %s\n", r.label.c_str(), r.title.c_str(), ex::echo_words(r.numbers).c_str());
        CHECK(r.title != r.label);   // each has a plain word
    }
    // Two of them against the numbers read by hand off the file.
    if (const ex::EchoRoom* cave = room(e, "cavea")) {
        CHECK_NEAR(cave->numbers.decayTime, 2.53, 1e-4);
        CHECK_NEAR(cave->numbers.decayHFRatio, 0.5, 1e-5);
        CHECK_NEAR(cave->numbers.referenceHF, 4000, 1e-2);
    } else CHECK(false);
    // "underwtr" is the I3DL2 "generic" preset but for its decay time.
    if (const ex::EchoRoom* u = room(e, "underwtr")) {
        castlemist::audio::ReverbNumbers generic;
        generic.decayTime = 1.0f;
        generic.echoDelay = u->numbers.echoDelay;
        generic.echoDecayRatio = u->numbers.echoDecayRatio;
        generic.echoWetMix = u->numbers.echoWetMix;
        CHECK(u->numbers == generic);
    } else CHECK(false);
    std::map<std::string, float> far;
    for (const ex::EchoCategory& c : e.categories) {
        far[c.label] = e.send(c.name, {}, 1000);
        std::printf("  %-12s room %6.0f mB  near %.2f  far %.2f\n", c.label.c_str(), c.room, e.send(c.name, {}, 0), far[c.label]);
    }
    CHECK_NEAR(far["music"], 0, 1e-6);
    CHECK_NEAR(far["ui"], 0, 1e-6);
    CHECK(far["ambient"] > 0.3f && far["propmed"] > 0.3f);

    // Scripts that turn an echo on, by their files.
    for (const auto& [file, label] : {std::pair<uint32_t, const char*>{831545, "outdoors"}, {1188016, "cavea"}, {1757684, "dome"},
                                      {1757683, "canyon"}, {155743, "citya"}, {3186772, "nayos"}, {42914, "cinematics"}, {155349, "foresta"}}) {
        const ex::SoundScriptView v = ex::read_sound_script(a.read(file), *a.tpl);
        CHECK(v.ok);
        const ex::EchoRoom* r = e.room(v.reverbOverride);
        const std::string got = r ? r->label : ex::script_token_label(v.reverbOverride);
        CHECK_EQ(got, std::string(label));
    }

    // A real sound through every echo: it stays in range, gets longer, and is louder after its end than before.
    std::vector<uint8_t> audio;
    const std::vector<uint8_t> file = a.read(13227);
    castlemist::snd::Pcm dry;
    CHECK(ex::read_sound_file(file.data(), file.size(), &audio).found);
    CHECK(castlemist::snd::decode(audio.data(), audio.size(), dry));
    for (const ex::EchoRoom& r : e.rooms) {
        castlemist::snd::Pcm wet = dry;
        CHECK(castlemist::snd::apply_reverb(wet, r.numbers, 0.4f));
        double tail = 0;
        const size_t end = dry.samples.size() / dry.channels, frames = wet.samples.size() / 2;
        for (size_t i = end; i < std::min(frames, end + wet.sampleRate / 20); ++i) tail += std::abs(static_cast<double>(wet.samples[i * 2]));
        tail /= wet.sampleRate / 20.0;
        std::printf("  %-10s %.2f s -> %.2f s, the first 50 ms after the end: %.0f\n", r.label.c_str(), dry.seconds(), wet.seconds(), tail);
        CHECK(wet.seconds() > dry.seconds());
    }
}

CM_TEST(echo_dat, lions_arch_echoes_by_place) {
    Archive a;
    load_dat_file(a.dat, castlemist::test_ripper::real_dat());
    a.tpl = castlemist::tpl::get_or_auto_load();
    CHECK(a.tpl != nullptr);
    if (!a.tpl) return;
    const cw::WorldScene scene = cw::load_world(a.dat, 191000, *a.tpl);
    // Every surface number of the hulls is one of the map's attributes, or none.
    const size_t kinds = scene.extras.surfaces.attributes.size();
    size_t whole = 0, each = 0, none = 0, wrong = 0;
    for (const cw::CollisionMesh& m : scene.collision.meshes) {
        (m.surfaces.size() == 1 ? whole : each) += !m.surfaces.empty();
        CHECK(m.surfaces.size() <= 1 || m.surfaces.size() == m.indices.size() / 3);
        for (uint16_t s : m.surfaces) {
            none += s == cw::kNoSurface;
            wrong += s != cw::kNoSurface && s >= kinds;
        }
    }
    std::printf("  %zu surface kinds; %zu hulls of one, %zu of one each; %zu none, %zu wrong\n", kinds, whole, each, none, wrong);
    CHECK_EQ(wrong, size_t(0));
    CHECK(whole > 100);

    const cw::MapSoundSet set = cw::build_map_sound_set(scene, cw::MapDef{}, [&](uint32_t id) { return a.read(id); }, *a.tpl, cw::kAudioSettingsScript);
    CHECK_EQ(set.rooms.size(), size_t(11));
    CHECK_EQ(set.surfaces.size(), kinds);
    CHECK(set.ground.known);
    for (size_t i = 0; i < kinds; ++i)
        std::printf("  surface %zu %s: %s %.2f\n", i, ex::script_token_label(scene.extras.surfaces.attributes[i].sound).c_str(),
                    set.surfaces[i].known ? "swallows" : "no material", set.surfaces[i].middle);

    const cw::CollisionIndex idx = cw::CollisionIndex::build(scene, true);
    float lo[3], hi[3];
    idx.bounds(lo, hi);
    // Ears two metres above every floor found on a grid over the map: under a roof as well as on top.
    const float up2 = 2.0f / static_cast<float>(cw::kMetresPerMapUnit);
    std::vector<float> rings;
    float most = 0, mostAt[3] = {0, 0, 0};
    size_t answers = 0, places = 0;
    const auto t0 = std::chrono::steady_clock::now();
    for (int gx = 1; gx < 30; ++gx)
        for (int gy = 1; gy < 30; ++gy) {
            float from[3] = {lo[0] + (hi[0] - lo[0]) * static_cast<float>(gx) / 30, lo[1] + (hi[1] - lo[1]) * static_cast<float>(gy) / 30, lo[2] - 1};
            const float down[3] = {0, 0, 1};
            for (int storey = 0; storey < 4; ++storey) {
                const auto floor = idx.raycast(from, down, hi[2] - lo[2] + 10);
                if (!floor) break;
                const float ear[3] = {floor->point[0], floor->point[1], floor->point[2] - up2};
                from[2] = floor->point[2] + up2 * 1.5f;
                if (storey > 0 && ear[2] < floor->point[2] - up2 * 1.5f) continue;
                ++places;
                cw::EchoScan scan(set.surfaces, set.ground);
                scan.step(idx, ear, cw::kEchoRays);
                const auto n = scan.numbers();
                if (!n) continue;
                ++answers;
                rings.push_back(n->decayTime);
                if (n->decayTime > most) {
                    most = n->decayTime;
                    std::copy(ear, ear + 3, mostAt);
                }
            }
        }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    std::sort(rings.begin(), rings.end());
    CHECK(!rings.empty());
    if (rings.empty()) return;
    std::printf("  %zu places, %zu with an answer, %.2f ms each; rings %.2f s least, %.2f middle, %.2f at 9 of 10, %.2f most at %.0f %.0f %.0f\n",
                places, answers, ms / static_cast<double>(places), rings.front(), rings[rings.size() / 2], rings[rings.size() * 9 / 10], most,
                mostAt[0], mostAt[1], mostAt[2]);
    CHECK(rings.front() < 0.25f);
    CHECK(most > 1.0f);
}

CM_TEST(echo_dat, two_maps_turn_an_echo_on) {
    const char* path = castlemist::test_ripper::real_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    CHECK(castlemist::db::open(std::filesystem::path(idx).wstring(), err));
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "cntc", 0, false, false, 100000);
    castlemist::db::close();
    Archive a;
    load_dat_file(a.dat, path);
    a.tpl = castlemist::tpl::get_or_auto_load();
    if (!a.tpl || bases.empty()) { CHECK(false); return; }
    const castlemist::cntc::PackSet packs = cw::read_map_sound_packs(a.dat, bases, 6);
    for (const auto& [map, title] : {std::pair<uint32_t, const char*>{861770, "Outdoors"}, {2648082, "Cave"}, {191000, ""}}) {
        const cw::WorldScene scene = cw::load_world(a.dat, map, *a.tpl);
        cw::MapDef def;
        cw::read_map_content(packs, scene, def);
        const cw::MapSoundSet set = cw::build_map_sound_set(scene, def, [&](uint32_t id) { return a.read(id); }, *a.tpl, cw::kAudioSettingsScript);
        const std::vector<cw::HeardBed> beds = cw::pick_heard_beds(set, cw::kSoundDayHour, false);
        const int r = cw::heard_room(set, beds);
        const std::string got = r >= 0 ? set.rooms[static_cast<size_t>(r)].title : std::string();
        size_t sends = 0;
        for (const cw::MapSoundDef& d : set.sounds) sends += cw::map_sound_echo(d, 10) > 0;
        std::printf("  map %u: %zu beds, echo \"%s\", %zu of %zu sounds go into it\n", map, beds.size(), got.c_str(), sends, set.sounds.size());
        CHECK_EQ(got, std::string(title));
        CHECK(sends > 0);
    }
}
