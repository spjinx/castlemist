/// @file
/// @brief Real-data checks for the cinematic viewer's reading side
///        (castlemist/extract/cinematic_view.h): one scene by hand, then every CINP of
///        the archive.
///
/// Skips without GW2_TEST_DAT; the census also needs GW2_TEST_INDEX_DB (a scratch copy
/// of the index) to list the CINP entries. The census prints its table; it fails on a
/// supported version that does not read, on counts that differ from parse_cscn_tracks,
/// and on a file reference outside the archive in more than a few places.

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
               props = 0, species = 0, scripts = 0, starts = 0;
    };
    std::map<int, PerVersion> by_version;
    std::map<std::string, size_t> failures;   // why -> count, for the supported versions
    size_t read_errors = 0, mismatches = 0, resource_errors = 0, missing_refs = 0, refs = 0;
    size_t trigger_out_of_length = 0, lines_with_style = 0;
    std::map<uint64_t, size_t> styles;  // token2 of the dialogue triggers, with counts
    std::map<int, size_t> kinds;               // group type -> groups
    size_t voiced_lines = 0, voiced_without_text = 0;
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
            if (v.version >= 30 && v.version <= 36) {
                ++failures[v.error];
                std::fprintf(stderr, "  base %u: %s\n", base, v.error.c_str());
            }
            continue;
        }
        ++p.ok;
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
    std::printf("    ver  files  ok  fail  seqs  groups  tracks  curves  flags  triggers  texts  inline  voices  lines  unplaced  res  props  species  scripts  start\n");
    PerVersion all;
    for (const auto& [ver, p] : by_version) {
        std::printf("    v%-3d %5zu %4zu %5zu %5zu %7zu %7zu %7zu %6zu %9zu %6zu %7zu %7zu %6zu %9zu %4zu %6zu %8zu %8zu %6zu\n", ver, p.files, p.ok,
                    p.failed, p.sequences, p.groups, p.tracks, p.curves, p.flags, p.triggers, p.texts, p.inlineTexts, p.voices, p.lines,
                    p.unplaced, p.resources, p.props, p.species, p.scripts, p.starts);
        all.files += p.files;
        all.ok += p.ok;
        all.failed += p.failed;
        all.triggers += p.triggers;
        all.lines += p.lines;
    }
    std::printf("    total %zu files, %zu read, %zu declined; %zu triggers, %zu dialogue lines\n", all.files, all.ok, all.failed,
                all.triggers, all.lines);
    std::printf("    resources %zu, not in this archive %zu; resource lists that failed %zu\n", refs, missing_refs, resource_errors);
    std::printf("    triggers outside [0, sequence length] %zu; lines with a style (token2) %zu (%zu distinct)\n", trigger_out_of_length,
                lines_with_style, styles.size());
    if (styles.size() <= 16) {
        std::printf("    styles of the dialogue lines:");
        for (const auto& [token, n] : styles) std::printf(" %s:%zu", ex::cinematic_name(token).c_str(), n);
        std::printf("\n");
    }
    std::printf("    voiced lines %zu (%zu without inline text); first bases with one:", voiced_lines, voiced_without_text);
    for (uint32_t b : voiced_bases) std::printf(" %u", b);
    std::printf("\n");
    std::printf("    with a movie %zu (movie sets that differ from the resources %zu); first:", with_movie, movie_disagree);
    for (uint32_t b : movie_bases) std::printf(" %u", b);
    std::printf("\n");
    std::printf("    group types:");
    for (const auto& [type, n] : kinds) std::printf(" %d:%zu", type, n);
    std::printf("\n");

    // Every supported version reads; the ones before v30 are declined by version only.
    size_t supported_failures = 0;
    for (const auto& [w, n] : failures) supported_failures += n;
    CHECK_EQ(supported_failures, size_t{0});
    CHECK_EQ(mismatches, size_t{0});
    CHECK_EQ(read_errors, size_t{0});
    CHECK_EQ(resource_errors, size_t{0});
    for (const auto& [ver, p] : by_version)
        if (ver < 30 || ver > 36) CHECK_EQ(p.ok, size_t{0});
}
