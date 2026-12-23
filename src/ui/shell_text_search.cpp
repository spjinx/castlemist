/// @file
/// @brief The text viewer's search (castlemist/ui/shell_text_search.h).

#include "castlemist/ui/shell_text_search.h"

#include <windows.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <new>
#include <utility>

namespace castlemist::ui::shell {
namespace {

/// One character of valid UTF-8 at @p i, which moves past it. A byte that starts none
/// is taken alone, so any input ends.
char32_t next_char(std::string_view s, size_t& i) {
    const auto b = [&](size_t k) { return static_cast<char32_t>(static_cast<unsigned char>(s[k])); };
    const char32_t c = b(i);
    const size_t n = c < 0xC0 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
    if (n == 1 || i + n > s.size()) {
        ++i;
        return c;
    }
    char32_t cp = c & (0x7F >> n);
    for (size_t k = 1; k < n; ++k) cp = (cp << 6) | (b(i + k) & 0x3F);
    i += n;
    return cp;
}
char32_t char_before(std::string_view s, size_t i) {
    size_t at = i - 1;
    while (at > 0 && i - at < 4 && (static_cast<unsigned char>(s[at]) & 0xC0) == 0x80) --at;
    return next_char(s, at);
}

/// Per UTF-16 unit: the letter that stands for both its cases, and whether it is part
/// of a word. Windows' tables, the invariant locale: the same on every PC.
struct CharTables {
    std::array<wchar_t, 65536> fold;
    std::array<bool, 65536> word;
    CharTables() {
        std::vector<wchar_t> all(65536), upper(65536);
        for (size_t i = 0; i < all.size(); ++i) all[i] = static_cast<wchar_t>(i);
        // Surrogates alone are no letters; kept out of the mapping.
        for (size_t i = 0xD800; i < 0xE000; ++i) all[i] = L' ';
        const int n = static_cast<int>(all.size());
        // Upper, then lower: letters with one capital between them become the same.
        const bool ok = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, all.data(), n, upper.data(), n, nullptr,
                                      nullptr, 0) == n &&
                        LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_LOWERCASE, upper.data(), n, fold.data(), n, nullptr,
                                      nullptr, 0) == n;
        std::vector<WORD> type(65536);
        const bool typed = GetStringTypeW(CT_CTYPE1, all.data(), n, type.data()) != 0;
        for (size_t i = 0; i < all.size(); ++i) {
            const wchar_t c = static_cast<wchar_t>(i);
            const bool ascii_upper = c >= L'A' && c <= L'Z';
            if (!ok || i < 0x80) fold[i] = ascii_upper ? static_cast<wchar_t>(c + 32) : c;
            if (i >= 0xD800 && i < 0xE000) fold[i] = c;
            word[i] = c == L'_' || (typed && (type[i] & (C1_ALPHA | C1_DIGIT)) != 0) ||
                      (i >= 0x80 && text_char_cols(static_cast<char32_t>(i)) == 0 && i < 0x2000);   // accents
        }
        fold[0x131] = static_cast<wchar_t>(0x131);   // the dotless i is not an i
        fold[0x3C2] = static_cast<wchar_t>(0x3C3);   // Windows leaves the final sigma alone
    }
};
const CharTables& tables() {
    static const CharTables t;
    return t;
}

char32_t fold_char(const CharTables& t, char32_t cp) { return cp < 0x10000 ? static_cast<char32_t>(t.fold[cp]) : cp; }
bool word_char(const CharTables& t, char32_t cp) {
    return cp < 0x10000 ? t.word[cp] : cp >= 0x20000;   // past the first plane: ideographs
}

} // namespace

TextSearchResult text_search(std::string_view text, std::string_view needle, const TextSearchOptions& options,
                             const std::function<bool()>& cancelled) {
    const auto t0 = std::chrono::steady_clock::now();
    TextSearchResult out;
    const CharTables& tab = tables();
    std::vector<char32_t> want;
    for (size_t i = 0; i < needle.size();) {
        const char32_t cp = next_char(needle, i);
        want.push_back(options.match_case ? cp : fold_char(tab, cp));
    }
    const auto finish = [&] {
        out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return std::move(out);
    };
    if (want.empty()) return finish();

    // Knuth-Morris-Pratt: how much of the needle still stands when the next letter does
    // not fit, so no letter of the text is read twice.
    const size_t m = want.size();
    std::vector<uint32_t> fail(m + 1, 0);
    for (size_t i = 1, k = 0; i < m; ++i) {
        while (k > 0 && want[i] != want[k]) k = fail[k];
        if (want[i] == want[k]) ++k;
        fail[i + 1] = static_cast<uint32_t>(k);
    }
    // The bytes a match can start with: everything else is stepped over at once.
    std::array<bool, 256> first{};
    const auto lead = [&](char32_t cp) {
        first[cp < 0x80 ? cp : cp < 0x800 ? 0xC0 | (cp >> 6) : cp < 0x10000 ? 0xE0 | (cp >> 12) : 0xF0 | (cp >> 18)] = true;
    };
    lead(want[0]);
    if (!options.match_case)
        for (char32_t cp = 0; cp < 0x10000; ++cp)
            if (static_cast<char32_t>(tab.fold[cp]) == want[0]) lead(cp);

    const bool word_front = options.whole_word && word_char(tab, want.front());
    const bool word_back = options.whole_word && word_char(tab, want.back());
    const size_t size = text.size();
    size_t matched = 0;
    size_t check_at = 0;
    for (size_t i = 0; i < size;) {
        if (i >= check_at) {
            check_at = i + (size_t{1} << 16);
            if (cancelled && cancelled()) {
                out.matches.clear();
                out.cancelled = true;
                return finish();
            }
        }
        if (matched == 0) {
            const size_t stop = std::min(size, check_at);
            while (i < stop && !first[static_cast<unsigned char>(text[i])]) ++i;
            if (i >= stop) continue;
        }
        char32_t cp = next_char(text, i);
        if (!options.match_case) cp = fold_char(tab, cp);
        while (matched > 0 && cp != want[matched]) matched = fail[matched];
        if (cp == want[matched]) ++matched;
        if (matched < m) continue;
        size_t start = i;
        for (size_t k = 0; k < m; ++k) {
            --start;
            while (start > 0 && (static_cast<unsigned char>(text[start]) & 0xC0) == 0x80) --start;
        }
        bool take = true;
        if (word_front && start > 0) take = !word_char(tab, char_before(text, start));
        if (take && word_back && i < size) {
            size_t after = i;
            take = !word_char(tab, next_char(text, after));
        }
        if (!take) {
            matched = fail[m];
            continue;
        }
        if (out.matches.size() >= options.limit) {
            out.more = true;
            break;
        }
        out.matches.push_back({static_cast<uint32_t>(start), static_cast<uint32_t>(i)});
        matched = 0;
    }
    return finish();
}

std::vector<TextRowMark> text_row_marks(const TextDocument& doc, const TextLayout& layout, size_t row,
                                        const std::vector<TextMatch>& matches, int current, int col_from, int col_to) {
    std::vector<TextRowMark> out;
    if (row >= layout.rows.size() || matches.empty()) return out;
    const TextRowSpan& span = layout.rows[row];
    auto it = std::upper_bound(matches.begin(), matches.end(), span.start,
                               [](uint32_t at, const TextMatch& m) { return at < m.end; });
    if (it == matches.end() || it->start >= span.end) return out;
    const std::string_view text(doc.text());
    // The columns as text_row() counts them: a tab reaches the next stop.
    constexpr int kTab = 4;
    int col = 0;
    bool on = false;
    TextRowMark mark;
    const auto close = [&] {
        on = false;
        const int from = std::max(mark.col, col_from), to = std::min(std::max(col, mark.col + 1), col_to);
        if (from >= to) return;
        if (!mark.current && !out.empty() && !out.back().current && out.back().col + out.back().cols >= from) {
            out.back().cols = std::max(out.back().cols, to - out.back().col);
            return;
        }
        out.push_back({from, to - from, mark.current});
    };
    for (size_t i = span.start; i < span.end;) {
        if (on && i >= it->end) {
            close();
            ++it;
        }
        if (!on && (it == matches.end() || it->start >= span.end || col >= col_to)) return out;
        if (!on && i >= it->start) {
            on = true;
            mark = {col, 0, it - matches.begin() == current};
        }
        const char32_t cp = next_char(text, i);
        col += cp == U'\t' ? kTab - col % kTab : text_char_cols(cp);
    }
    if (on) close();
    return out;
}

// ------------------------------------------------------------------ finder --

void TextFinder::drop_matches() {
    if (!matches_->empty()) matches_ = std::make_shared<const std::vector<TextMatch>>();
    current_ = -1;
    more_ = failed_ = known_ = false;
}

std::optional<TextFinder::Request> TextFinder::request() {
    ++gen_;
    waiting_.clear();
    busy_ = doc_ && !needle_.empty();
    if (!busy_) {
        drop_matches();
        return std::nullopt;
    }
    return Request{gen_, doc_, needle_, options_};
}

std::optional<TextFinder::Request> TextFinder::set_query(std::string needle, const TextSearchOptions& options, int from) {
    if (needle == needle_ && options == options_) return std::nullopt;
    if (from < 0) {
        anchor_ = -1;
    } else if (anchor_ >= 0) {
        // Typed on before the scan came back, or after it found nothing: still from
        // where it began.
    } else if (current_ >= 0) {
        anchor_ = (*matches_)[static_cast<size_t>(current_)].start;
    } else {
        anchor_ = from;
    }
    needle_ = std::move(needle);
    options_ = options;
    if (needle_.empty()) anchor_ = -1;
    return request();   // the old marks stay until the new ones are known
}

std::optional<TextFinder::Request> TextFinder::set_document(std::shared_ptr<const TextDocument> doc, bool new_text) {
    doc_ = std::move(doc);
    if (!new_text && doc_) return std::nullopt;
    drop_matches();
    anchor_ = -1;
    return request();
}

bool TextFinder::land(uint64_t gen, TextSearchResult result) {
    if (gen != gen_ || !busy_ || result.cancelled) return false;
    busy_ = false;
    known_ = true;
    more_ = result.more;
    failed_ = result.failed;
    ms_ = result.ms;
    current_ = -1;
    matches_ = std::make_shared<const std::vector<TextMatch>>(std::move(result.matches));
    if (anchor_ >= 0 && !matches_->empty()) {
        const auto it = std::lower_bound(matches_->begin(), matches_->end(), anchor_,
                                         [](const TextMatch& m, int64_t at) { return m.start < at; });
        current_ = it == matches_->end() ? 0 : static_cast<int>(it - matches_->begin());
        ++reveal_;
    }
    // With no match the place is kept: the next letter searches from there again.
    if (!matches_->empty()) anchor_ = -1;
    for (const Step& s : std::exchange(waiting_, {})) step(s.dir, s.from);
    return true;
}

bool TextFinder::step(int dir, uint32_t from) {
    if (busy_) {
        waiting_.push_back({dir, from});
        return false;
    }
    const int n = static_cast<int>(matches_->size());
    if (n == 0) return false;
    if (current_ >= 0) {
        current_ = (current_ + (dir > 0 ? 1 : n - 1)) % n;
    } else {
        const auto it = std::lower_bound(matches_->begin(), matches_->end(), from,
                                         [](const TextMatch& m, uint32_t at) { return m.start < at; });
        const int at = static_cast<int>(it - matches_->begin());
        current_ = dir > 0 ? at % n : (at + n - 1) % n;
    }
    ++reveal_;
    return true;
}

std::string TextFinder::status() const {
    if (needle_.empty() || !doc_) return {};
    if (!known_) return "Searching";
    if (failed_) return "Not enough memory to search";
    const size_t n = matches_->size();
    // Only the characters on show are searched, and a cut text says so.
    if (n == 0) return doc_->truncated() ? "No matches in the part shown" : "No matches";
    if (current_ < 0) return (more_ ? "First " : "") + text_count(n) + (n == 1 ? " match" : " matches");
    return text_count(static_cast<size_t>(current_) + 1) + " of " +
           (more_ ? "first " + text_count(n) + " matches" : text_count(n));
}

// ------------------------------------------------------------------ worker --

void TextSearchWorker::submit(int id, TextFinder::Request request) {
    {
        std::lock_guard<std::mutex> lock(m_);
        if (quit_) return;
        std::erase_if(jobs_, [id](const Job& j) { return j.id == id; });
        if (running_ == id) stop_running_ = true;
        jobs_.push_back({id, std::move(request)});
        if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
    }
    cv_.notify_one();
}

void TextSearchWorker::cancel(int id) {
    std::lock_guard<std::mutex> lock(m_);
    std::erase_if(jobs_, [id](const Job& j) { return j.id == id; });
    if (running_ == id) stop_running_ = true;
}

void TextSearchWorker::stop() {
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        jobs_.clear();
        stop_running_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void TextSearchWorker::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(m_);
            running_ = -1;
            cv_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
            if (quit_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
            running_ = job.id;
            stop_running_ = false;
        }
        TextSearchResult r;
        try {
            r = text_search(job.request.doc->text(), job.request.needle, job.request.options,
                            [this] { return stop_running_.load(std::memory_order_relaxed); });
        } catch (const std::bad_alloc&) {
            r = {};
            r.failed = true;
        }
        if (!r.cancelled) done_(job.id, job.request.gen, std::move(r));
    }
}

} // namespace castlemist::ui::shell
