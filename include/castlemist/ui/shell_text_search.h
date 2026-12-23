/// @file
/// @brief The search in the shell's text viewer (src/shell/ui/text_view.slint): the
///        scan of a text, where its matches fall in the rows, one viewer's search
///        (query, matches, the current one, what the bar says) and the thread the
///        scans run on.
/// @ingroup ui
///
/// No Slint and no window here: tests/test_ui_shell_text_search.cpp runs all of it.
/// The viewer's half is TextHub (src/shell/text_view.h).
///
/// Matches are byte offsets into TextDocument::text(), so they stay true when the rows
/// change (Wrap, a new width) and a match the view breaks over two rows is one match.

#pragma once

#include "castlemist/ui/shell_text.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace castlemist::ui::shell {

/// Matches kept of one search; past it the bar says "first 10,000 matches".
inline constexpr size_t kTextSearchLimit = 10'000;

struct TextSearchOptions {
    bool match_case = false;
    /// Only where the match is not a part of a longer word. A word is letters (of any
    /// script), digits and '_'.
    bool whole_word = false;
    size_t limit = kTextSearchLimit;
    bool operator==(const TextSearchOptions&) const = default;
};
struct TextMatch {
    uint32_t start = 0;   ///< byte range in the text
    uint32_t end = 0;
    bool operator==(const TextMatch&) const = default;
};
struct TextSearchResult {
    std::vector<TextMatch> matches;   ///< ascending, never overlapping
    bool more = false;                ///< there are matches past the limit
    bool cancelled = false;
    bool failed = false;              ///< ran out of memory
    double ms = 0;                    ///< time of the scan
};
/// The matches of @p needle in @p text (valid UTF-8, as TextDocument::text()). A match
/// starts where the one before it ended ("aa" is in "aaaa" twice). Without match_case
/// letters of every script match in either case, one letter to one letter. The time is
/// linear in the text whatever the needle. @p cancelled is asked now and then.
TextSearchResult text_search(std::string_view text, std::string_view needle, const TextSearchOptions& options = {},
                             const std::function<bool()>& cancelled = {});

/// The marked columns of one row.
struct TextRowMark {
    int col = 0;
    int cols = 0;
    bool current = false;
    bool operator==(const TextRowMark&) const = default;
};
/// The parts of @p matches that lie in row @p row, cut to the columns [col_from, col_to).
/// @p current is an index into @p matches, or -1. Marks that touch are one mark, the
/// current one apart.
std::vector<TextRowMark> text_row_marks(const TextDocument& doc, const TextLayout& layout, size_t row,
                                        const std::vector<TextMatch>& matches, int current, int col_from = 0,
                                        int col_to = 1 << 30);

/// One viewer's search. Holds no thread: a call that needs a scan returns it, the owner
/// runs it and hands the result to land(). One thread only (the UI's).
class TextFinder {
public:
    struct Request {
        uint64_t gen = 0;
        std::shared_ptr<const TextDocument> doc;
        std::string needle;
        TextSearchOptions options;
    };

    /// The query changed. The first match at or after byte offset @p from becomes the
    /// current one (after the current match, when there is one, so typing on stays
    /// there); with a negative @p from none does. An empty @p needle ends the search.
    std::optional<Request> set_query(std::string needle, const TextSearchOptions& options, int from);
    /// The text on show changed. @p new_text: another text; its matches are looked for
    /// again and none is current, so the view stays at the top. Else the same text
    /// (other colours): the matches stand.
    std::optional<Request> set_document(std::shared_ptr<const TextDocument> doc, bool new_text);
    /// The result of a request; false when it is out of date.
    bool land(uint64_t gen, TextSearchResult result);
    /// The next (@p dir > 0) or previous match, round the ends; from byte offset
    /// @p from when none is current. While a scan runs the step waits for it.
    bool step(int dir, uint32_t from);

    bool active() const { return !needle_.empty(); }
    bool busy() const { return busy_; }
    uint64_t gen() const { return gen_; }
    /// Never null. Another pointer whenever the matches are others.
    const std::shared_ptr<const std::vector<TextMatch>>& matches() const { return matches_; }
    int current() const { return current_; }
    /// Grows each time the view should bring the current match on screen.
    int reveal_serial() const { return reveal_; }
    /// "3 of 41", "41 matches", "3 of first 10,000 matches", "No matches", ...
    std::string status() const;
    double last_ms() const { return ms_; }

private:
    std::optional<Request> request();
    void drop_matches();

    std::shared_ptr<const TextDocument> doc_;
    std::string needle_;
    TextSearchOptions options_;
    std::shared_ptr<const std::vector<TextMatch>> matches_ = std::make_shared<const std::vector<TextMatch>>();
    bool more_ = false, failed_ = false, busy_ = false, known_ = false;
    int current_ = -1;
    int64_t anchor_ = -1;   ///< where the search starts from; -1: no match becomes current
    struct Step {
        int dir;
        uint32_t from;
    };
    std::vector<Step> waiting_;   ///< steps asked for during the scan
    int reveal_ = 0;
    uint64_t gen_ = 0;
    double ms_ = 0;
};

/// Runs scans on one thread of its own, started by the first. A new request of an id
/// takes the place of the one before it: one waiting is dropped, one running is stopped.
class TextSearchWorker {
public:
    /// @p done gets each finished scan, on the worker's thread. A stopped one is not
    /// reported.
    using Done = std::function<void(int id, uint64_t gen, TextSearchResult result)>;
    explicit TextSearchWorker(Done done) : done_(std::move(done)) {}
    ~TextSearchWorker() { stop(); }
    TextSearchWorker(const TextSearchWorker&) = delete;
    TextSearchWorker& operator=(const TextSearchWorker&) = delete;

    void submit(int id, TextFinder::Request request);
    void cancel(int id);
    /// Stops the scan in hand and joins the thread; nothing runs after it.
    void stop();

private:
    void run();
    struct Job {
        int id = 0;
        TextFinder::Request request;
    };
    Done done_;
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    int running_ = -1;                    ///< the id in hand
    std::atomic<bool> stop_running_{false};
    bool quit_ = false;
    std::thread thread_;
};

} // namespace castlemist::ui::shell
