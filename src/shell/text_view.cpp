/// @file
/// @brief The shell's text viewer, C++ half (text_view.h).

#include "text_view.h"

#include <algorithm>
#include <exception>
#include <new>
#include <utility>

namespace castlemist::shell {

TextHub::RowStats g_row_stats;

namespace {

slint::SharedString ss(const std::string& s) { return slint::SharedString(s); }

int digits(size_t n) {
    int d = 1;
    while (n >= 10) {
        n /= 10;
        ++d;
    }
    return d;
}

} // namespace

// The rows of one layout, made when Slint asks for them.
class TextHub::Rows : public slint::Model<TextRow> {
public:
    Rows(std::shared_ptr<const cm::TextDocument> doc, std::shared_ptr<const cm::TextLayout> layout, bool highlight)
        : doc_(std::move(doc)), layout_(std::move(layout)), highlight_(highlight) {}

    size_t row_count() const override { return layout_ ? layout_->rows.size() : 0; }

    std::optional<TextRow> row_data(size_t i) const override {
        if (!doc_ || !layout_ || i >= layout_->rows.size()) return std::nullopt;
        const auto t0 = std::chrono::steady_clock::now();
        struct Count {
            ~Count() {
                g_row_stats.rows += 1;
                g_row_stats.runs += runs;
                g_row_stats.ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            }
            std::chrono::steady_clock::time_point t0;
            size_t runs = 0;
        } count{t0};
        const cm::TextRowView v = cm::text_row(*doc_, *layout_, i, highlight_, from_, to_);
        std::vector<TextRun> runs;
        runs.reserve(v.runs.size());
        for (const cm::TextRun& r : v.runs) runs.push_back(TextRun{r.col, ss(r.text), static_cast<int>(r.tone)});
        TextRow row{};
        row.number = ss(v.number);
        row.runs = std::make_shared<slint::VectorModel<TextRun>>(std::move(runs));
        row.cols = v.cols;
        row.heading = v.heading;
        std::vector<TextMark> marks;
        for (const cm::TextRowMark& m : cm::text_row_marks(*doc_, *layout_, i, *matches_, current_, from_, to_)) {
            TextMark mark{};
            mark.col = m.col;
            mark.cols = m.cols;
            mark.current = m.current;
            marks.push_back(mark);
        }
        row.marks = std::make_shared<slint::VectorModel<TextMark>>(std::move(marks));
        count.runs = v.runs.size();
        return row;
    }

    /// The columns the rows carry runs for (text_row's window).
    void set_window(int from, int to) {
        if (from == from_ && to == to_) return;
        from_ = from;
        to_ = to;
        if (windowed_) notify_reset();   // a new model is read from scratch anyway
        windowed_ = true;
    }
    bool covers(int from, int to) const { return windowed_ && from >= from_ && to <= to_; }

    void set_highlight(bool on) {
        if (on == highlight_) return;
        highlight_ = on;
        notify_reset();
    }

    /// The search's matches. A step to another match makes only the rows of the two again.
    void set_matches(const std::shared_ptr<const std::vector<cm::TextMatch>>& matches, int current) {
        if (matches == matches_ && current == current_) return;
        const bool same = matches == matches_;
        const bool none = matches_->empty() && matches->empty();
        const int before = std::exchange(current_, current);
        matches_ = matches;
        if (none) return;
        if (!same) {
            notify_reset();
            return;
        }
        for (const int m : {before, current}) {
            if (m < 0) continue;
            const cm::TextMatch& at = (*matches_)[static_cast<size_t>(m)];
            const size_t last = cm::text_position(*doc_, *layout_, at.end).first;
            for (size_t r = cm::text_position(*doc_, *layout_, at.start).first; r <= last; ++r) notify_row_changed(r);
        }
    }

private:
    std::shared_ptr<const cm::TextDocument> doc_;
    std::shared_ptr<const cm::TextLayout> layout_;
    std::shared_ptr<const std::vector<cm::TextMatch>> matches_ = std::make_shared<const std::vector<cm::TextMatch>>();
    int current_ = -1;
    bool highlight_ = true;
    int from_ = 0, to_ = 1 << 30;
    bool windowed_ = false;   ///< set_window() was called: until then every column
};

TextHub::~TextHub() { shutdown(); }

void TextHub::bind(Binding b) {
    binding_ = std::move(b);
    slots_.emplace_back();
    states_->push_back(slots_[0].state);
    binding_.set_states(states_);
    finds_->push_back(TextFind{});
    binding_.set_finds(finds_);
    std::weak_ptr<TextHub> weak = weak_from_this();
    binding_.on_layout([weak](int slot, int cols) {
        if (auto h = weak.lock()) h->relayout(slot, cols);
    });
    binding_.on_highlight_changed([weak] {
        auto h = weak.lock();
        if (!h) return;
        const bool on = h->binding_.highlight();
        for (Slot& s : h->slots_)
            if (s.rows) s.rows->set_highlight(on && s.doc && s.doc->highlighted());
    });
    binding_.on_copy([weak](int slot, int a, int b) {
        auto h = weak.lock();
        if (!h || !h->copy_) return;
        const std::string text = h->copy_text(slot, a, b);
        if (!text.empty()) h->copy_(text);
    });
    binding_.on_view_cols([weak](int slot, int first, int count) {
        if (auto h = weak.lock()) h->view_cols(slot, first, count);
    });
    binding_.on_word_at([weak](int slot, int row, int col) {
        auto h = weak.lock();
        if (!h || !h->valid(slot)) return 0;
        const Slot& s = h->slots_[slot];
        if (!s.doc || !s.layout || row < 0 || static_cast<size_t>(row) >= s.layout->rows.size()) return 0;
        const auto [a, b] = cm::text_word_at(*s.doc, *s.layout, static_cast<size_t>(row), col);
        return std::min(a, 65535) * 65536 + std::min(b, 65535);
    });
    // Selections as offsets (text_view.slint mark(), changed layout-serial).
    binding_.on_offset_at([weak](int slot, int row, int col) {
        auto h = weak.lock();
        if (!h || !h->valid(slot)) return 0;
        const Slot& s = h->slots_[slot];
        if (!s.doc || !s.layout) return 0;
        return static_cast<int>(cm::text_offset(*s.doc, *s.layout, static_cast<size_t>(std::max(row, 0)), std::max(col, 0)));
    });
    binding_.on_row_of([weak](int slot, int offset) {
        auto h = weak.lock();
        if (!h || !h->valid(slot)) return 0;
        const Slot& s = h->slots_[slot];
        if (!s.doc || !s.layout) return 0;
        return static_cast<int>(cm::text_position(*s.doc, *s.layout, static_cast<uint32_t>(std::max(offset, 0))).first);
    });
    binding_.on_col_of([weak](int slot, int offset) {
        auto h = weak.lock();
        if (!h || !h->valid(slot)) return 0;
        const Slot& s = h->slots_[slot];
        if (!s.doc || !s.layout) return 0;
        return cm::text_position(*s.doc, *s.layout, static_cast<uint32_t>(std::max(offset, 0))).second;
    });
    binding_.on_find([weak](int slot, slint::SharedString needle, bool match_case, bool whole_word, int from) {
        auto h = weak.lock();
        if (!h) return;
        cm::TextSearchOptions o;
        o.match_case = match_case;
        o.whole_word = whole_word;
        // A pasted line can end in a carriage return, which the text never holds.
        std::string text(needle.data(), needle.size());
        text.resize(std::min(text.size(), text.find('\r')));
        h->find(slot, std::move(text), o, from);
    });
    binding_.on_find_step([weak](int slot, int dir, int from) {
        auto h = weak.lock();
        if (!h || !h->valid(slot)) return;
        h->slots_[slot].find.step(dir, static_cast<uint32_t>(std::max(from, 0)));
        h->push_find(slot);
    });
    searcher_ = std::make_unique<cm::TextSearchWorker>([weak](int slot, uint64_t gen, cm::TextSearchResult r) {
        slint::invoke_from_event_loop([weak, slot, gen, r = std::move(r)]() mutable {
            if (auto h = weak.lock()) h->land_find(slot, gen, std::move(r));
        });
    });
    worker_ = std::thread([this] { run(); });
}

int TextHub::add() {
    slots_.emplace_back();
    states_->push_back(slots_.back().state);
    finds_->push_back(TextFind{});
    return static_cast<int>(slots_.size()) - 1;
}

void TextHub::set_text(int slot, std::string utf8, const cm::TextOptions& options) {
    if (down_ || !valid(slot)) return;
    Job job;
    job.slot = slot;
    job.input = std::move(utf8);
    job.options = options;
    job.new_text = true;
    queue(std::move(job));
}

void TextHub::set_text(int slot, std::wstring utf16, const cm::TextOptions& options) {
    if (down_ || !valid(slot)) return;
    Job job;
    job.slot = slot;
    job.input = std::move(utf16);
    job.options = options;
    job.new_text = true;
    queue(std::move(job));
}

void TextHub::set_source(int slot, std::function<std::wstring()> make, const cm::TextOptions& options) {
    if (down_ || !valid(slot) || !make) return;
    Job job;
    job.slot = slot;
    job.input = std::move(make);
    job.options = options;
    job.new_text = true;
    queue(std::move(job));
}

void TextHub::set_bytes(int slot, std::vector<uint8_t> bytes, const cm::TextOptions& options) {
    if (down_ || !valid(slot)) return;
    Job job;
    job.slot = slot;
    job.input = std::move(bytes);
    job.options = options;
    job.new_text = true;
    queue(std::move(job));
}

void TextHub::set_document(int slot, std::shared_ptr<const cm::TextDocument> doc) {
    if (down_ || !valid(slot)) return;
    if (!doc) {
        clear(slot);
        return;
    }
    Job job;
    job.slot = slot;
    job.doc = std::move(doc);
    job.new_text = true;
    queue(std::move(job));
}

void TextHub::set_lang(int slot, cm::TextLang lang) {
    if (down_ || !valid(slot) || !slots_[slot].doc) return;
    Job job;
    job.slot = slot;
    job.doc = slots_[slot].doc;
    job.relang = true;
    job.options.lang = lang;
    queue(std::move(job));
}

void TextHub::clear(int slot, const std::string& status) {
    if (!valid(slot)) return;
    Slot& s = slots_[slot];
    {
        std::lock_guard<std::mutex> lock(m_);
        ++s.gen;
        jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [slot](const Job& j) { return j.slot == slot; }),
                    jobs_.end());
    }
    s.doc.reset();
    s.layout.reset();
    s.rows.reset();
    s.busy = false;
    TextState st{};
    st.rows = std::make_shared<slint::VectorModel<TextRow>>();
    st.status = ss(status);
    st.serial = ++serial_;
    s.state = st;
    push(slot);
    scan(slot, s.find.set_document(nullptr, true));
}

// ---- the search ----

// Slint: the bar's text or switches changed.
void TextHub::find(int slot, std::string needle, const cm::TextSearchOptions& options, int from) {
    if (down_ || !valid(slot)) return;
    scan(slot, slots_[slot].find.set_query(std::move(needle), options, from));
}

// Runs what the finder asked for, if anything, and shows where it stands.
void TextHub::scan(int slot, std::optional<cm::TextFinder::Request> request) {
    if (down_) return;
    if (request) searcher_->submit(slot, std::move(*request));
    else if (!slots_[slot].find.busy()) searcher_->cancel(slot);
    push_find(slot);
}

void TextHub::land_find(int slot, uint64_t gen, cm::TextSearchResult r) {
    if (down_ || !valid(slot)) return;
    if (slots_[slot].find.land(gen, std::move(r))) push_find(slot);
}

void TextHub::push_find(int slot) {
    Slot& s = slots_[slot];
    if (s.rows) s.rows->set_matches(s.find.matches(), s.find.current());
    TextFind f{};
    f.status = ss(s.find.status());
    f.count = static_cast<int>(s.find.matches()->size());
    const auto old = finds_->row_data(static_cast<size_t>(slot));
    if (old) {
        f.serial = old->serial;
        f.row = old->row;
        f.col = old->col;
        f.end_col = old->end_col;
    }
    if (s.find.reveal_serial() != s.find_shown && s.find.current() >= 0 && s.doc && s.layout) {
        const cm::TextMatch& m = (*s.find.matches())[static_cast<size_t>(s.find.current())];
        const auto [row, col] = cm::text_position(*s.doc, *s.layout, m.start);
        const auto [end_row, end_col] = cm::text_position(*s.doc, *s.layout, m.end);
        f.row = static_cast<int>(row);
        f.col = col;
        // A match that goes on in the next row: to this row's end.
        f.end_col = end_row == row ? end_col : cm::text_position(*s.doc, *s.layout, s.layout->rows[row].end - 1).second + 1;
        f.serial = s.find_shown = s.find.reveal_serial();
    }
    if (!old || !(*old == f)) finds_->set_row_data(static_cast<size_t>(slot), f);
}

// Slint: the pane's width in columns changed (or wrap was switched).
void TextHub::relayout(int slot, int cols) {
    if (down_ || !valid(slot)) return;
    Slot& s = slots_[slot];
    cols = std::max(0, cols);
    if (cols == s.want_cols) return;
    s.want_cols = cols;
    {
        // A text still waiting to be built takes the new width with it.
        std::lock_guard<std::mutex> lock(m_);
        for (Job& j : jobs_)
            if (j.slot == slot) {
                j.cols = cols;
                return;
            }
    }
    if (!s.doc) return;   // a build in the worker's hands: land() checks the width again
    if (s.layout && s.layout->wrap_cols == cols) return;
    Job job;
    job.slot = slot;
    job.doc = s.doc;
    queue(std::move(job));
}

// Slint: the columns on screen are [first, first + count). The rows carry runs for a
// window around them, moved in steps so scrolling rebuilds rows only now and then.
void TextHub::view_cols(int slot, int first, int count) {
    if (down_ || !valid(slot)) return;
    Slot& s = slots_[slot];
    s.view_first = std::max(0, first);
    s.view_count = std::max(1, count);
    apply_window(s);
}

void TextHub::apply_window(Slot& s) {
    if (!s.rows) return;
    // Steps of 64 columns with as much again on either side: scrolling rebuilds the
    // rows on screen once per 64 columns, and a row never holds much more than it shows.
    constexpr int kStep = 64;
    const int first = s.view_first, last = s.view_first + s.view_count;
    if (s.rows->covers(std::max(0, first - 8), last + 8)) return;
    const int from = std::max(0, (first / kStep - 1) * kStep);
    s.rows->set_window(from, last + 2 * kStep);
}

void TextHub::queue(Job job) {
    Slot& s = slots_[job.slot];
    job.cols = s.want_cols;
    {
        std::lock_guard<std::mutex> lock(m_);
        job.gen = ++s.gen;
        for (auto it = jobs_.begin(); it != jobs_.end();) {
            if (it->slot == job.slot) {
                // A relayout does not replace a text still to be built: it takes it on.
                if (!job.new_text && it->new_text) {
                    it->gen = job.gen;
                    it->cols = job.cols;
                    if (job.relang) {
                        it->options.detect = false;
                        it->options.lang = job.options.lang;
                    }
                    return;
                }
                it = jobs_.erase(it);
            } else {
                ++it;
            }
        }
        if (job.new_text) s.doc.reset();   // the old text is going; its layouts no longer count
        jobs_.push_back(std::move(job));
    }
    cv_.notify_one();
    if (!s.busy) {
        s.busy = true;
        push(static_cast<int>(&s - slots_.data()));
    }
}

// Worker thread.
void TextHub::run() {
    for (;;) {
        Job job;
        {
            std::unique_lock<std::mutex> lock(m_);
            cv_.wait(lock, [this] { return quit_ || !jobs_.empty(); });
            if (quit_) return;
            job = std::move(jobs_.front());
            jobs_.pop_front();
            ++in_hand_;
        }
        // The job's boundary: a build that throws (bad_alloc on a huge text, a listing
        // whose resolver fails) ends this job with its reason, never the application;
        // the result keeps the slot and generation, so land() clears the busy mark.
        Result r;
        try {
            r = work(job);
        } catch (const std::bad_alloc&) {
            r = failed(job, "Not enough memory to show this text");
        } catch (const std::exception& e) {
            r = failed(job, std::string("The text did not read: ") + e.what());
        } catch (...) {
            r = failed(job, "The text did not read");
        }
        try {
            std::weak_ptr<TextHub> weak = weak_from_this();
            slint::invoke_from_event_loop([weak, r = std::move(r)]() mutable {
                if (auto h = weak.lock()) h->land(std::move(r));
            });
        } catch (...) {
            std::lock_guard<std::mutex> lock(m_);
            --in_hand_;   // nothing will land; settled() must still come true
        }
    }
}

TextHub::Result TextHub::failed(const Job& job, std::string why) {
    Result r;
    r.slot = job.slot;
    r.gen = job.gen;
    r.new_text = job.new_text;
    r.why = std::move(why);
    r.done = std::chrono::steady_clock::now();
    return r;
}

// Worker thread: build (or re-read) the document, then its rows for the width.
TextHub::Result TextHub::work(Job& job) {
    const auto t0 = std::chrono::steady_clock::now();
    Result r;
    r.slot = job.slot;
    r.gen = job.gen;
    r.new_text = job.new_text;
    if (auto* u8 = std::get_if<std::string>(&job.input)) {
        r.doc = cm::TextDocument::build(*u8, job.options);
    } else if (auto* u16 = std::get_if<std::wstring>(&job.input)) {
        r.doc = cm::TextDocument::build(*u16, job.options);
    } else if (auto* raw = std::get_if<std::vector<uint8_t>>(&job.input)) {
        r.doc = cm::text_document_from_bytes(*raw, job.options);
    } else if (auto* make = std::get_if<std::function<std::wstring()>>(&job.input)) {
        r.doc = cm::TextDocument::build((*make)(), job.options);
    } else if (job.doc && job.relang) {
        r.doc = job.doc->with_lang(job.options.lang);
    } else {
        r.doc = job.doc;
    }
    if (r.doc) r.layout = std::make_shared<const cm::TextLayout>(cm::text_layout(*r.doc, job.cols));
    r.done = std::chrono::steady_clock::now();
    r.work_ms = std::chrono::duration<double, std::milli>(r.done - t0).count();
    return r;
}

void TextHub::land(Result r) {
    {
        std::lock_guard<std::mutex> lock(m_);
        --in_hand_;
    }
    if (down_ || !valid(r.slot)) return;
    Slot& s = slots_[r.slot];
    {
        std::lock_guard<std::mutex> lock(m_);
        if (r.gen != s.gen) return;
    }
    s.busy = false;
    if (!r.doc || !r.layout) {
        clear(r.slot, r.why.empty() ? "The text did not read" : r.why);
        return;
    }
    s.doc = r.doc;
    s.layout = r.layout;
    auto search = s.find.set_document(s.doc, r.new_text);
    s.timing.work_ms = r.work_ms;
    s.timing.wait_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - r.done).count();
    const cm::TextDocument& d = *s.doc;
    s.rows = std::make_shared<Rows>(s.doc, s.layout, binding_.highlight() && d.highlighted());
    apply_window(s);
    TextState st{};
    st.rows = s.rows;
    st.max_cols = s.layout->max_cols;
    st.number_cols = d.line_numbers() ? digits(d.line_count()) : 0;
    st.language = ss(cm::text_lang_label(d.lang()));
    st.can_highlight = d.highlighted();
    st.too_large = d.too_large_to_highlight();
    st.note = ss(d.note());
    st.status = ss(d.text().empty() ? "Empty text" : "");
    st.serial = r.new_text ? ++serial_ : s.state.serial;
    st.layout_serial = s.state.layout_serial + 1;   // the view remaps its selection
    s.state = st;
    push(r.slot);
    if (r.new_text) scan(r.slot, std::move(search));
    else push_find(r.slot);
    // The pane changed width while this was being made.
    if (s.want_cols != s.layout->wrap_cols) {
        Job job;
        job.slot = r.slot;
        job.doc = s.doc;
        queue(std::move(job));
    }
}

void TextHub::push(int slot) {
    Slot& s = slots_[slot];
    s.state.busy = s.busy;
    if (!s.state.rows) s.state.rows = std::make_shared<slint::VectorModel<TextRow>>();
    states_->set_row_data(static_cast<size_t>(slot), s.state);
}

void TextHub::shutdown() {
    if (down_) return;
    down_ = true;
    {
        std::lock_guard<std::mutex> lock(m_);
        quit_ = true;
        jobs_.clear();
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (searcher_) searcher_->stop();
}

TextHub::RowStats TextHub::row_stats() { return g_row_stats; }

bool TextHub::settled() const {
    std::lock_guard<std::mutex> lock(m_);
    if (!jobs_.empty() || in_hand_ > 0) return false;
    for (const Slot& s : slots_)
        if (s.busy || s.find.busy()) return false;
    return true;
}

std::shared_ptr<const cm::TextDocument> TextHub::document(int slot) const {
    return valid(slot) ? slots_[slot].doc : nullptr;
}
size_t TextHub::row_count(int slot) const {
    return valid(slot) && slots_[slot].layout ? slots_[slot].layout->rows.size() : 0;
}
int TextHub::wrap_cols(int slot) const {
    return valid(slot) && slots_[slot].layout ? slots_[slot].layout->wrap_cols : 0;
}
TextState TextHub::state(int slot) const { return valid(slot) ? slots_[slot].state : TextState{}; }

std::string TextHub::copy_text(int slot, int a, int b) const {
    if (!valid(slot)) return {};
    const Slot& s = slots_[slot];
    if (!s.doc) return {};
    if (a < 0) return cm::text_plain(*s.doc);
    return cm::text_between(*s.doc, static_cast<uint32_t>(a), static_cast<uint32_t>(std::max(b, 0)));
}

} // namespace castlemist::shell
