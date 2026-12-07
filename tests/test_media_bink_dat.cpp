/// @file
/// @brief Golden Bink decode against a real Gw2.dat and GW2's own bink2w64.dll.
///
/// Opens each baseline cinematic straight out of the archive by its fileId,
/// decodes it through castlemist::vid exactly as the preview pane does (minus
/// the window), and compares the stream facts, the per-track audio facts and a
/// checksum of every decoded frame against the values recorded below. Frames
/// 0-4 are reached by stepping forward (the DoFrame/NextFrame chain); frame 1 is
/// then decoded again by seeking backwards (the BinkGoto replay) and must match.
///
/// The baseline is keyed on fileIds, which stay fixed across game builds, not
/// on MFT rows, which move. It was recorded from the 2026-12-04 Gw2.dat with
/// runtime 2.7p/1.3009.
///
/// Skips only when a fixture is absent: no Gw2.dat at GW2_TEST_DAT (or the
/// default install), or no bink2w64.dll at GW2_BINK_DLL or anywhere else the
/// player looks. A fixture that is present but wrong fails: a DLL that exists
/// but is unusable, an archive that will not load, a baseline fileId the
/// archive lacks or that is not a Bink stream, or any mismatching value.
///
/// @code
/// set GW2_TEST_DAT=E:\Games\gw2\Guild Wars 2\Gw2.dat
/// set GW2_BINK_DLL=C:\...\castlemist\dumps\binaries\bink2w64.dll
/// ctest --preset debug -R dat --output-on-failure
/// @endcode

#include "test_framework.h"

#include "castlemist/extract/entry_extractor.h"
#include "castlemist/media/video_player.h"
#include "bink_search.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

namespace vid = castlemist::vid;

// The data-free gate: the loader searches nothing after GW2_BINK_DLL, for every case in
// this process (src/media/bink_search.h), not only for those that check the dat first.
CM_TEST_PROCESS_SETUP(no_runtime_search_in_data_free) {
    if (::castlemist::test::gate_data_free()) vid::detail::set_search_roots(std::vector<std::wstring>{});
}

namespace {

constexpr const char* kDefaultDat =
    R"(C:\Program Files (x86)\Steam\steamapps\common\Guild Wars 2\Gw2.dat)";

std::string bink_dat_path() {
    if (::castlemist::test::gate_data_free()) return {};  // never probe the default install
    const char* env = std::getenv("GW2_TEST_DAT");
    std::string path = (env && *env) ? env : kDefaultDat;
    if (FILE* f = std::fopen(path.c_str(), "rb")) {
        std::fclose(f);
        return path;
    }
    return {};
}

/// 64-bit FNV-1a over the BGRA frame.
uint64_t fnv1a(const uint8_t* p, size_t n) {
    uint64_t h = 14695981039346656037ull;
    for (size_t i = 0; i < n; ++i) {
        h = (h ^ p[i]) * 1099511628211ull;
    }
    return h;
}

struct TrackFacts {
    uint32_t id;
    uint32_t frequency;
    uint32_t channels;
};

constexpr uint32_t kGoldenFrames = 5;
constexpr uint32_t kMaxGoldenTracks = 5;

struct Golden {
    uint32_t    file_id;
    const char* fourcc;
    uint32_t    width, height, frames, fps_num, fps_den;
    uint32_t    track_count;
    TrackFacts  tracks[kMaxGoldenTracks];
    uint32_t    frame[kGoldenFrames];      // ascending; frame[1] is also the backward-seek target
    uint64_t    frame_hash[kGoldenFrames]; // pairwise distinct, so a stale frame cannot match
};

// One clip per Bink revision GW2 ships, plus a multi-language one. The sampled
// frames skip the fade-from-black openings, where consecutive frames are equal.
constexpr Golden kGolden[] = {
    {1820313, "KB2i", 1920, 1080, 61, 30, 1, 1, {{0, 48000, 2}},
     {0, 1, 2, 24, 48},
     {0x28f7448a315d5325ull, 0xfb1371323003cfcbull, 0xa184db60243b8bbfull, 0x6cc55248de95935aull,
      0xbd40e4f188ccfeadull}},
    {3119844, "KB2j", 1920, 1080, 60, 30, 1, 1, {{0, 48000, 2}},
     {0, 1, 2, 24, 48},
     {0xf3f0ed1527764a65ull, 0x9f2f4000d94c0548ull, 0xcaa328d8a792f7f6ull, 0x77f1e5f88f58f509ull,
      0x802986f67992d939ull}},
    {602795, "KB2f", 1280, 704, 554, 24000, 1001, 1, {{0, 48000, 2}},
     {0, 16, 24, 64, 120},
     {0xd6fcf5e13fd72325ull, 0x22677b5272520555ull, 0xeff154a01a6ec6d8ull, 0xfd0212dcead930b7ull,
      0xd30d4df3b63c806bull}},
    // Voice tracks only, as GW2's dubbed cinematics carry them: English (1),
    // French (3), German (4), Chinese (6).
    {841283, "KB2i", 1920, 816, 1191, 24, 1, 4, {{1, 44100, 2}, {3, 44100, 2}, {4, 44100, 2}, {6, 44100, 2}},
     {0, 64, 96, 120, 200},
     {0xe2fd2f5374cc0325ull, 0x06b91fe75d2ce19cull, 0xbbe3e46f1354057dull, 0xae2a1c4d534230f5ull,
      0x0d24b3f6a6d0e21dull}},
};

[[noreturn]] void fail_hash(int line, uint32_t file_id, uint32_t frame, const char* how, uint64_t got,
                            uint64_t want) {
    char buf[200];
    std::snprintf(buf, sizeof buf, "fileId %u frame %u (%s): fnv1a %016llx, baseline %016llx", file_id, frame,
                  how, static_cast<unsigned long long>(got), static_cast<unsigned long long>(want));
    ::castlemist::test::fail(__FILE__, line, buf);
}

/// Shuts the player down when the clip's scope unwinds -- declared after the
/// extracted entry, so the movie is closed before its bytes are freed even
/// when a CHECK throws mid-clip.
struct PlayerShutdown {
    PlayerShutdown() = default;
    PlayerShutdown(const PlayerShutdown&) = delete;
    PlayerShutdown& operator=(const PlayerShutdown&) = delete;
    ~PlayerShutdown() { vid::shutdown(); }
};

uint64_t shown_frame_hash() {
    const vid::Info& in = vid::info();
    const uint8_t* px = vid::frame_bgra();
    CHECK(px != nullptr);
    return fnv1a(px, static_cast<size_t>(in.width) * in.height * 4);
}

void check_clip(Gw2Dat& dat, const Golden& g) {
    const uint32_t base = get_by_base_id(dat, g.file_id);
    if (base == 0 || base > dat.mft_data_list.size()) {
        ::castlemist::test::fail(__FILE__, __LINE__,
                                 "baseline fileId " + std::to_string(g.file_id) + " is not in this Gw2.dat");
    }
    ExtractedEntry e = extract_entry(dat, base - 1);
    PlayerShutdown shutdown_first;

    const uint8_t* data = e.decompressed.data();
    const size_t size = e.decompressed.size();
    if (!vid::is_video(data, size)) {
        ::castlemist::test::fail(__FILE__, __LINE__,
                                 "baseline fileId " + std::to_string(g.file_id) + " is not a Bink stream");
    }
    vid::Info hdr;
    CHECK(vid::probe(data, size, hdr));
    const bool opened = vid::open(data, size);
    if (!opened) std::printf("  fileId %u: open failed: %s\n", g.file_id, vid::last_error().c_str());
    CHECK(opened);

    const vid::Info& in = vid::info();
    std::printf("  fileId %u (row %u)  %s  %ux%u  %u frames  %u/%u fps  tracks=%u  sound=%s\n", g.file_id,
                base - 1, hdr.fourcc, in.width, in.height, in.frames, in.fps_num, in.fps_den, vid::track_count(),
                vid::sound_system());
    for (uint32_t t = 0; t < vid::track_count(); ++t) {
        const vid::TrackInfo* ti = vid::track(t);
        std::printf("    track %u  id %u  %u Hz  %u ch\n", t, ti->id, ti->frequency, ti->channels);
    }

    // Header (parsed from the file) against the opened stream (read from the
    // movie handle): they agree only if the handle's field offsets are right.
    CHECK_EQ(std::string(hdr.fourcc), std::string(g.fourcc));
    CHECK_EQ(in.width, hdr.width);
    CHECK_EQ(in.height, hdr.height);
    CHECK_EQ(in.frames, hdr.frames);
    CHECK_EQ(in.fps_num, hdr.fps_num);
    CHECK_EQ(in.fps_den, hdr.fps_den);
    CHECK_EQ(in.width, g.width);
    CHECK_EQ(in.height, g.height);
    CHECK_EQ(in.frames, g.frames);
    CHECK_EQ(in.fps_num, g.fps_num);
    CHECK_EQ(in.fps_den, g.fps_den);

    // Audio: XAudio2 registered through the two-argument registrar, and every
    // track's id, rate and channel count read through the 2.7p prefix.
    CHECK_EQ(std::string(vid::sound_system()), std::string("XAudio2"));
    CHECK_EQ(hdr.tracks, g.track_count);
    CHECK_EQ(vid::track_count(), g.track_count);
    CHECK_EQ(vid::has_audio(), g.track_count > 0);
    for (uint32_t t = 0; t < g.track_count && t < kMaxGoldenTracks; ++t) {
        const vid::TrackInfo* ti = vid::track(t);
        CHECK(ti != nullptr);
        CHECK_EQ(ti->id, g.tracks[t].id);
        CHECK_EQ(ti->frequency, g.tracks[t].frequency);
        CHECK_EQ(ti->channels, g.tracks[t].channels);
    }

    for (uint32_t i = 0; i < kGoldenFrames; ++i) {
        for (uint32_t j = i + 1; j < kGoldenFrames; ++j) CHECK_NE(g.frame_hash[i], g.frame_hash[j]);
    }
    for (uint32_t i = 0; i < kGoldenFrames; ++i) {
        const uint32_t f = g.frame[i];
        vid::seek_frame(f); // forward from the current frame: DoFrame/NextFrame chain
        CHECK_EQ(vid::current_frame(), f);
        const uint64_t h = shown_frame_hash();
        std::printf("    frame %u  fnv1a=%016llx\n", f, static_cast<unsigned long long>(h));
        if (h != g.frame_hash[i]) fail_hash(__LINE__, g.file_id, f, "forward", h, g.frame_hash[i]);
    }
    vid::seek_frame(g.frame[1]); // backward: BinkGoto replays from the key frame
    CHECK_EQ(vid::current_frame(), g.frame[1]);
    const uint64_t back = shown_frame_hash();
    if (back != g.frame_hash[1]) fail_hash(__LINE__, g.file_id, g.frame[1], "backward seek", back, g.frame_hash[1]);
}

} // namespace

CM_TEST(bink_dat, golden_cinematic_frames_by_file_id) {
    const std::string path = bink_dat_path();
    if (path.empty()) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    switch (vid::runtime_state()) {
    case vid::RuntimeState::NotFound:
        SKIP_NO_DATA("no bink2w64.dll found (extract it to dumps/binaries/ or set GW2_BINK_DLL)");
    case vid::RuntimeState::Rejected:
        ::castlemist::test::fail(__FILE__, __LINE__, "bink2w64.dll rejected: " + vid::last_error());
    case vid::RuntimeState::Loaded:
        break;
    }
    std::printf("  runtime %s\n", vid::runtime_version().c_str());

    Gw2Dat dat;
    try {
        load_dat_file(dat, path);
    } catch (const std::exception& ex) {
        ::castlemist::test::fail(__FILE__, __LINE__, std::string("Gw2.dat failed to load: ") + ex.what());
    }
    CHECK(dat.mft_data_list.size() > 0);

    for (const Golden& g : kGolden) {
        check_clip(dat, g);
    }
}
