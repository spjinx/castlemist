/// @file
/// @brief The music of a real Gw2.dat (castlemist/extract/music.h): how many pieces there are, how many
///        a map has, and that the ones played on known maps are found there. No sound is played.

#include "ripper_real_data.h"
#include "test_framework.h"

#include "castlemist/extract/audio_view.h"
#include "castlemist/extract/music.h"
#include "castlemist/format/content_map_guids.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/native/gw2dat.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>

using namespace castlemist;
using namespace castlemist::music;

CM_TEST(music_dat, every_piece_and_the_maps_it_plays_on) {
    const char* path = test_ripper::real_dat();
    Gw2Dat dat;
    load_dat_file(dat, path);
    Source src = dat_source(dat);
    format::ContentMapDirectory directory;
    for (uint32_t file = cschema::CONTENT_ROOT_FILE_ID;; ++file) {
        const std::vector<uint8_t> bytes = src.read(file, SIZE_MAX);
        if (bytes.empty()) break;
        directory.add_pack(bytes);
    }
    directory.finish();
    std::map<uint32_t, std::set<std::string>> code;
    for (const format::ContentMapRef& m : directory.maps())
        if (m.map_file_id && !format::content_map_placeholder(m)) code[m.map_file_id].insert(m.codename);
    std::vector<MapFile> maps;
    for (const auto& [file, names] : code) maps.push_back({file, {names.begin(), names.end()}});

    const auto start = std::chrono::steady_clock::now();
    const auto seconds = [&] { return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count(); };
    double lists_at = 0;
    size_t playlists = 0;
    src.lists_ready = [&](std::shared_ptr<const Library> l) {
        lists_at = seconds();
        playlists = l->lists.size();
        CHECK(!l->tied);
        CHECK(!l->all().empty());
    };
    std::string why;
    const std::shared_ptr<const Library> lib = read_library(src, maps, &why);
    CHECK_EQ(why, std::string());
    CHECK(lib != nullptr);
    if (!lib) return;
    std::set<uint32_t> by[3];
    std::map<Proof, size_t> uses;
    for (const MapMusic& m : lib->maps)
        for (const Use& u : m.uses) {
            ++uses[u.proof];
            by[static_cast<int>(u.proof)].insert(lib->lists[u.list].files.begin(), lib->lists[u.list].files.end());
        }
    std::printf("\n  %zu playlists after %.1f s, everything after %.1f s\n  %zu pieces, %zu on a map, %zu on none; %zu of %zu map files have music\n"
                "  pieces by a map's script %zu, by its places %zu, by name %zu; uses %zu, %zu, %zu\n",
                playlists, lists_at, seconds(), lib->all().size(), lib->all().size() - lib->elsewhere().size(), lib->elsewhere().size(),
                lib->maps.size(), maps.size(), by[0].size(), by[1].size(), by[2].size(), uses[Proof::Script], uses[Proof::Place], uses[Proof::Name]);
    std::map<Kind, size_t> kinds, loose;
    for (const Piece& p : lib->all()) ++kinds[lib->lists[p.list].kind];
    for (const Piece& p : lib->elsewhere()) ++loose[lib->lists[p.list].kind];
    for (const auto& [kind, n] : kinds) std::printf("    %s %zu, on no map %zu\n", kind_label(kind), n, loose[kind]);
    if (std::getenv("GW2_TEST_MUSIC_LIST"))
        for (const MapMusic& m : lib->maps) {
            std::printf("  %u %s:", m.map_file, code[m.map_file].begin()->c_str());
            for (const Use& u : m.uses) std::printf(" %s%s%s", lib->lists[u.list].name.c_str(), u.proof == Proof::Name ? "?" : u.proof == Proof::Place ? "+" : "", u.when == Day ? "/d" : u.when == Night ? "/n" : "");
            std::printf("\n");
        }
    CHECK(playlists >= 1800);
    CHECK(lib->all().size() >= 1900);
    CHECK(lib->maps.size() >= 100);
    std::set<uint32_t> once;
    for (const Piece& p : lib->all()) CHECK(once.insert(p.file).second);

    const auto has = [&](uint32_t map, const char* list, uint8_t when, Proof proof) {
        for (const MapMusic& m : lib->maps)
            if (m.map_file == map)
                for (const Use& u : m.uses)
                    if (lib->lists[u.list].name.starts_with(list) && u.proof == proof && (when == AnyTime || u.when == when)) return true;
        std::printf("  missing: %u %s\n", map, list);
        return false;
    };
    CHECK(has(192711, "valleyday", Day, Proof::Script));       // Queensdale
    CHECK(has(192711, "valleynight", Night, Proof::Script));
    CHECK(has(3414888, "wilddeltaday01", AnyTime, Proof::Name));   // Lowland Shore
    CHECK(has(2645519, "jdcityday01", AnyTime, Proof::Name));      // New Kaineng City
    CHECK(has(2645519, "jdcitydock", AnyTime, Proof::Name));   // and a part of it

    // How the game plays them: many lists open with their first file, and most are 3 dB down.
    size_t opens = 0, softer = 0, still = 0, quiet = 0;
    for (const List& l : lib->lists) {
        if (l.script) continue;
        opens += l.files.size() > 1 && l.opens_with_first();
        softer += l.volume > 0.7f && l.volume < 0.72f;
        still += !l.goes_on();
        CHECK(l.volume >= 0 && l.volume <= 1 && l.fade_out <= 60 && l.silence[0] <= l.silence[1] && l.first_silence[0] <= l.first_silence[1]);
        if (l.name == "cave") CHECK(l.silence[0] == 60 && l.silence[1] == 180 && l.first_silence[0] == 8 && l.fade_out == 5);
    }
    for (const MapMusic& m : lib->maps)
        if (m.quiet_night != QuietNight::No) {
            ++quiet;
            std::printf("  quiet at night%s: %u %s\n", m.quiet_night == QuietNight::Yes ? "" : " (likely)", m.map_file, code[m.map_file].begin()->c_str());
            for (const Use& u : m.uses) CHECK((u.when & Night) == 0);
        }
    std::printf("  %zu lists open with their first file, %zu are 3 dB down, %zu have silence between; %zu maps are quiet at night\n", opens, softer, still, quiet);
    CHECK(opens >= 200 && softer >= 1300 && still >= 800);
    CHECK(lib->quiet_night(192711) == QuietNight::No);        // Queensdale has a night list
    CHECK(lib->quiet_night(1794574) == QuietNight::Likely);   // Crystal Oasis has oasisday01 alone
    CHECK(quiet >= 25 && quiet <= 60);

    // Pieces of every kind: their length is known from the first bytes, and they decode to it.
    std::map<Kind, uint32_t> one;
    for (const Piece& p : lib->all()) one.emplace(lib->lists[p.list].kind, p.file);
    CHECK(one.size() >= 10);
    for (const auto& [kind, file] : one) {
        const float length = read_length(src, file);
        const std::vector<uint8_t> bytes = src.read(file, SIZE_MAX);
        std::vector<uint8_t> audio;
        const auto info = extract::read_sound_file(bytes.data(), bytes.size(), &audio);
        CHECK(info.playable);
        snd::Pcm pcm;
        CHECK(snd::decode(audio.data(), audio.size(), pcm));
        CHECK(length > 0 && length > pcm.seconds() - 1 && length < pcm.seconds() + 1);
    }

    bool stop = false;
    src.lists_ready = [&](std::shared_ptr<const Library>) { stop = true; };
    src.stop = [&] { return stop; };
    CHECK(read_library(src, maps, &why) == nullptr);           // it can be given up
}
