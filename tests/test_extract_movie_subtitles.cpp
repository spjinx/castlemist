/// @file
/// @brief When a movie's subtitles show (castlemist/extract/movie_subtitles.h), on
///        hand-made scenes: no archive, no Bink runtime.

#include "test_framework.h"

#include "castlemist/core/bytes.h"
#include "castlemist/extract/movie_subtitles.h"

#include <limits>
#include <string>
#include <vector>

using namespace castlemist::extract;

namespace {

constexpr uint32_t kMovie = 5001, kOther = 5002;

/// A scene of one sequence, 100 s: a group playing kMovie, then a text group.
struct Scene {
    CinematicView view;
    Scene() {
        view.ok = true;
        CinematicSequenceView seq;
        seq.length = 100.0f;
        seq.trackGroup.resize(2);
        for (auto& g : seq.trackGroup) g.track.resize(1);
        seq.trackGroup[0].prop.push_back({0, kMovie, 0});
        view.sequence.push_back(seq);
    }
    CinematicTrackView& movie() { return view.sequence[0].trackGroup[0].track[0]; }
    CinematicTrackView& lines(size_t group = 1) {
        auto& groups = view.sequence[0].trackGroup;
        while (groups.size() <= group) groups.emplace_back().track.resize(1);
        return groups[group].track[0];
    }
    /// A line named @p name with @p text, loaded at @p at.
    void line(uint64_t name, const std::wstring& text, float at, size_t group = 1) {
        CinematicText t;
        t.name = name;
        t.entries.push_back({0, text});
        view.text.push_back(t);
        CinematicTrigger k;
        k.time = at;
        k.token1 = name;
        lines(group).triggerKey.push_back(k);
    }
    MovieSubtitles read() {
        const auto uses = movie_uses(view, {kMovie});
        CHECK_EQ(uses.size(), size_t{1});
        return movie_subtitles(view, uses.at(0), [](const CinematicText& t) {
            return SubtitleText{SubtitleText::State::Readable, t.entries.at(0).text};
        });
    }
};

void check_line(const SubtitleLine& l, double from, double to, const wchar_t* text) {
    CHECK_NEAR(l.time, from, 1e-4);
    CHECK_NEAR(l.end_time, to, 1e-4);
    CHECK(l.text == text);
}

} // namespace

// The flag, not the trigger, says when a line shows (the Heart of Thorns trailer).
CM_TEST(movie_subtitles, flag_windows_give_start_and_end) {
    Scene s;
    s.line(1, L"one", 0.08f);
    s.line(2, L"two", 7.33f);
    s.lines().flagKey = {{0.0f, 0.0f}, {5.7f, 1.0f}, {7.1f, 0.0f}, {11.8f, 1.0f}, {15.2f, 0.0f}};
    const MovieSubtitles m = s.read();
    CHECK_EQ(m.lines.size(), size_t{2});
    check_line(m.lines[0], 5.7, 7.1, L"one");
    check_line(m.lines[1], 11.8, 15.2, L"two");
}

// Most movies: the flag goes on once and stays on, each line replacing the one before.
CM_TEST(movie_subtitles, a_flag_left_on_shows_every_line_until_the_next) {
    Scene s;
    s.line(1, L"Commander.", 3.0f);
    s.line(2, std::wstring(120, L'x'), 6.0f);  // 11 s, past the old 6 s cut
    s.line(3, L"last", 17.0f);
    s.lines().flagKey = {{0.0f, 1.0f}};
    const MovieSubtitles m = s.read();
    CHECK_EQ(m.lines.size(), size_t{3});
    check_line(m.lines[0], 3.0, 6.0, L"Commander.");
    CHECK_NEAR(m.lines[1].time, 6.0, 1e-4);
    CHECK_NEAR(m.lines[1].end_time, 17.0, 1e-4);
    check_line(m.lines[2], 17.0, 23.0, L"last");  // nothing ends it: the hold does
    // The same with no flag at all.
    s.lines().flagKey.clear();
    CHECK_EQ(s.read().lines.size(), size_t{3});
    check_line(s.read().lines[0], 3.0, 6.0, L"Commander.");
}

CM_TEST(movie_subtitles, lines_loaded_inside_one_closed_window_all_show) {
    Scene s;
    s.line(1, L"one", 2.0f);
    s.line(2, L"two", 5.0f);
    s.lines().flagKey = {{0.0f, 1.0f}, {9.0f, 0.0f}};
    const MovieSubtitles m = s.read();
    CHECK_EQ(m.lines.size(), size_t{2});
    check_line(m.lines[0], 2.0, 5.0, L"one");
    check_line(m.lines[1], 5.0, 9.0, L"two");
}

// A trigger that names nothing takes the line away before its hold is over; it never keeps one longer.
CM_TEST(movie_subtitles, an_empty_trigger_ends_the_line) {
    Scene s;
    s.line(1, L"one", 1.0f);
    s.line(2, L"two", 10.0f);
    for (float at : {0.0f, 3.0f, 40.0f}) {
        CinematicTrigger none;
        none.time = at;
        s.lines().triggerKey.push_back(none);
    }
    const MovieSubtitles m = s.read();
    CHECK_EQ(m.lines.size(), size_t{2});
    check_line(m.lines[0], 1.0, 3.0, L"one");
    check_line(m.lines[1], 10.0, 16.0, L"two");
}

CM_TEST(movie_subtitles, a_flag_key_without_a_real_time_is_left_out) {
    Scene s;
    s.line(1, L"one", 1.0f);
    s.lines().flagKey = {{1.0f, 1.0f}, {std::numeric_limits<float>::infinity(), 0.0f}};
    check_line(s.read().lines.at(0), 1.0, 7.0, L"one");
}

// A line nothing ends gives way to another group's line and does not come back after it.
CM_TEST(movie_subtitles, an_open_line_gives_way_to_another_group) {
    Scene s;
    s.line(1, std::wstring(200, L'a'), 1.0f, 1);
    s.line(2, L"two", 4.0f, 2);
    s.lines(1).flagKey = {{1.0f, 1.0f}};
    s.lines(2).flagKey = {{4.0f, 1.0f}, {5.0f, 0.0f}};
    const MovieSubtitles m = s.read();
    CHECK_EQ(m.lines.size(), size_t{2});
    CHECK_NEAR(m.lines[0].end_time, 4.0, 1e-4);
    CHECK_EQ(subtitle_at(m.lines, 4.5), 1);
    CHECK_EQ(subtitle_at(m.lines, 5.5), -1);
}

// A movie that starts later in the scene: its lines count from its own first frame, and
// those before or after it are not its own.
CM_TEST(movie_subtitles, lines_are_timed_from_the_movies_first_frame) {
    Scene s;
    s.movie().flagKey = {{12.0f, 0.0f}, {20.0f, 1.0f}, {40.0f, 0.0f}};
    s.line(1, L"before", 5.0f, 1);
    s.line(2, L"across", 18.0f, 2);
    s.line(3, L"inside", 30.0f, 3);
    s.line(4, L"after", 45.0f, 4);
    s.lines(1).flagKey = {{5.0f, 1.0f}, {8.0f, 0.0f}};
    s.lines(2).flagKey = {{18.0f, 1.0f}, {23.0f, 0.0f}};
    s.lines(3).flagKey = {{30.0f, 1.0f}, {32.0f, 0.0f}};
    s.lines(4).flagKey = {{45.0f, 1.0f}, {47.0f, 0.0f}};
    const MovieSubtitles m = s.read();
    CHECK_EQ(m.lines.size(), size_t{2});
    check_line(m.lines[0], 0.0, 3.0, L"across");
    check_line(m.lines[1], 10.0, 12.0, L"inside");
}

CM_TEST(movie_subtitles, only_the_sequence_that_plays_the_movie_counts) {
    Scene s;
    s.line(1, L"mine", 1.0f);
    s.view.sequence.push_back(s.view.sequence[0]);
    s.view.sequence[1].trackGroup[0].prop[0].fileId = kOther;
    const auto uses = movie_uses(s.view, {kMovie});
    CHECK_EQ(uses.size(), size_t{1});
    CHECK_EQ(uses[0].sequence, 0);
    CHECK_EQ(movie_uses(s.view, {kMovie, kOther}).size(), size_t{2});
    CHECK(movie_uses(s.view, {777}).empty());
}

// Locked and missing lines are counted and never given as text.
CM_TEST(movie_subtitles, locked_and_missing_lines_are_counted_not_shown) {
    Scene s;
    s.line(1, L"a", 1.0f);
    s.line(2, L"b", 3.0f);
    s.line(3, L"c", 5.0f);
    using State = SubtitleText::State;
    const MovieSubtitles m = movie_subtitles(s.view, movie_uses(s.view, {kMovie}).at(0), [](const CinematicText& t) {
        return t.name == 1   ? SubtitleText{State::Locked, L"garbage"}
               : t.name == 2 ? SubtitleText{State::Missing, {}}
                             : SubtitleText{State::Readable, L"c"};
    });
    CHECK_EQ(m.locked, size_t{1});
    CHECK_EQ(m.missing, size_t{1});
    CHECK_EQ(m.lines.size(), size_t{1});
    CHECK(m.lines[0].text == L"c");
}

CM_TEST(movie_subtitles, the_line_at_a_time) {
    const std::vector<SubtitleLine> lines = {{1.0, 3.0, 0, L"a"}, {2.5, 4.0, 0, L"b"}, {6.0, 7.0, 0, L"c"}};
    CHECK_EQ(subtitle_at(lines, 0.0), -1);
    CHECK_EQ(subtitle_at(lines, 1.0), 0);
    CHECK_EQ(subtitle_at(lines, 2.6), 1);  // the later one, where two overlap
    CHECK_EQ(subtitle_at(lines, 4.0), -1);
    CHECK_EQ(subtitle_at(lines, 6.5), 2);
    CHECK_EQ(subtitle_at(lines, 1.5), 0);  // back again, as after a seek
    CHECK_EQ(subtitle_at({}, 1.0), -1);
}

CM_TEST(movie_subtitles, a_file_reference_is_searched_for_as_it_is_stored) {
    size_t bad = 0;
    for (uint32_t id = 1; id < 400000; ++id) {
        uint8_t b[4] = {};
        const bool ok = castlemist::core::encode_fileref(id, b);
        const auto lo = static_cast<uint16_t>(b[0] | b[1] << 8), hi = static_cast<uint16_t>(b[2] | b[3] << 8);
        bad += !ok || lo < 0x100 || hi < 0x100 || castlemist::core::decode_fileref(lo, hi) != id;
    }
    CHECK_EQ(bad, size_t{0});
    uint8_t b[4];
    CHECK_FALSE(castlemist::core::encode_fileref(0, b));
}
