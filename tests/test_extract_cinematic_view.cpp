/// @file
/// @brief The cinematic viewer's reading of a CINP (castlemist/extract/cinematic_view.h)
///        on hand-made scenes: every supported version at both pointer widths.

#include "test_framework.h"

#include "cinematic_view_fixture.h"

#include "castlemist/extract/cinematic.h"
#include "castlemist/extract/cinematic_view.h"

#include <cstring>
#include <limits>

using namespace castlemist::extract;
using castlemist::test::cine::scene;
using castlemist::test::cine::tok;
using castlemist::test::cine::Writer;

namespace {

void check_scene(const CinematicView& v, int version, bool wide) {
    CHECK(v.ok);
    CHECK_EQ(v.error, std::string());
    CHECK_EQ(v.version, version);
    CHECK_EQ(v.pointerSize, wide ? 8 : 4);
    CHECK_EQ(v.startingSequence, tok("outro"));
    CHECK_EQ(v.startIndex, 1);
    CHECK_EQ(v.sequence.size(), size_t{2});
    if (v.sequence.size() != 2) return;
    const auto& s0 = v.sequence[0];
    CHECK_EQ(cinematic_name(s0.name), std::string("intro"));
    CHECK_EQ(s0.playScript, tok("play"));
    CHECK_EQ(s0.environmentMap, 777u);
    CHECK(s0.map == L"Lion's Arch");
    CHECK(s0.clientMap.empty());
    CHECK_NEAR(s0.length, 12.5, 1e-6);
    CHECK_EQ(s0.flags, 3u);
    CHECK_EQ(s0.trackGroup.size(), size_t{2});
    CHECK_NEAR(v.sequence[1].length, 3.0, 1e-6);
    CHECK(v.sequence[1].trackGroup.empty());
    if (s0.trackGroup.size() != 2) return;

    const auto& g0 = s0.trackGroup[0];
    CHECK_EQ(cinematic_name(g0.name), std::string("texta"));
    CHECK_EQ(g0.flags, 1u);
    CHECK_EQ(int(g0.type), 12);
    CHECK(g0.kind == CinematicGroupKind::Text);
    CHECK_EQ(g0.prop.size(), size_t{1});
    CHECK_EQ(g0.prop[0].value, uint64_t{5});
    CHECK_EQ(g0.prop[0].fileId, 0u);
    CHECK_EQ(int(g0.prop[0].type), 2);
    CHECK_EQ(g0.track.size(), size_t{1});
    const auto& t0 = g0.track[0];
    CHECK_EQ(t0.name, uint64_t{42});
    CHECK_EQ(int(t0.type), 7);
    CHECK_EQ(t0.curveKey.size(), size_t{2});
    CHECK_NEAR(t0.curveKey[1].value, 3.0, 1e-6);
    CHECK_NEAR(t0.curveKey[1].outTangent, 0.5, 1e-6);
    CHECK_EQ(t0.flagKey.size(), size_t{3});
    CHECK_EQ(t0.triggerKey.size(), size_t{1});
    const auto& k = t0.triggerKey[0];
    CHECK_NEAR(k.time, 1.5, 1e-6);
    CHECK_EQ(int(k.flags[0]), 1);
    CHECK_EQ(int(k.flags[3]), 4);
    CHECK_EQ(k.token1, tok("hello"));
    CHECK_EQ(k.token2, tok("normal"));
    CHECK_NEAR(k.value[3], 4.0, 1e-6);

    const auto& g1 = s0.trackGroup[1];
    CHECK(g1.kind == CinematicGroupKind::Model);
    CHECK_EQ(g1.prop.size(), size_t{2});
    CHECK_EQ(g1.prop[0].fileId, 123456u);
    CHECK_EQ(g1.prop[1].fileId, 777u);
    CHECK_EQ(g1.track.size(), size_t{1});
    CHECK_EQ(g1.track[0].curveKey.size(), size_t{1});

    CHECK(v.trackGroup.has_value());
    if (v.trackGroup) {
        CHECK(v.trackGroup->kind == CinematicGroupKind::Camera);
        CHECK_EQ(v.trackGroup->track.size(), size_t{1});
    }
    CHECK_EQ(v.groupCount(), size_t{3});
    CHECK_EQ(v.trackCount(), size_t{3});
    CHECK_EQ(v.curveKeyCount(), size_t{3});
    CHECK_EQ(v.flagKeyCount(), size_t{3});
    CHECK_EQ(v.triggerKeyCount(), size_t{1});

    CHECK(v.resourceErrors.empty());
    CHECK_EQ(v.text.size(), size_t{2});
    if (v.text.size() == 2) {
        CHECK_EQ(v.text[0].index, 3u);
        CHECK_EQ(v.text[0].voiceId, 4567u);
        CHECK_EQ(v.text[0].entries.size(), size_t{1});
        CHECK(v.text[0].entries[0].text == L"Hello there");
        CHECK(v.text[1].entries.empty());
    }
    CHECK_EQ(v.fileName.size(), size_t{2});
    if (v.fileName.size() == 2) {
        CHECK_EQ(v.fileName[0].fileId, 2222u);
        CHECK_EQ(cinematic_name(v.fileName[0].name), std::string("skybox"));
        CHECK_EQ(v.fileName[1].fileId, 123456u);
    }
    CHECK_EQ(v.script.size(), size_t{1});
    if (!v.script.empty()) CHECK_EQ(v.script[0].bytes, 3u);
    CHECK_EQ(v.species.size(), size_t{version >= 34 ? 1u : 0u});
    if (!v.species.empty()) {
        CHECK_EQ(int(v.species[0].id[0]), 0xAB);
        CHECK_EQ(cinematic_name(v.species[0].name), std::string("human"));
    }
    CHECK_EQ(v.ambient.size(), size_t{1});
    if (!v.ambient.empty()) {
        CHECK_EQ(cinematic_name(v.ambient[0].name), std::string("ambienta"));
        CHECK_NEAR(v.ambient[0].intensity[0], 0.5, 1e-6);
        CHECK_EQ(v.ambient[0].rgb[0], 0x112233u);
    }
}

} // namespace

CM_TEST(cinematic_view, reads_every_version_at_both_pointer_widths) {
    for (int version = 30; version <= 36; ++version)
        for (bool wide : {false, true}) check_scene(read_cinematic(scene(version, wide)), version, wide);
}

CM_TEST(cinematic_view, agrees_with_the_track_reader) {
    for (int version = 30; version <= 36; ++version)
        for (bool wide : {false, true}) {
            const auto blob = scene(version, wide);
            const auto tracks = parse_cscn_tracks(blob);
            const auto view = read_cinematic(blob);
            CHECK(tracks.has_value());
            if (!tracks) continue;
            CHECK_EQ(tracks->sequence.size(), view.sequence.size());
            size_t groups = tracks->trackGroup ? 1 : 0, curves = 0, flags = 0;
            for (const auto& s : tracks->sequence)
                for (const auto& g : s.trackGroup) {
                    ++groups;
                    for (const auto& t : g.track) {
                        curves += t.curveKey.size();
                        flags += t.flagKey.size();
                    }
                }
            CHECK_EQ(groups, view.groupCount());
            CHECK_EQ(curves, view.curveKeyCount());
            CHECK_EQ(flags, view.flagKeyCount());
        }
}

CM_TEST(cinematic_view, declines_what_it_cannot_read) {
    CHECK_FALSE(read_cinematic({}).ok);
    CHECK_EQ(read_cinematic({}).error, std::string("not a packfile"));
    // Versions without a layout say which version it was.
    for (int version : {29, 37}) {
        auto blob = scene(36, false);
        blob[20] = uint8_t(version);
        const auto v = read_cinematic(blob);
        CHECK_FALSE(v.ok);
        CHECK_EQ(v.version, version);
        CHECK_EQ(cinematic_chunk_version(blob), version);
        CHECK(v.error.find("v" + std::to_string(version)) != std::string::npos);
    }
    // Another chunk name: no CSCN.
    auto other = scene(36, false);
    std::memcpy(&other[12], "XXXX", 4);
    CHECK_EQ(read_cinematic(other).error, std::string("the packfile has no CSCN chunk"));
    CHECK_EQ(cinematic_chunk_version(other), 0);
}

CM_TEST(cinematic_view, a_bad_timeline_gives_no_partial_result) {
    // The first sequence's group array points before the scene record's end.
    auto blob = scene(36, false);
    Writer w(36, false);  // the same record offsets
    size_t first = 0;
    std::memcpy(&first, &blob[w.seq_field() + 4], 4);
    const size_t s0 = w.seq_field() + 4 + first;
    const size_t field = s0 + 32 + 3 * w.P();
    const int32_t back = -int32_t(field + 4 - w.scene());
    std::memcpy(&blob[field + 4], &back, 4);
    const auto v = read_cinematic(blob);
    CHECK_FALSE(v.ok);
    CHECK(v.sequence.empty());
    CHECK(v.error.find("malformed CSCN v36 timeline") != std::string::npos);

    // A non-finite trigger time.
    auto nan = scene(33, true);
    const auto good = read_cinematic(nan);
    CHECK(good.ok);
    // Find the trigger by its token1 and spoil its time.
    const uint64_t hello = tok("hello");
    for (size_t at = 8; at + 8 <= nan.size(); ++at) {
        uint64_t t = 0;
        std::memcpy(&t, &nan[at], 8);
        if (t == hello && at >= 8) {
            const float inf = std::numeric_limits<float>::infinity();
            std::memcpy(&nan[at - 8], &inf, 4);  // TriggerKeyData.time sits 8 bytes before token1
            break;
        }
    }
    const auto bad = read_cinematic(nan);
    CHECK_FALSE(bad.ok);
    CHECK(bad.error.find("trigger") != std::string::npos);
}

CM_TEST(cinematic_view, a_bad_resource_list_keeps_the_timeline) {
    auto blob = scene(35, false);
    Writer w(35, false);
    // textResource: a count far beyond the chunk.
    const uint32_t huge = 1000000;
    std::memcpy(&blob[w.texts_field()], &huge, 4);
    const auto v = read_cinematic(blob);
    CHECK(v.ok);
    CHECK_EQ(v.sequence.size(), size_t{2});
    CHECK(v.text.empty());
    CHECK_EQ(v.resourceErrors.size(), size_t{1});
    if (!v.resourceErrors.empty()) CHECK(v.resourceErrors[0].find("textResource") != std::string::npos);
    CHECK_EQ(v.fileName.size(), size_t{2});
}

CM_TEST(cinematic_view, dialogue_pairs_triggers_with_texts) {
    const auto v = read_cinematic(scene(36, true));
    const auto lines = cinematic_dialogue(v);
    CHECK_EQ(lines.size(), size_t{1});
    if (lines.empty()) return;
    const CinematicLine& l = lines[0];
    CHECK_EQ(l.sequence, 0);
    CHECK_EQ(l.group, 0);
    CHECK_EQ(l.track, 0);
    CHECK_EQ(l.trigger, 0);
    CHECK_NEAR(l.time, 1.5, 1e-6);
    CHECK_EQ(l.text, 0);
    CHECK_EQ(l.voiceId, 4567u);
    CHECK(l.inlineText == L"Hello there");
    CHECK_EQ(l.style, tok("normal"));
    // Shown when the flag track turns on after the trigger (2 s) until it turns off (5 s).
    CHECK_NEAR(l.shownFrom, 2.0, 1e-6);
    CHECK_NEAR(l.shownTo, 5.0, 1e-6);
    const auto unplaced = cinematic_unplaced_texts(v);
    CHECK_EQ(unplaced.size(), size_t{1});
    if (!unplaced.empty()) CHECK_EQ(unplaced[0], 1);
}

CM_TEST(cinematic_view, resources_once_each_in_first_use_order) {
    const auto v = read_cinematic(scene(34, false));
    const auto res = cinematic_resources(v);
    // 2222 and 123456 from the file names, 777 as the environment map; the model
    // group's two properties name 123456 and 777 again.
    CHECK_EQ(res.size(), size_t{3});
    if (res.size() != 3) return;
    CHECK_EQ(res[0].fileId, 2222u);
    CHECK(res[0].source == CinematicRefSource::FileName);
    CHECK_EQ(res[1].fileId, 123456u);
    CHECK_EQ(res[1].uses, 2);
    CHECK_EQ(res[2].fileId, 777u);
    CHECK(res[2].source == CinematicRefSource::EnvironmentMap);
    CHECK_EQ(res[2].sequence, 0);
    CHECK_EQ(res[2].uses, 2);
}
