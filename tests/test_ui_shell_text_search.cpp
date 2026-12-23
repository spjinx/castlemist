/// @file
/// @brief Tests for the text viewer's search (castlemist/ui/shell_text_search.h): the
///        scan (case, whole words, letters past ASCII, the limit, stopping it), the
///        marks on each row, one viewer's search and the thread the scans run on.

#include "test_framework.h"

#include "castlemist/ui/shell_text_search.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace shell = castlemist::ui::shell;

namespace {

using Doc = std::shared_ptr<const shell::TextDocument>;

Doc plain(std::string_view text, size_t show_limit = shell::kTextShowLimit) {
    shell::TextOptions o;
    o.detect = false;
    o.show_limit = show_limit;
    return shell::TextDocument::build(text, o);
}

constexpr shell::TextSearchOptions kCase{.match_case = true};
constexpr shell::TextSearchOptions kWord{.whole_word = true};

/// "start-end" of every match, separated by a space.
std::string found(std::string_view text, std::string_view needle, const shell::TextSearchOptions& o = {}) {
    std::string out;
    for (const shell::TextMatch& m : shell::text_search(text, needle, o).matches)
        out += (out.empty() ? "" : " ") + std::to_string(m.start) + "-" + std::to_string(m.end);
    return out;
}

/// "col+cols" of every mark of a row, '*' after the current one.
std::string marks(const Doc& doc, const shell::TextLayout& lay, size_t row, std::string_view needle, int current = -1,
                  int from = 0, int to = 1 << 30) {
    std::string out;
    for (const shell::TextRowMark& m :
         shell::text_row_marks(*doc, lay, row, shell::text_search(doc->text(), needle).matches, current, from, to))
        out += (out.empty() ? "" : " ") + std::to_string(m.col) + "+" + std::to_string(m.cols) + (m.current ? "*" : "");
    return out;
}

/// Runs @p r here and hands it back, as the hub does.
bool answer(shell::TextFinder& f, const std::optional<shell::TextFinder::Request>& r) {
    return r && f.land(r->gen, shell::text_search(r->doc->text(), r->needle, r->options));
}

} // namespace

// -------------------------------------------------------------------- scan --

CM_TEST(shell_text_search, either_case_unless_asked) {
    CHECK_EQ(found("Foo foo FOO fo", "foo"), std::string("0-3 4-7 8-11"));
    CHECK_EQ(found("Foo foo FOO fo", "FoO"), std::string("0-3 4-7 8-11"));
    CHECK_EQ(found("Foo foo FOO fo", "foo", kCase), std::string("4-7"));
    CHECK_EQ(found("Foo", "bar"), std::string());
    CHECK_EQ(found("Foo", ""), std::string());
    CHECK_EQ(found("", "a"), std::string());
    CHECK_EQ(found("ab", "abc"), std::string());
}

CM_TEST(shell_text_search, whole_words) {
    CHECK_EQ(found("var variable var", "var", kWord), std::string("0-3 13-16"));
    CHECK_EQ(found("my_var var2 (var)", "var", kWord), std::string("13-16"));
    CHECK_EQ(found("font-size", "size", kWord), std::string("5-9"));
    // A needle that ends in a mark has no word to be a part of on that side.
    CHECK_EQ(found("a.foo( b.foofoo(", "foo(", kWord), std::string("2-6"));
    CHECK_EQ(found("x->y", "->", kWord), std::string("1-3"));
    // Letters past ASCII are letters; a dash and quotes past ASCII are not.
    CHECK_EQ(found("\xC3\xA9t\xC3\xA9 t", "t", kWord), std::string("6-7"));
    CHECK_EQ(found("\xE2\x80\x9Cword\xE2\x80\x9D\xE2\x80\x94word", "word", kWord), std::string("3-7 13-17"));
    // A candidate turned down does not hide one that overlaps it.
    CHECK_EQ(found("xa a a", "a a", kWord), std::string("3-6"));
}

CM_TEST(shell_text_search, matches_never_overlap) {
    CHECK_EQ(found("aaaa", "aa"), std::string("0-2 2-4"));
    CHECK_EQ(found("aaaaa", "aa"), std::string("0-2 2-4"));
    CHECK_EQ(found("abababa", "aba"), std::string("0-3 4-7"));
    // A start that fails late: the match inside it is found.
    CHECK_EQ(found("aabaabaaab", "aabaaab"), std::string("3-10"));
}

CM_TEST(shell_text_search, letters_of_every_script) {
    CHECK_EQ(found("\xC3\x89T\xC3\x89", "\xC3\xA9t\xC3\xA9"), std::string("0-5"));               // ÉTÉ, été
    CHECK_EQ(found("\xC3\x89T\xC3\x89", "\xC3\xA9t\xC3\xA9", kCase), std::string());
    CHECK_EQ(found("\xD0\x9C\xD0\x98\xD0\xA0", "\xD0\xBC\xD0\xB8\xD1\x80"), std::string("0-6"));   // МИР, мир
    CHECK_EQ(found("\xCE\xA3\xCF\x83\xCF\x82", "\xCF\x83"), std::string("0-2 2-4 4-6"));         // the three sigmas
    CHECK_EQ(found("e\xC3\xA9", "e"), std::string("0-1"));                                      // an accent is a letter apart
    CHECK_EQ(found("\xE6\xBC\xA2\xE5\xAD\x97", "\xE5\xAD\x97"), std::string("3-6"));              // 漢字, 字
    CHECK_EQ(found("a\xF0\x9F\x98\x80" "b\xF0\x9F\x98\x81", "\xF0\x9F\x98\x81"), std::string("6-10"));
}

CM_TEST(shell_text_search, the_limit_says_there_is_more) {
    const std::string text(50, 'a');
    shell::TextSearchOptions o;
    o.limit = 50;
    shell::TextSearchResult r = shell::text_search(text, "a", o);
    CHECK_EQ(r.matches.size(), size_t{50});
    CHECK(!r.more);
    o.limit = 49;
    r = shell::text_search(text, "a", o);
    CHECK_EQ(r.matches.size(), size_t{49});
    CHECK(r.more);
}

CM_TEST(shell_text_search, a_scan_stops_when_told) {
    const std::string text(4 << 20, 'x');
    int asked = 0;
    const shell::TextSearchResult r = shell::text_search(text, "xy", {}, [&] { return ++asked == 3; });
    CHECK(r.cancelled);
    CHECK(r.matches.empty());
    CHECK_EQ(asked, 3);   // it went no further
}

// A needle that nearly fits everywhere takes the time of any other.
CM_TEST(shell_text_search, the_time_does_not_grow_with_the_needle) {
    const std::string text(1 << 20, 'a');
    const std::string needle = std::string(5000, 'a') + "b";   // 5 thousand million steps when done plainly
    const auto t0 = std::chrono::steady_clock::now();
    CHECK(shell::text_search(text, needle).matches.empty());
    CHECK(std::chrono::steady_clock::now() - t0 < std::chrono::seconds(5));
}

// ------------------------------------------------------------------- marks --

CM_TEST(shell_text_search, marks_sit_on_their_columns) {
    const Doc doc = plain("a\tfoo foo\nno\nfoofoo");
    const shell::TextLayout lay = shell::text_layout(*doc, 0);
    CHECK_EQ(marks(doc, lay, 0, "foo", 1), std::string("4+3 8+3*"));
    CHECK_EQ(marks(doc, lay, 1, "foo"), std::string());
    CHECK_EQ(marks(doc, lay, 2, "foo"), std::string("0+6"));          // two that touch: one mark
    CHECK_EQ(marks(doc, lay, 2, "foo", 3), std::string("0+3 3+3*"));   // the current one stays apart
    CHECK_EQ(marks(doc, lay, 2, "foo", 2), std::string("0+3* 3+3"));
    CHECK_EQ(marks(doc, lay, 0, "foo", -1, 5, 9), std::string("5+2 8+1"));   // cut to the window
    CHECK_EQ(marks(doc, lay, 9, "foo"), std::string());
    // Wide characters take two columns.
    const Doc wide = plain("\xE6\xBC\xA2\xE5\xAD\x97x");
    CHECK_EQ(marks(wide, shell::text_layout(*wide, 0), 0, "\xE5\xAD\x97x"), std::string("2+3"));
}

// The view cuts a long line every kTextMaxRowCols columns, and wraps where asked: a
// match across the cut is one match, marked on both rows.
CM_TEST(shell_text_search, a_match_across_a_cut_line) {
    const std::string text = std::string(shell::kTextMaxRowCols - 3, '.') + "needle" + std::string(100, '.');
    const Doc doc = plain(text);
    const shell::TextLayout lay = shell::text_layout(*doc, 0);
    CHECK(lay.rows.size() == 2);
    CHECK_EQ(shell::text_search(doc->text(), "needle").matches.size(), size_t{1});
    CHECK_EQ(marks(doc, lay, 0, "needle", 0), std::to_string(shell::kTextMaxRowCols - 3) + "+3*");
    CHECK_EQ(marks(doc, lay, 1, "needle", 0), std::string("0+3*"));
    // Wrapped narrower than the match: all the rows it passes through.
    const Doc small = plain("xxxxxxabcdefghijklmnopqrst");
    const shell::TextLayout wrapped = shell::text_layout(*small, 8);
    CHECK(wrapped.rows.size() == 4);
    CHECK_EQ(marks(small, wrapped, 0, "abcdefghijklm"), std::string("6+2"));
    CHECK_EQ(marks(small, wrapped, 1, "abcdefghijklm"), std::string("0+8"));
    CHECK_EQ(marks(small, wrapped, 2, "abcdefghijklm"), std::string("0+3"));
    CHECK_EQ(marks(small, wrapped, 3, "abcdefghijklm"), std::string());
}

// ------------------------------------------------------------------ finder --

CM_TEST(shell_text_search, the_first_match_from_the_view_becomes_current) {
    shell::TextFinder f;
    CHECK(!f.set_document(plain("foo bar foo bar foo"), true));   // nothing to look for yet
    CHECK_EQ(f.status(), std::string());
    const auto r = f.set_query("foo", {}, 5);
    CHECK(f.busy());
    CHECK_EQ(f.status(), std::string("Searching"));
    CHECK(answer(f, r));
    CHECK_EQ(f.status(), std::string("2 of 3"));
    CHECK_EQ(f.reveal_serial(), 1);
    // The same again asks for nothing.
    CHECK(!f.set_query("foo", {}, 0));
    // Past the last match: round to the first.
    shell::TextFinder g;
    g.set_document(plain("foo bar"), true);
    CHECK(answer(g, g.set_query("foo", {}, 5)));
    CHECK_EQ(g.status(), std::string("1 of 1"));
}

CM_TEST(shell_text_search, steps_go_round_both_ways) {
    shell::TextFinder f;
    f.set_document(plain("foo foo foo"), true);
    CHECK(answer(f, f.set_query("foo", {}, 0)));
    CHECK_EQ(f.current(), 0);
    CHECK(f.step(-1, 0));
    CHECK_EQ(f.status(), std::string("3 of 3"));
    CHECK(f.step(1, 0));
    CHECK(f.step(1, 0));
    CHECK_EQ(f.status(), std::string("2 of 3"));
    CHECK_EQ(f.reveal_serial(), 4);
    CHECK(answer(f, f.set_query("nothing", {}, 0)));
    CHECK_EQ(f.status(), std::string("No matches"));
    CHECK(!f.step(1, 0));
}

CM_TEST(shell_text_search, typing_on_stays_at_the_match) {
    shell::TextFinder f;
    f.set_document(plain("fa foo fob foo"), true);
    CHECK(answer(f, f.set_query("f", {}, 0)));
    CHECK_EQ(f.current(), 0);
    CHECK(f.step(1, 0));   // at "foo"
    CHECK(answer(f, f.set_query("fo", {}, 0)));
    CHECK_EQ(f.current(), 0);
    CHECK_EQ((*f.matches())[0].start, 3u);
    // Two letters before the first result came back: from the same place still.
    CHECK(f.step(1, 0));   // at "fob"
    const auto late = f.set_query("foo", {}, 0);
    const auto last = f.set_query("fo", {}, 0);
    CHECK(!answer(f, late));   // out of date
    CHECK(f.busy());
    CHECK(answer(f, last));
    CHECK_EQ((*f.matches())[static_cast<size_t>(f.current())].start, 7u);
    // Nothing found, then a letter taken back: the same place.
    CHECK(answer(f, f.set_query("fox", {}, 0)));
    CHECK(answer(f, f.set_query("fo", {}, 0)));
    CHECK_EQ((*f.matches())[static_cast<size_t>(f.current())].start, 7u);
}

CM_TEST(shell_text_search, a_step_during_the_scan_waits_for_it) {
    shell::TextFinder f;
    f.set_document(plain("foo foo foo"), true);
    const auto r = f.set_query("foo", {}, 0);
    CHECK(!f.step(1, 0));
    CHECK(answer(f, r));
    CHECK_EQ(f.status(), std::string("2 of 3"));
}

CM_TEST(shell_text_search, a_new_text_is_searched_again_without_old_marks) {
    shell::TextFinder f;
    f.set_document(plain("foo foo"), true);
    CHECK(answer(f, f.set_query("foo", {}, 0)));
    const int reveals = f.reveal_serial();
    const auto old = f.set_query("fo", {}, 0);
    const auto r = f.set_document(plain("x foo foo foo"), true);
    CHECK(f.matches()->empty());
    CHECK_EQ(f.status(), std::string("Searching"));
    CHECK(!answer(f, old));   // the old text's result never lands on the new one
    CHECK(r.has_value());
    CHECK_EQ(r->needle, std::string("fo"));
    CHECK(answer(f, r));
    CHECK_EQ(f.current(), -1);
    CHECK_EQ(f.reveal_serial(), reveals);   // the new text stays at its top
    CHECK_EQ(f.status(), std::string("3 matches"));
    CHECK(f.step(1, 0));
    CHECK_EQ(f.status(), std::string("1 of 3"));
    // The same text with other colours keeps its matches.
    CHECK(!f.set_document(plain("x foo foo foo"), false));
    CHECK_EQ(f.status(), std::string("1 of 3"));
    // No text: nothing to say.
    CHECK(!f.set_document(nullptr, true));
    CHECK_EQ(f.status(), std::string());
    CHECK(!f.busy());
}

CM_TEST(shell_text_search, with_none_current_a_step_starts_at_the_view) {
    shell::TextFinder f;
    f.set_document(plain("foo foo foo"), true);
    CHECK(answer(f, f.set_query("foo", {}, -1)));   // quietly
    CHECK_EQ(f.current(), -1);
    CHECK_EQ(f.reveal_serial(), 0);
    shell::TextFinder back = f;
    CHECK(f.step(1, 2));
    CHECK_EQ(f.current(), 1);
    CHECK(back.step(-1, 2));
    CHECK_EQ(back.current(), 0);
}

CM_TEST(shell_text_search, an_empty_query_ends_the_search) {
    shell::TextFinder f;
    f.set_document(plain("foo"), true);
    const auto r = f.set_query("foo", {}, 0);
    CHECK(!f.set_query("", {}, 0));
    CHECK(!f.active());
    CHECK(!f.busy());
    CHECK(!answer(f, r));
    CHECK_EQ(f.status(), std::string());
}

CM_TEST(shell_text_search, the_status_hides_no_limit) {
    shell::TextFinder f;
    f.set_document(plain(std::string(shell::kTextSearchLimit + 5, 'a')), true);
    CHECK(answer(f, f.set_query("a", {}, 0)));
    CHECK_EQ(f.status(), std::string("1 of first 10,000 matches"));
    CHECK(answer(f, f.set_document(plain(std::string(shell::kTextSearchLimit + 5, 'a')), true)));
    CHECK_EQ(f.status(), std::string("First 10,000 matches"));
    // A text cut at the show limit: only the part shown was searched.
    f.set_document(plain("one two three", 5), true);
    CHECK(answer(f, f.set_query("three", {}, 0)));
    CHECK_EQ(f.status(), std::string("No matches in the part shown"));
    shell::TextFinder one;
    one.set_document(plain("x"), true);
    CHECK(answer(one, one.set_query("x", {}, -1)));
    CHECK_EQ(one.status(), std::string("1 match"));
}

// ------------------------------------------------------------------ worker --

CM_TEST(shell_text_search, the_worker_answers_only_the_newest_request) {
    std::mutex m;
    std::condition_variable cv;
    std::vector<std::pair<int, uint64_t>> landed;
    std::vector<size_t> counts;
    shell::TextSearchWorker worker([&](int id, uint64_t gen, shell::TextSearchResult r) {
        std::lock_guard<std::mutex> lock(m);
        landed.emplace_back(id, gen);
        counts.push_back(r.matches.size());
        cv.notify_all();
    });
    // Large, so the first is still running, or waiting, when the others come.
    const Doc big = plain(std::string(4'000'000, 'x') + "y");
    const Doc small = plain("y y");
    worker.submit(0, {1, big, "xy", {}});
    worker.submit(1, {7, small, "y", {}});
    for (uint64_t gen = 2; gen <= 40; ++gen) worker.submit(0, {gen, big, "xy", {}});
    {
        std::unique_lock<std::mutex> lock(m);
        const bool in_time = cv.wait_for(lock, std::chrono::seconds(60), [&] {
            bool a = false, b = false;
            for (const auto& [id, gen] : landed) {
                a |= id == 0 && gen == 40;
                b |= id == 1 && gen == 7;
            }
            return a && b;
        });
        CHECK(in_time);
        CHECK(landed.size() < 41);   // most were dropped or stopped
        for (size_t i = 0; i < landed.size(); ++i) CHECK_EQ(counts[i], landed[i].first == 0 ? size_t{1} : size_t{2});
    }
    // Stopping does not wait for the scan, and nothing runs after it.
    worker.submit(0, {41, big, "xy", {}});
    worker.cancel(0);
    worker.stop();
    const size_t before = landed.size();
    worker.submit(0, {42, small, "y", {}});
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    CHECK_EQ(landed.size(), before);
}
