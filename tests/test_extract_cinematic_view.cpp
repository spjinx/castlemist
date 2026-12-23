/// @file
/// @brief The cinematic viewer's reading of a CINP (castlemist/extract/cinematic_view.h)
///        on hand-made scenes: every supported version (v6 to v36) at both pointer
///        widths, the speaker a line's text names, and what a cut or changed file does.

#include "test_framework.h"

#include "cinematic_view_fixture.h"
#include "internal.h"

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
    // What each version has: play script v24 on, update script v15 on, flags v23 on.
    CHECK_EQ(s0.playScript, version >= 24 ? tok("play") : 0);
    CHECK_EQ(s0.updateScript, version >= 15 ? tok("tick") : 0);
    CHECK_EQ(s0.environmentMap, 777u);
    CHECK(s0.map == L"Lion's Arch");
    CHECK(s0.clientMap.empty());
    CHECK_NEAR(s0.length, 12.5, 1e-6);
    CHECK_EQ(s0.flags, version >= 23 ? 3u : 0u);
    // The layout accounts for every record byte of the file.
    CHECK_EQ(v.readBytes, v.dataBytes);
    const bool scene_group = version >= 21, kinds = version >= 9;
    CHECK_EQ(s0.trackGroup.size(), size_t{2});
    CHECK_NEAR(v.sequence[1].length, 3.0, 1e-6);
    CHECK(v.sequence[1].trackGroup.empty());
    if (s0.trackGroup.size() != 2) return;

    const auto& g0 = s0.trackGroup[0];
    CHECK_EQ(cinematic_name(g0.name), std::string("texta"));
    CHECK_EQ(g0.flags, 1u);
    CHECK_EQ(int(g0.type), 12);
    CHECK(g0.kind == (kinds ? CinematicGroupKind::Text : CinematicGroupKind::Unknown));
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
    CHECK(g1.kind == (kinds ? CinematicGroupKind::Model : CinematicGroupKind::Unknown));
    CHECK_EQ(g1.prop.size(), size_t{2});
    CHECK_EQ(g1.prop[0].fileId, 123456u);
    CHECK_EQ(g1.prop[1].fileId, 777u);
    CHECK_EQ(g1.track.size(), size_t{1});
    CHECK_EQ(g1.track[0].curveKey.size(), size_t{1});

    CHECK_EQ(v.trackGroup.has_value(), scene_group);
    if (v.trackGroup) {
        CHECK(v.trackGroup->kind == CinematicGroupKind::Camera);
        CHECK_EQ(v.trackGroup->track.size(), size_t{1});
    }
    CHECK_EQ(v.groupCount(), size_t{scene_group ? 3u : 2u});
    CHECK_EQ(v.trackCount(), size_t{scene_group ? 3u : 2u});
    CHECK_EQ(v.curveKeyCount(), size_t{3});
    CHECK_EQ(v.flagKeyCount(), size_t{3});
    CHECK_EQ(v.triggerKeyCount(), size_t{1});

    CHECK(v.resourceErrors.empty());
    CHECK_EQ(v.text.size(), size_t{2});
    if (v.text.size() == 2) {
        CHECK_EQ(v.text[0].index, 3u);
        CHECK_EQ(cinematic_name(v.text[0].name), std::string("hello"));
        CHECK_EQ(v.text[0].voiceId, version >= 14 ? 4567u : 0u);
        CHECK_EQ(cinematic_name(v.text[1].name), std::string("bye"));
        CHECK_EQ(v.text[0].entries.size(), size_t{1});
        CHECK(v.text[0].entries[0].text == L"Hello there");
        CHECK(v.text[1].entries.empty());
    }
    CHECK_EQ(v.fileName.size(), size_t{version >= 8 ? 2u : 0u});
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
        CHECK_EQ(cinematic_name(v.species[0].name), std::string(version >= 35 ? "human" : ""));
        CHECK_EQ(cinematic_name(v.species[0].modelId), std::string("norn"));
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
    for (int version = kCinematicFirstVersion; version <= kCinematicLastVersion; ++version)
        for (bool wide : {false, true}) check_scene(read_cinematic(scene(version, wide)), version, wide);
}

// One version from each layout group, by what sets the group apart.
CM_TEST(cinematic_view, older_layout_groups) {
    // v6 and v7: no file name list, no crc; the type byte leads a group, a property and
    // a track; a sequence's length comes before its environment map.
    for (int version : {6, 7}) {
        const auto v = read_cinematic(scene(version, false));
        CHECK(v.ok);
        CHECK(v.fileName.empty());
        CHECK_EQ(v.script.size(), 1u);
        CHECK_EQ(int(v.sequence.at(0).trackGroup.at(1).prop.at(0).type), 0);
        CHECK_EQ(v.sequence.at(0).trackGroup.at(1).prop.at(0).fileId, 123456u);
        CHECK_EQ(int(v.sequence.at(0).trackGroup.at(1).track.at(0).type), 3);
        CHECK_EQ(v.ambient.at(0).rgb[0], 0x112233u);
        CHECK_NEAR(v.ambient.at(0).intensity[0], 0.5, 1e-6);
    }
    // v8 adds the file name list; v9 puts a crc before the lists.
    CHECK_EQ(read_cinematic(scene(8, false)).fileName.size(), 2u);
    CHECK_EQ(read_cinematic(scene(9, true)).fileName.at(0).fileId, 2222u);
    // v12 moves the type bytes last and the length after the maps; v13 has no voice.
    CHECK_EQ(int(read_cinematic(scene(12, false)).sequence.at(0).trackGroup.at(0).type), 12);
    CHECK_EQ(read_cinematic(scene(13, false)).text.at(0).voiceId, 0u);
    CHECK_EQ(read_cinematic(scene(14, false)).text.at(0).voiceId, 4567u);
    // v15 adds the update script after the maps; v23 moves it before them, with flags.
    CHECK_EQ(read_cinematic(scene(15, false)).sequence.at(0).updateScript, tok("tick"));
    CHECK_EQ(read_cinematic(scene(22, true)).sequence.at(0).flags, 0u);
    CHECK_EQ(read_cinematic(scene(23, true)).sequence.at(0).flags, 3u);
    CHECK_EQ(read_cinematic(scene(23, true)).sequence.at(0).playScript, 0u);
    // v21 adds the scene-level group.
    CHECK_FALSE(read_cinematic(scene(20, false)).trackGroup.has_value());
    CHECK(read_cinematic(scene(21, false)).trackGroup.has_value());
    // v29 alone puts a 16-byte id before a text's name.
    const auto v29 = read_cinematic(scene(29, false));
    CHECK_EQ(cinematic_name(v29.text.at(0).name), std::string("hello"));
    CHECK_EQ(v29.text.at(0).index, 3u);
    CHECK_EQ(v29.text.at(0).voiceId, 4567u);
    CHECK(v29.text.at(0).entries.at(0).text == L"Hello there");
    // v34's species record has no name: 32 bytes, not 40.
    CHECK_EQ(read_cinematic(scene(34, false)).species.at(0).name, 0u);
    // A line of dialogue and a movie subtitle come out of every layout.
    for (int version : {6, 9, 12, 15, 21, 23, 24, 29}) {
        const auto blob = scene(version, version % 2 == 0);
        const auto lines = cinematic_dialogue(read_cinematic(blob));
        CHECK_EQ(lines.size(), 1u);
        if (!lines.empty()) CHECK(lines[0].inlineText == L"Hello there");
        std::vector<SubtitleLine> cues;
        CHECK(parse_cscn_subtitles(blob, cues));
        std::vector<std::pair<uint32_t, int>> refs;
        collect_cscn_filerefs(blob, refs);
        CHECK_EQ(refs.size(), 2u);
    }
}

// Every cut of a file and every single changed byte: an answer, never a crash, and a
// reading that stays inside the chunk.
CM_TEST(cinematic_view, cut_or_changed_bytes_never_crash) {
    size_t read = 0, declined = 0;
    for (int version : {6, 9, 12, 15, 21, 23, 29, 31, 34, 36}) {
        for (bool wide : {false, true}) {
            const auto whole = scene(version, wide);
            for (size_t cut = 0; cut < whole.size(); ++cut) {
                const std::vector<uint8_t> part(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(cut));
                const auto v = read_cinematic(part);
                (v.ok ? read : declined) += 1;
                if (v.ok) CHECK(v.readBytes <= part.size());
            }
            for (size_t at = 0; at < whole.size(); ++at)
                for (uint8_t change : {uint8_t(0xFF), uint8_t(0x80), uint8_t(0x01)}) {
                    auto blob = whole;
                    blob[at] ^= change;
                    const auto v = read_cinematic(blob);
                    (v.ok ? read : declined) += 1;
                    if (v.ok) {
                        CHECK(v.readBytes <= blob.size());
                        (void)cinematic_dialogue(v);
                        (void)cinematic_resources(v);
                    } else {
                        CHECK(v.sequence.empty());
                        CHECK_FALSE(v.error.empty());
                    }
                }
        }
    }
    CHECK(read > 0);
    CHECK(declined > 0);
}

CM_TEST(cinematic_view, a_line_names_its_speaker) {
    std::wstring line;
    CHECK(cinematic_speaker(L"Zojja: Stop right there!", &line) == L"Zojja");
    CHECK(line == L"Stop right there!");
    CHECK(cinematic_speaker(L"Pact Scout Hywel: Two giants.", &line) == L"Pact Scout Hywel");
    CHECK(line == L"Two giants.");
    // Small joining words inside a name, and several speakers at once.
    CHECK(cinematic_speaker(L"Eye of Zhaitan: Fools.") == L"Eye of Zhaitan");
    CHECK(cinematic_speaker(L"Magnus the Bloody Handed: By the way.") == L"Magnus the Bloody Handed");
    CHECK(cinematic_speaker(L"Sayeh al' Rajihd: Welcome.") == L"Sayeh al' Rajihd");
    CHECK(cinematic_speaker(L"VAL-A Golem: Scanning.") == L"VAL-A Golem");
    CHECK(cinematic_speaker(L"Canach, Kasmeer: Agreed.") == L"Canach, Kasmeer");
    // A sentence with a colon is not a name; the line stays whole.
    for (const wchar_t* text : {L"But let's be honest: you knew, in your heart.", L"I know this much: let them hold.",
                                L"Show of faith: done.", L"Phase one: begin.",
                                L"Durmand, our founder, said it best: \"Your power.\"",
                                L"As you embark on your journey, ask yourself: What story shall you tell?",
                                L"the Pale Tree: Welcome.", L"Zojja:", L"Zojja: ", L"Zojja:Stop", L": Stop", L" Zojja: Stop",
                                L"Zojja : Stop", L"Zojja,Canach: Stop", L"Zojja, : Stop", L"One Two Three Four Five Six: Stop",
                                L"Who? Me: yes", L"((Caithe: But we can break free.))", L"No colon here.", L""}) {
        CHECK(cinematic_speaker(text, &line).empty());
        CHECK(line == text);
    }
    // Lower case, scripts without capitals and quotes are not names either.
    for (const wchar_t* text : {L"\u00e9coute: viens", L"\u00fcbrigens: ja", L"\uc798 \ub4e4\uc5b4: \uac00\uc790", L"\u201cZojja: Stop\u201d"}) {
        CHECK(cinematic_speaker(text, &line).empty());
        CHECK(line == text);
    }
    CHECK(cinematic_speaker(L"\u00c9lise: Viens", &line) == L"\u00c9lise");
    CHECK(cinematic_speaker(L"Zojja\u00a0: Arr\u00eatez !", &line) == L"Zojja");  // French spacing
    CHECK(line == L"Arr\u00eatez !");
    // No more than 48 characters of name.
    CHECK(cinematic_speaker(std::wstring(48, L'A') + L": x") == std::wstring(48, L'A'));
    CHECK(cinematic_speaker(std::wstring(49, L'A') + L": x").empty());
}

CM_TEST(cinematic_view, agrees_with_the_track_reader) {
    for (int version = kCinematicFirstVersion; version <= kCinematicLastVersion; ++version)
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
    for (int version : {0, 5, 37}) {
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
    const size_t field = s0 + w.seq.at("trackGroup");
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
    CHECK_FALSE(parse_cscn_tracks(nan)); // legacy projections validate triggers too
    std::vector<std::pair<uint32_t, int>> files{{123, 0}};
    collect_cscn_filerefs(nan, files);
    CHECK(files.empty());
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

CM_TEST(cinematic_view, bounds_aliased_text_entries_and_strings_across_resources) {
    auto aliased = [](uint32_t count, size_t length) {
        Writer w(36, false);
        w.array(w.seq_field(), 1, w.seq_stride());
        const auto texts = w.array(w.texts_field(), count, w.text_stride());
        const auto entries = w.alloc(16 * w.entry_stride());
        for (size_t i = 0; i < count; ++i)
            w.arr(texts + i * w.text_stride() + 16, 16, entries);
        const auto shared = w.alloc(2 * (length + 1));
        for (size_t i = 0; i < length; ++i) w.u8(shared + 2 * i, 'a');
        for (size_t i = 0; i < 16; ++i) w.ptr(entries + i * w.entry_stride(), shared);
        return read_cinematic(w.bytes());
    };
    // 16 x 16 x 4096 UTF-16 units exactly fills the scene budget.
    CHECK_EQ(aliased(16, 4096).text.size(), 16u);
    const auto strings = aliased(17, 4096);
    CHECK(strings.ok);
    CHECK_EQ(strings.sequence.size(), 1u);
    CHECK(strings.text.empty());
    CHECK_EQ(strings.resourceErrors.at(0), "textResource: expanded text length limit exceeded");

    // Even references to empty strings must fit the 65536-entry budget.
    const auto entries = aliased(4097, 0);
    CHECK(entries.ok);
    CHECK(entries.text.empty());
    CHECK_EQ(entries.resourceErrors.at(0), "textResource: expanded text entry limit exceeded");
}

CM_TEST(cinematic_view, repeated_cues_and_loads_bound_their_own_text_copies) {
    auto v = read_cinematic(scene(36, false));
    v.text[0].entries[0].text.assign(4096, L'a');
    auto& t = v.sequence[0].trackGroup[0].track[0];
    t.flagKey.clear();
    for (int i = 0; i < 257; ++i) {
        t.flagKey.push_back({2.f + 2 * i, 1});
        t.flagKey.push_back({3.f + 2 * i, 0});
    }
    std::vector<SubtitleLine> cues;
    CHECK(cinematic_movie_cues(v, cues));
    CHECK_EQ(cues.at(255).text.size(), 4096u);
    CHECK(cues.at(256).text == L"[text truncated]");

    t.flagKey.clear();
    t.triggerKey.resize(257, t.triggerKey.front());
    // One a second: of lines loaded at the same moment only the last is ever on screen.
    for (int i = 0; i < 257; ++i) t.triggerKey[static_cast<size_t>(i)].time = static_cast<float>(i);
    CHECK(cinematic_movie_cues(v, cues));
    CHECK(cues.at(256).text == L"[text truncated]");
    const auto lines = cinematic_dialogue(v);
    CHECK_EQ(lines.at(255).inlineText.size(), 4096u);
    CHECK(lines.at(256).inlineText == L"[text truncated]");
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

// Every line starts at the same time and is shown later, the last one first in the file.
CM_TEST(cinematic_view, dialogue_is_listed_in_the_order_it_is_shown) {
    auto v = read_cinematic(scene(36, true));
    auto& groups = v.sequence[0].trackGroup;
    const auto first = groups[0];
    groups.push_back(first);
    for (size_t g = 0; g < 2; ++g) {
        for (auto& t : groups[g == 0 ? 0 : groups.size() - 1].track) t.flagKey.clear();
        auto& t = groups[g == 0 ? 0 : groups.size() - 1].track[0];
        const float at = g == 0 ? 20.0f : 10.0f;
        t.flagKey = {{at, 1}, {at + 5, 0}};
    }
    const auto lines = cinematic_dialogue(v);
    CHECK_EQ(lines.size(), size_t{2});
    if (lines.size() != 2) return;
    CHECK_NEAR(lines[0].shownFrom, 10.0, 1e-6);
    CHECK_NEAR(lines[1].shownFrom, 20.0, 1e-6);
    CHECK_NEAR(lines[0].time, lines[1].time, 1e-6);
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

CM_TEST(cinematic_view, file_and_subtitle_in_group_513) {
    Writer w(36, false);
    const auto seq = w.array(w.seq_field(), 1, w.seq_stride());
    const auto groups = w.array(seq + 32 + 3 * w.P(), 513, w.group_stride());
    const auto last = groups + 512 * w.group_stride();
    w.u8(last + 12 + 2 * w.A(), 12);
    const auto prop = w.array(last + 12, 1, w.prop_stride());
    w.file(prop + 8, 123456);
    const auto track = w.array(last + 12 + w.A(), 1, w.track_stride());
    w.u8(track + 8 + 3 * w.A(), 40);
    const auto load = w.array(track + 8 + 2 * w.A(), 1, 40);
    w.u64(load + 8, tok("late"));
    const auto text = w.array(w.texts_field(), 1, w.text_stride());
    w.u64(text, tok("late"));
    w.wstr(w.array(text + 16, 1, w.entry_stride()), u"Last group");

    const auto blob = w.bytes();
    const auto v = read_cinematic(blob);
    CHECK(v.ok);
    CHECK_EQ(v.sequence.at(0).trackGroup.size(), 513u);
    std::vector<std::pair<uint32_t, int>> refs;
    collect_cscn_filerefs(blob, refs);
    CHECK_EQ(refs.size(), 1u);
    CHECK_EQ(refs.at(0).first, 123456u);
    std::vector<SubtitleLine> cues;
    CHECK(parse_cscn_subtitles(blob, cues));
    CHECK_EQ(cues.size(), 1u);
    CHECK(cues.at(0).text == L"Last group");
}

CM_TEST(cinematic_view, visibility_can_rise_before_the_first_load) {
    auto v = read_cinematic(scene(36, false));
    auto& track = v.sequence[0].trackGroup[0].track[0];
    track.triggerKey[0].time = 2.14f;
    std::vector<SubtitleLine> cues;
    CHECK(cinematic_movie_cues(v, cues));
    CHECK_EQ(cues.size(), 1u);
    CHECK(cues.at(0).text == L"Hello there");
    CHECK_EQ(cues.at(0).time, 2.0);
    CHECK_EQ(cues.at(0).end_time, 5.0);
}

CM_TEST(cinematic_view, movie_bindings_survive_reuse_and_cues_are_not_load_times) {
    auto v = read_cinematic(scene(31, false));
    auto& group = v.sequence[0].trackGroup[1];
    group.prop.push_back(group.prop.front());
    v.sequence[1].trackGroup.push_back(group);
    const std::vector<std::pair<uint32_t, int>> expected{{123456, 0}, {777, 0}, {123456, 1}, {777, 1}};
    CHECK(cinematic_sequence_files(v) == expected);
    std::vector<SubtitleLine> cues;
    CHECK(cinematic_movie_cues(v, cues));
    CHECK_EQ(cues.size(), 1u);
    CHECK_EQ(cues.at(0).time, 2.0);
    CHECK_EQ(cues.at(0).end_time, 5.0);
    auto& track = v.sequence[0].trackGroup[0].track[0];
    v.text[1].entries.push_back({0, L"Second"});
    track.triggerKey.push_back({1.75f, {}, tok("bye")});
    CHECK(cinematic_movie_cues(v, cues));
    CHECK_EQ(cues.size(), 1u);
    CHECK(cues.at(0).text == L"Second");
    track.flagKey.clear();
    CHECK(cinematic_movie_cues(v, cues));
    CHECK_EQ(cues.size(), 2u);
    CHECK_EQ(cues.at(0).end_time, 1.75);
    CHECK_EQ(cues.at(1).end_time, 7.75);
    const auto lines = cinematic_dialogue(v);
    CHECK_EQ(lines.at(0).time, 1.5f);
    CHECK_EQ(lines.at(0).shownTo, -1.0f);
    CHECK_FALSE(parse_cscn_subtitles({}, cues));
    CHECK(cues.empty());
}

CM_TEST(cinematic_view, channels_depend_on_version_and_group) {
    CHECK_EQ(std::string(cinematic_channel(31, 12, 39).label), "load text");
    // v9 numbers types from 12 up one lower (base 346883); no v10 to v14 file is known.
    CHECK_EQ(std::string(cinematic_channel(9, 9, 29).label), "scale");
    CHECK_EQ(std::string(cinematic_channel(9, 9, 26).label), "angle");
    CHECK_EQ(std::string(cinematic_channel(9, 9, 23).label), "position");
    CHECK_EQ(std::string(cinematic_channel(9, 8, 21).label), "opacity");
    CHECK_EQ(std::string(cinematic_channel(9, 9, 7).label), "tint");
    CHECK_EQ(std::string(cinematic_channel(15, 9, 30).label), "scale");
    CHECK_EQ(std::string(cinematic_channel(12, 9, 29).confidence), "unknown");
    CHECK_EQ(std::string(cinematic_channel(36, 12, 39).confidence), "unknown");
    CHECK_EQ(std::string(cinematic_channel(36, 12, 40).confidence), "strong");
    CHECK_EQ(std::string(cinematic_channel(36, 8, 40).confidence), "unknown");
    CHECK_EQ(std::string(cinematic_channel(36, 2, 13).confidence), "tentative");
    CHECK_EQ(std::string(cinematic_channel(35, 14, 50).label), "gain");
    CHECK_EQ(std::string(cinematic_channel(36, 14, 50).label), "unknown");
    CHECK_EQ(std::string(cinematic_channel(37, 6, 7).label), "unknown");
}

CM_TEST(cinematic_view, seeks_hold_endpoints_and_resolve_ties_in_source_order) {
    const std::vector<CinematicCurveKey> curve{{-2, 0, 0, 8}, {0, 0, -8, 0},
                                                {0, 3, 0, 0}, {1, 5, 0, 0}};
    using enum CinematicTangents;
    CHECK_EQ(cinematic_curve_at(curve, 5, PerSecond), 5.0);
    CHECK_EQ(cinematic_curve_at(curve, -1, Normalized), 2.0); // unclamped overshoot
    CHECK_EQ(cinematic_curve_at(curve, -1, PerSecond), 4.0);
    CHECK_EQ(cinematic_curve_at(curve, 0.5, PerSecond), 4.0);
    CHECK_EQ(cinematic_curve_at(curve, 0, PerSecond), 3.0);
    CHECK_EQ(cinematic_curve_at(curve, -3, Normalized), 0.0);
    const std::vector<CinematicFlagKey> flags{{-2, 0}, {-1, 1}, {0, 1}, {0, 0}};
    CHECK_EQ(cinematic_flag_at(flags, 2), 0.f);
    CHECK_EQ(cinematic_flag_at(flags, -1), 1.f);
    CHECK_EQ(cinematic_flag_at(flags, -1.001), 0.f);
    CHECK_EQ(cinematic_flag_at(flags, -0.001), 1.f);
    CHECK_EQ(cinematic_flag_at(flags, 0), 0.f);
    CHECK_EQ(cinematic_flag_at(flags, -5), 0.f);
}
