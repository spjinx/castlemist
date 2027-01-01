/// @file
/// @brief The music of every cutscene of a real Gw2.dat (castlemist/extract/cinematic_music.h): which scenes start a
///        list, that the sound settings have it, and that a scene's list decodes. No sound is played.
///
/// Needs GW2_TEST_DAT, GW2_TEST_TEMPLATE and GW2_TEST_INDEX_DB; skips without them.

#include "ripper_real_data.h"
#include "test_framework.h"

#include "castlemist/db/index_db.h"
#include "castlemist/extract/cinematic_music.h"
#include "castlemist/format/struct_template.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2_audio.hpp"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"
#include "castlemist/world/dat_read.h"
#include "castlemist/world/map_sound_set.h"
#include "castlemist/world/script_start.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace cw = castlemist::world;
namespace ex = castlemist::extract;

CM_TEST(cinematic_music_dat, the_scenes_name_their_music) {
    const char* path = castlemist::test_ripper::real_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB");
    std::string err;
    CHECK(castlemist::db::open(std::filesystem::path(idx).wstring(), err));
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "CINP", 0, false, false, 1000000);
    castlemist::db::close();
    Gw2Dat dat;
    load_dat_file(dat, path);
    const auto tpl = castlemist::tpl::get_or_auto_load();
    if (!tpl || bases.empty()) { CHECK(false); return; }
    const auto read = [&](uint32_t id) { return cw::read_file_bytes(dat, id).value_or(std::vector<uint8_t>()); };
    std::map<uint64_t, const castlemist::model::Extractor::AudioSettings::Playlist*> lists;
    const auto settings = castlemist::model::Extractor(read(cw::kAudioSettingsScript), *tpl).parseAudioSettings();
    for (const auto& l : settings.playlists) lists[l.name] = &l;
    std::map<uint32_t, ex::SoundRunSet> scripts;
    const auto script = [&](uint32_t id) -> const ex::SoundRunSet* {
        const auto [it, fresh] = scripts.try_emplace(id);
        if (fresh) try { it->second = cw::read_script_programs(read(id), read, *tpl); } catch (const std::exception&) {}
        return &it->second;
    };
    size_t scenes = 0, with = 0, starts = 0, stops = 0, unknown = 0;
    std::set<uint64_t> used;
    std::vector<ex::CinematicMusicCue> named;   // of pack 930185
    for (const uint32_t base : bases) {
        const auto ids = get_by_file_id(dat, base);   // the file ids of that entry
        if (ids.empty()) continue;
        const uint32_t file = *std::min_element(ids.begin(), ids.end());
        ex::CinematicView v;
        try { v = ex::read_cinematic(read(file)); } catch (const std::exception&) { continue; }
        if (!v.ok) continue;
        ++scenes;
        bool any = false;
        for (int q = 0; q < static_cast<int>(v.sequence.size()); ++q) {
            const auto cues = ex::cinematic_music(v, q, script);
            for (const ex::CinematicMusicCue& c : cues) {
                if (!c.list) { ++stops; continue; }
                ++starts;
                any = true;
                used.insert(c.list);
                unknown += !lists.count(c.list);
            }
            if (file == 930185 && q == 0) named = cues;
        }
        with += any;
    }
    std::printf("  %zu scenes, %zu with music: %zu starts of %zu lists (%zu not in the settings), %zu stops\n", scenes, with, starts, used.size(), unknown, stops);
    CHECK(scenes > 1400 && with > 550 && unknown * 50 < starts);

    // One that starts "silence" and at once its own list, and stops it after ten seconds.
    CHECK(named.size() >= 3);
    if (named.size() < 3) return;
    const int at = ex::cinematic_music_at(named, 5);
    CHECK(at >= 0 && named[static_cast<size_t>(at)].list == castlemist::model::tokenizeBoneName("cindragdeath"));
    CHECK_EQ(ex::cinematic_music_at(named, 12), -1);
    if (at < 0) return;
    const auto it = lists.find(named[static_cast<size_t>(at)].list);
    CHECK(it != lists.end() && !it->second->files.empty());
    if (it == lists.end() || it->second->files.empty()) return;
    const std::vector<uint8_t> bytes = read(it->second->files[0].fileId);
    castlemist::snd::Pcm pcm;
    for (const auto& c : castlemist::audio::extract(bytes.data(), bytes.size()))
        if (!c.data.empty() && c.codec != castlemist::audio::CODEC_UNKNOWN && castlemist::snd::decode(c.data.data(), c.data.size(), pcm)) break;
    std::printf("  930185 plays cindragdeath: %.0f s\n", pcm.seconds());
    CHECK(pcm.seconds() > 5);
}
