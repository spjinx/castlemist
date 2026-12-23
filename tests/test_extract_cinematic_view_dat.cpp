/// @file
/// @brief Real-data checks for the cinematic viewer's reading side
///        (castlemist/extract/cinematic_view.h): one scene by hand, then every CINP of
///        the archive.
///
/// Skips without GW2_TEST_DAT; the census also needs GW2_TEST_INDEX_DB (a scratch copy
/// of the index) to list the CINP entries. The census prints its table; it fails on a
/// supported version (v6 to v36) that does not read, on a file whose records the layout
/// does not account for to the last byte and the last pointer, and on counts that
/// differ from parse_cscn_tracks.

#include "gw2_fixture.h"
#include "test_framework.h"

#include "castlemist/db/archive_identity.h"
#include "castlemist/db/index_db.h"
#include "castlemist/extract/cinematic.h"
#include "castlemist/extract/cinematic_view.h"
#include "extract/internal.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace ex = castlemist::extract;
namespace gw2 = castlemist::test::gw2;

namespace {

Gw2Dat& shared_dat() {
    static Gw2Dat dat;
    static int state = 0;  // 0 untried, 1 open, 2 absent
    if (state == 0) {
        state = 2;
        const char* path = std::getenv("GW2_TEST_DAT");
        if (!castlemist::test::gate_data_free() && path && *path) {
            try {
                load_dat_file(dat, path);
                if (!dat.mft_data_list.empty()) state = 1;
            } catch (const std::exception&) {
            }
        }
    }
    if (state != 1) SKIP_NO_DATA("no Gw2.dat (set GW2_TEST_DAT)");
    return dat;
}

struct Counts {
    size_t parse_groups = 0, parse_curves = 0, parse_flags = 0;
};

Counts track_reader_counts(const ex::CinematicTracks& t) {
    Counts c;
    auto group = [&](const ex::CinematicGroup& g) {
        ++c.parse_groups;
        for (const auto& tr : g.track) {
            c.parse_curves += tr.curveKey.size();
            c.parse_flags += tr.flagKey.size();
        }
    };
    for (const auto& s : t.sequence)
        for (const auto& g : s.trackGroup) group(g);
    if (t.trackGroup) group(*t.trackGroup);
    return c;
}

} // namespace

// fileId 50116 (v33): the scene the track census pinned at 521 groups in one sequence.
CM_TEST(cinematic_view_dat, a_known_scene_reads_whole) {
    Gw2Dat& dat = shared_dat();
    const std::vector<uint8_t> bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, 50116, "CINP"));
    const ex::CinematicView v = ex::read_cinematic(bytes);
    CHECK(v.ok);
    CHECK_EQ(v.version, 33);
    CHECK_EQ(v.sequence.size(), size_t{1});
    if (v.sequence.empty()) return;
    CHECK_EQ(v.sequence[0].trackGroup.size(), size_t{521});
    CHECK_EQ(v.trackCount(), size_t{8415});
    CHECK_EQ(v.curveKeyCount(), size_t{9635});
    CHECK_EQ(v.flagKeyCount(), size_t{1469});
    CHECK(v.sequence[0].length > 0.0f);
    CHECK(v.resourceErrors.empty());
}

// Base 337908 at the audit. These files first appear after group 512.
CM_TEST(cinematic_view_dat, movie_helper_reaches_the_last_nine_groups) {
    auto& dat = shared_dat();
    const auto bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, 50116, "CINP"));
    std::vector<std::pair<uint32_t, int>> refs;
    ex::collect_cscn_filerefs(bytes, refs);
    const std::set<std::pair<uint32_t, int>> files(refs.begin(), refs.end());
    for (uint32_t id : {49450, 50105, 50106, 50107, 50108, 50109, 50115})
        CHECK(files.count({id, 0}));
}

// Base 345658. The v31 text load and property layouts match the later records.
CM_TEST(cinematic_view_dat, v31_text_and_property_paths) {
    auto& dat = shared_dat();
    const auto bytes = gw2::row_bytes(dat, FIXTURE_ROW(dat, 51888, "CINP"));
    const auto v = ex::read_cinematic(bytes);
    CHECK(v.ok);
    CHECK_EQ(v.version, 31);
    const auto& track = v.sequence.at(0).trackGroup.at(3).track.at(0);
    CHECK_EQ(int(track.type), 39);
    CHECK(!track.triggerKey.empty());
    std::vector<SubtitleLine> cues;
    CHECK(ex::parse_cscn_subtitles(bytes, cues));
    CHECK(!cues.at(0).text.empty());
    const auto files = ex::cinematic_sequence_files(v);
    CHECK_EQ(files.at(0).first, 42915u);
    CHECK_EQ(files.at(0).second, 0);
    CHECK_EQ(track.triggerKey.at(0).token1, 35050209705ULL);
}

CM_TEST(cinematic_view_dat, standalone_movie_uses_its_sequence_visibility) {
    auto& dat = shared_dat();
    const auto base = FIXTURE_ROW(dat, 930218, "CINP") + 1;
    const auto v = ex::read_cinematic(gw2::row_bytes(dat, base - 1));
    CHECK_EQ(v.sequence.size(), 5u); // four movies and one filter-only sequence
    CHECK_NEAR(ex::cinematic_dialogue(v).at(0).time, 0.08333, 1e-4);
    std::vector<SubtitleLine> cues;
    CHECK_EQ(find_video_subtitles(dat.file_info.file_path, {base}, 930214, cues), base);
    CHECK_NEAR(cues.at(0).time, 5.70, 1e-4);
    CHECK_NEAR(cues.at(0).end_time, 7.10, 1e-4);
    for (const auto& cue : cues) CHECK_EQ(cue.sequence, 0);
    CHECK_EQ(find_video_subtitles(dat.file_info.file_path, {base}, 930215, cues), 0u);
    CHECK(cues.empty());
}

// Base 68534. Only the key frames are known. Neither midpoint is a client capture.
CM_TEST(cinematic_view_dat, directid_tangent_units) {
    auto& dat = shared_dat();
    const auto v = ex::read_cinematic(gw2::row_bytes(dat, FIXTURE_ROW(dat, 47718, "CINP")));
    CHECK(v.ok);
    CHECK_EQ(v.version, 35);
    const auto& g = v.sequence.at(1).trackGroup.at(196);
    CHECK_EQ(ex::cinematic_name(g.name), std::string("directid"));
    for (const auto& track : g.track) {
        if (track.type != 9) continue;
        const auto& k = track.curveKey;
        CHECK_NEAR(k.at(0).time, 0.751953, 1e-5);
        CHECK_NEAR(k.at(1).time, 34.021378, 1e-5);
        CHECK_NEAR(k.at(0).outTangent, 92, 1e-4);
        CHECK_EQ(k.at(1).inTangent, 0.f);
        using enum ex::CinematicTangents;
        for (auto units : {Normalized, PerSecond}) {
            CHECK_EQ(ex::cinematic_curve_at(k, k[0].time, units), 163.0);
            CHECK_EQ(ex::cinematic_curve_at(k, k[1].time, units), 255.0);
        }
        const double mid = (double(k[0].time) + k[1].time) / 2;
        CHECK_NEAR(ex::cinematic_curve_at(k, mid, Normalized), 220.50, 0.001);
        CHECK_NEAR(ex::cinematic_curve_at(k, mid, PerSecond), 591.59835, 0.001);
        return;
    }
    CHECK(false);
}

// Every CINP the index lists: what reads, what does not and why, and the totals.
CM_TEST(cinematic_view_dat, census_of_every_cinematic) {
    Gw2Dat& dat = shared_dat();
    const char* idx = std::getenv("GW2_TEST_INDEX_DB");
    if (!idx || !*idx) SKIP_NO_DATA("needs GW2_TEST_INDEX_DB (a scratch copy of the index)");
    std::string err;
    const std::string s = idx;
    if (!castlemist::db::open(std::wstring(s.begin(), s.end()), err)) SKIP_NO_DATA("GW2_TEST_INDEX_DB did not open: " + err);
    castlemist::db::bind_archive(castlemist::db::archive_identity_of(dat).to_string());
    std::string why;
    if (!castlemist::db::usable_for_archive(&why)) {
        castlemist::db::bind_archive("");
        castlemist::db::close();
        SKIP_NO_DATA("GW2_TEST_INDEX_DB is not an index of this Gw2.dat: " + why);
    }
    const std::vector<uint32_t> bases = castlemist::db::query_base_ids("", "CINP", 0, false, false, 100000);
    castlemist::db::bind_archive("");
    castlemist::db::close();
    CHECK(!bases.empty());

    struct PerVersion {
        size_t files = 0, ok = 0, failed = 0, sequences = 0, groups = 0, tracks = 0, curves = 0, flags = 0,
               triggers = 0, texts = 0, inlineTexts = 0, voices = 0, lines = 0, unplaced = 0, resources = 0,
               props = 0, species = 0, scripts = 0, starts = 0, whole = 0, wide = 0, pointers = 0;
    };
    std::map<int, PerVersion> by_version;
    std::map<std::string, size_t> failures;   // why -> count, for the supported versions
    size_t read_errors = 0, mismatches = 0, resource_errors = 0, missing_refs = 0, refs = 0;
    size_t trigger_out_of_length = 0, lines_with_style = 0;
    std::map<uint64_t, size_t> styles;  // token2 of the dialogue triggers, with counts
    std::map<int, size_t> kinds;               // group type -> groups
    size_t voiced_lines = 0, voiced_without_text = 0;
    size_t named_lines = 0, named_voiced = 0;  // lines whose own text names the speaker
    std::vector<uint32_t> named_bases;
    size_t damaged_files = 0, damaged_reads = 0, damaged_ok = 0;
    std::vector<uint32_t> voiced_bases;        // the first few with a voiced line, for the tour
    // Movies: the classic player's reader (collect_cscn_filerefs) against our resources.
    size_t with_movie = 0, movie_disagree = 0;
    std::vector<uint32_t> movie_bases;
    for (uint32_t base : bases) {
        if (base == 0 || base > dat.mft_data_list.size()) {
            ++read_errors;
            continue;
        }
        std::vector<uint8_t> bytes;
        try {
            bytes = gw2::row_bytes(dat, base - 1);
        } catch (const std::exception&) {
            ++read_errors;
            continue;
        }
        const ex::CinematicView v = ex::read_cinematic(bytes);
        PerVersion& p = by_version[v.version];
        ++p.files;
        if (!v.ok) {
            ++p.failed;
            if (v.version >= ex::kCinematicFirstVersion && v.version <= ex::kCinematicLastVersion) {
                ++failures[v.error];
                std::fprintf(stderr, "  base %u: %s\n", base, v.error.c_str());
            }
            continue;
        }
        ++p.ok;
        // The layout accounts for the chunk when the last byte read is the last record byte.
        const bool whole = v.readBytes <= v.dataBytes && v.dataBytes - v.readBytes < 4;
        p.whole += whole ? 1 : 0;
        p.pointers += v.pointersRead == v.pointersListed ? 1 : 0;
        if (v.pointersRead != v.pointersListed)
            std::fprintf(stderr, "  base %u (v%d): followed %zu pointers, the chunk lists %zu\n", base, v.version, v.pointersRead, v.pointersListed);
        p.wide += v.pointerSize == 8 ? 1 : 0;
        if (!whole)
            std::fprintf(stderr, "  base %u (v%d): read to %zu, records end at %zu\n", base, v.version, v.readBytes, v.dataBytes);
        p.sequences += v.sequence.size();
        p.groups += v.groupCount();
        p.tracks += v.trackCount();
        p.curves += v.curveKeyCount();
        p.flags += v.flagKeyCount();
        p.triggers += v.triggerKeyCount();
        p.texts += v.text.size();
        p.species += v.species.size();
        p.scripts += v.script.size();
        p.starts += v.startIndex >= 0 ? 1 : 0;
        for (const auto& t : v.text) {
            bool has = false;
            for (const auto& e : t.entries) has = has || !e.text.empty();
            p.inlineTexts += has ? 1 : 0;
            p.voices += t.voiceId ? 1 : 0;
        }
        const auto lines = ex::cinematic_dialogue(v);
        p.lines += lines.size();
        p.unplaced += ex::cinematic_unplaced_texts(v).size();
        bool voiced = false;
        for (const auto& l : lines) {
            const bool named = !ex::cinematic_speaker(l.inlineText).empty();
            named_lines += named ? 1 : 0;
            named_voiced += named && l.voiceId ? 1 : 0;
            if (named && named_bases.size() < 5 && (named_bases.empty() || named_bases.back() != base)) named_bases.push_back(base);
            if (l.voiceId) {
                ++voiced_lines;
                voiced = true;
                voiced_without_text += l.inlineText.empty() ? 1 : 0;
            }
        }
        if (voiced && voiced_bases.size() < 5) voiced_bases.push_back(base);
        for (const auto& l : lines)
            if (l.style) {
                ++lines_with_style;
                if (styles.size() < 4096 || styles.count(l.style)) ++styles[l.style];
            }
        const auto res = ex::cinematic_resources(v);
        p.resources += res.size();
        for (const auto& r : res) {
            ++refs;
            if (!get_by_base_id(dat, r.fileId)) ++missing_refs;
        }
        resource_errors += v.resourceErrors.empty() ? 0 : 1;
        // Cut and changed copies of real files: every older one and each 25th of the rest.
        // Nothing to compare the result with; the reading must end, inside the bytes.
        if (v.version < 30 || damaged_files % 25 == 0 || v.version == 30) {
            uint32_t rng = base * 2654435761u + 1;
            auto next = [&] { return rng = rng * 1664525u + 1013904223u; };
            for (int i = 0; i < 48; ++i) {
                std::vector<uint8_t> part(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(next() % bytes.size()));
                const auto d = ex::read_cinematic(part);
                ++damaged_reads;
                damaged_ok += d.ok ? 1 : 0;
                if (d.ok) CHECK(d.readBytes <= part.size());
            }
            for (int i = 0; i < 160; ++i) {
                std::vector<uint8_t> changed = bytes;
                // Half of them in the scene and its first records, where the counts are.
                const size_t at = next() % (i % 2 ? changed.size() : std::min<size_t>(changed.size(), 2048));
                changed[at] ^= static_cast<uint8_t>(1u << (next() % 8)) | static_cast<uint8_t>(i % 3 == 0 ? 0x80 : 0);
                const auto d = ex::read_cinematic(changed);
                ++damaged_reads;
                damaged_ok += d.ok ? 1 : 0;
                if (d.ok) {
                    CHECK(d.readBytes <= changed.size());
                    (void)ex::cinematic_dialogue(d);
                    (void)ex::cinematic_resources(d);
                }
            }
        }
        ++damaged_files;
        {
            std::vector<std::pair<uint32_t, int>> old_refs;
            ex::collect_cscn_filerefs(bytes, old_refs);
            std::set<uint32_t> old_movies, new_movies;
            for (const auto& [fid, seq] : old_refs)
                if (ex::peek_is_bink_fileid(dat, fid)) old_movies.insert(fid);
            for (const auto& r : res)
                if (old_movies.count(r.fileId) || ex::peek_is_bink_fileid(dat, r.fileId)) new_movies.insert(r.fileId);
            if (!old_movies.empty()) {
                ++with_movie;
                if (movie_bases.size() < 5) movie_bases.push_back(base);
            }
            movie_disagree += old_movies == new_movies ? 0 : 1;
        }
        for (const auto& seq : v.sequence)
            for (const auto& g : seq.trackGroup) {
                ++kinds[g.type];
                p.props += g.prop.size();
                for (const auto& t : g.track)
                    for (const auto& k : t.triggerKey)
                        if (k.time < -0.001f || k.time > seq.length + 0.001f) ++trigger_out_of_length;
            }
        // The same timeline as the track reader.
        const auto tracks = ex::parse_cscn_tracks(bytes);
        if (!tracks) {
            ++mismatches;
            std::fprintf(stderr, "  base %u: read here, not by parse_cscn_tracks\n", base);
            continue;
        }
        const Counts c = track_reader_counts(*tracks);
        if (c.parse_groups != v.groupCount() || c.parse_curves != v.curveKeyCount() || c.parse_flags != v.flagKeyCount()) {
            ++mismatches;
            std::fprintf(stderr, "  base %u: counts differ from parse_cscn_tracks\n", base);
        }
    }

    std::printf("    %zu CINP entries, %zu unreadable from the archive\n", bases.size(), read_errors);
    std::printf("    ver  files  ok  fail  whole  ptrs  64bit  seqs  groups  tracks  curves  flags  triggers  texts  inline  voices  lines  unplaced  res  props  species  scripts  start\n");
    PerVersion all;
    for (const auto& [ver, p] : by_version) {
        std::printf("    v%-3d %5zu %4zu %5zu %6zu %5zu %6zu %5zu %7zu %7zu %7zu %6zu %9zu %6zu %7zu %7zu %6zu %9zu %4zu %6zu %8zu %8zu %6zu\n", ver, p.files, p.ok,
                    p.failed, p.whole, p.pointers, p.wide, p.sequences, p.groups, p.tracks, p.curves, p.flags, p.triggers, p.texts, p.inlineTexts, p.voices, p.lines,
                    p.unplaced, p.resources, p.props, p.species, p.scripts, p.starts);
        all.files += p.files;
        all.ok += p.ok;
        all.failed += p.failed;
        all.whole += p.whole;
        all.pointers += p.pointers;
        all.triggers += p.triggers;
        all.lines += p.lines;
    }
    std::printf("    total %zu files, %zu read, %zu declined; %zu triggers, %zu dialogue lines\n", all.files, all.ok, all.failed,
                all.triggers, all.lines);
    std::printf("    read to the last record byte: %zu of %zu; every listed pointer followed: %zu of %zu\n", all.whole, all.ok,
                all.pointers, all.ok);
    std::printf("    resources %zu, not in this archive %zu; resource lists that failed %zu\n", refs, missing_refs, resource_errors);
    std::printf("    triggers outside [0, sequence length] %zu; lines with a style (token2) %zu (%zu distinct)\n", trigger_out_of_length,
                lines_with_style, styles.size());
    if (styles.size() <= 16) {
        std::printf("    styles of the dialogue lines:");
        for (const auto& [token, n] : styles) std::printf(" %s:%zu", ex::cinematic_name(token).c_str(), n);
        std::printf("\n");
    }
    std::printf("    lines whose text names the speaker %zu of %zu (%zu of the %zu voiced); first bases with one:", named_lines,
                all.lines, named_voiced, voiced_lines);
    for (uint32_t b : named_bases) std::printf(" %u", b);
    std::printf("\n");
    std::printf("    cut or changed copies read %zu (%zu still read as a scene), none crashed\n", damaged_reads, damaged_ok);
    std::printf("    voiced lines %zu (%zu without inline text); first bases with one:", voiced_lines, voiced_without_text);
    for (uint32_t b : voiced_bases) std::printf(" %u", b);
    std::printf("\n");
    std::printf("    with a movie %zu (movie sets that differ from the resources %zu); first:", with_movie, movie_disagree);
    for (uint32_t b : movie_bases) std::printf(" %u", b);
    std::printf("\n");
    std::printf("    group types:");
    for (const auto& [type, n] : kinds) std::printf(" %d:%zu", type, n);
    std::printf("\n");

    // Every file reads, and the layout accounts for each one to the last record byte and
    // the last pointer field its own table lists.
    size_t supported_failures = 0;
    for (const auto& [w, n] : failures) supported_failures += n;
    CHECK_EQ(all.files, size_t{1457});
    CHECK_EQ(all.ok, size_t{1457});
    CHECK_EQ(all.whole, all.ok);
    CHECK_EQ(all.pointers, all.ok);
    CHECK_EQ(all.triggers, size_t{8715});
    CHECK_EQ(all.lines, size_t{1852});
    CHECK_EQ(supported_failures, size_t{0});
    CHECK_EQ(mismatches, size_t{0});
    CHECK_EQ(read_errors, size_t{0});
    CHECK_EQ(resource_errors, size_t{0});
    // The older layouts the archive has (2026-12): 32 files in twelve versions.
    const std::map<int, size_t> older{{6, 1}, {8, 1}, {9, 4}, {15, 7}, {17, 1}, {18, 3}, {20, 2}, {21, 4}, {25, 4}, {27, 3}, {28, 1}, {29, 1}};
    size_t older_ok = 0;
    for (const auto& [ver, p] : by_version) {
        CHECK(ver >= ex::kCinematicFirstVersion && ver <= ex::kCinematicLastVersion);
        if (ver >= 30) continue;
        older_ok += p.ok;
        const auto it = older.find(ver);
        CHECK(it != older.end());
        if (it != older.end()) CHECK_EQ(p.ok, it->second);
    }
    CHECK_EQ(older_ok, size_t{32});
    CHECK_EQ(named_lines, size_t{418});
    CHECK_EQ(named_voiced, size_t{12});
    CHECK(damaged_reads > 10000);
}

// File 52504 (base 346843), v8: type bytes first, a file name list, no crc, no voice ids.
CM_TEST(cinematic_view_dat, an_old_v8_scene_reads_whole) {
    Gw2Dat& dat = shared_dat();
    const auto v = ex::read_cinematic(gw2::row_bytes(dat, FIXTURE_ROW(dat, 52504, "CINP")));
    CHECK(v.ok);
    CHECK_EQ(v.version, 8);
    CHECK_EQ(v.sequence.size(), 1u);
    CHECK_EQ(v.sequence.at(0).trackGroup.size(), 4u);
    CHECK_EQ(v.trackCount(), 39u);
    CHECK_EQ(v.curveKeyCount(), 30u);
    CHECK_EQ(v.triggerKeyCount(), 1u);
    CHECK_FALSE(v.trackGroup.has_value());
    CHECK_EQ(v.startIndex, 0);
    CHECK(v.sequence.at(0).length > 0.0f);
    bool model = false;
    for (const auto& g : v.sequence.at(0).trackGroup)
        if (ex::cinematic_name(g.name) == "model") {
            model = true;
            CHECK_EQ(g.prop.size(), 22u);
            CHECK_EQ(g.track.size(), 16u);
            CHECK(g.kind == ex::CinematicGroupKind::Unknown);  // v6 to v8 kinds are not labelled
        }
    CHECK(model);
    CHECK(v.readBytes <= v.dataBytes && v.dataBytes - v.readBytes < 4);
    CHECK_EQ(v.pointersRead, v.pointersListed);
    for (const auto& r : ex::cinematic_resources(v)) CHECK(get_by_base_id(dat, r.fileId) != 0);
}

// File 154766 (base 384899), v15: an update script, text without voices, kinds that
// agree with the group names.
CM_TEST(cinematic_view_dat, an_old_v15_scene_has_its_lines_and_kinds) {
    Gw2Dat& dat = shared_dat();
    const auto v = ex::read_cinematic(gw2::row_bytes(dat, FIXTURE_ROW(dat, 154766, "CINP")));
    CHECK(v.ok);
    CHECK_EQ(v.version, 15);
    const auto lines = ex::cinematic_dialogue(v);
    CHECK_EQ(lines.size(), 2u);
    bool success = false, fail = false;
    for (const auto& l : lines) {
        success = success || l.inlineText.rfind(L"SUCCESS!", 0) == 0;
        fail = fail || l.inlineText == L"FAIL!";
        CHECK_EQ(l.voiceId, 0u);
        CHECK_EQ(ex::cinematic_name(l.style), std::string("hw large"));
    }
    CHECK(success);
    CHECK(fail);
    size_t checked = 0;
    for (const auto& seq : v.sequence)
        for (const auto& g : seq.trackGroup) {
            const std::string name = ex::cinematic_name(g.name);
            using enum ex::CinematicGroupKind;
            const std::pair<const char*, ex::CinematicGroupKind> expected[] = {
                {"image", Image}, {"framing", Framing}, {"script", Script}, {"text", Text}, {"model", Model}};
            for (const auto& [prefix, kind] : expected)
                if (name.rfind(prefix, 0) == 0) {
                    CHECK(g.kind == kind);
                    ++checked;
                }
        }
    CHECK(checked > 20);
    std::vector<SubtitleLine> cues;
    CHECK(ex::parse_cscn_subtitles(gw2::row_bytes(dat, FIXTURE_ROW(dat, 154766, "CINP")), cues));
}

// File 51890 (base 345667), v29: the one layout with a 16-byte id before a text's name.
CM_TEST(cinematic_view_dat, the_v29_text_record) {
    Gw2Dat& dat = shared_dat();
    const auto v = ex::read_cinematic(gw2::row_bytes(dat, FIXTURE_ROW(dat, 51890, "CINP")));
    CHECK(v.ok);
    CHECK_EQ(v.version, 29);
    CHECK_EQ(v.text.size(), 2u);
    const auto lines = ex::cinematic_dialogue(v);
    CHECK_EQ(lines.size(), 4u);
    bool name = false;
    for (const auto& l : lines) {
        if (ex::cinematic_name(v.text.at(static_cast<size_t>(l.text)).name) != "txname") continue;
        name = true;
        CHECK(l.inlineText == L"Ettin Veteran");
        CHECK_EQ(ex::cinematic_name(l.style), std::string("heading a"));
    }
    CHECK(name);
    CHECK_EQ(v.pointersRead, v.pointersListed);
}

// File 216295 (base 386044), v33: six unvoiced lines that each name who speaks.
CM_TEST(cinematic_view_dat, lines_that_name_their_speaker) {
    Gw2Dat& dat = shared_dat();
    const auto v = ex::read_cinematic(gw2::row_bytes(dat, FIXTURE_ROW(dat, 216295, "CINP")));
    CHECK(v.ok);
    std::map<std::wstring, size_t> speakers;
    for (const auto& l : ex::cinematic_dialogue(v)) {
        std::wstring line;
        const std::wstring who = ex::cinematic_speaker(l.inlineText, &line);
        ++speakers[who];
        if (line.rfind(L"Stop right there!", 0) == 0) CHECK(who == L"Zojja");
    }
    CHECK_EQ(speakers[L"Zojja"], 2u);
    CHECK_EQ(speakers[L"Shodd"], 2u);
    CHECK_EQ(speakers[L"Mysterious Stranger"], 2u);
    CHECK_EQ(speakers[L""], 0u);
}
