/// @file
/// @brief The C++ half of the shell's text viewer (ui/text_view.slint): slots of
///        texts, built and laid out on a worker, served to Slint row by row.
///
/// Reuse, in three steps (any window from ui/shell.slint, which exports TextViews):
///
///   // 1. once per window
///   auto hub = TextHub::create(window);         // wires the TextViews global
///   hub->set_copy([](const std::string& utf8) { ... });   // the clipboard
///   const int slot = hub->add();                // one slot per TextViewer on show
///   // 2. in the .slint
///   TextViewer { slot: 1; }                     // the slot number add() returned
///   // 3. whenever the text changes (UI thread)
///   hub->set_text(slot, utf8_or_utf16);         // language picked from the text
///   hub->set_text(slot, xml, {.detect = false, .lang = cm::TextLang::Xml});
///   hub->clear(slot, "Nothing to show");
///
/// Building the document (castlemist/ui/shell_text.h: decoding, the show limit,
/// colours) and breaking it into rows for the pane's width run on one worker thread.
/// Only the newest request of a slot counts. Slint asks for the rows it draws; each
/// is made then (text_row), so a text of millions of lines costs the rows on screen.
///
/// The search bar (Ctrl+F) needs nothing from the owner: each slot has its search
/// (cm::TextFinder), scanned on a second thread, and a new text is searched again.
///
/// UI thread only, except where a function says otherwise.

#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <variant>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (TextViews, TextState, TextRow, TextRun)

#include "castlemist/ui/shell_text.h"
#include "castlemist/ui/shell_text_search.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

class TextHub : public std::enable_shared_from_this<TextHub> {
public:
    /// Binds @p window's TextViews global.
    template <class Window>
    static std::shared_ptr<TextHub> create(const slint::ComponentHandle<Window>& window);
    ~TextHub();
    TextHub(const TextHub&) = delete;
    TextHub& operator=(const TextHub&) = delete;

    /// A new, empty slot. Slot 0 exists from the start.
    int add();
    /// Shows a text; built on the worker.
    void set_text(int slot, std::string utf8, const cm::TextOptions& options = {});
    void set_text(int slot, std::wstring utf16, const cm::TextOptions& options = {});
    /// Shows the text @p make returns, called on the worker: for a text that is slow to
    /// produce (a listing that resolves names, a conversion).
    void set_source(int slot, std::function<std::wstring()> make, const cm::TextOptions& options = {});
    /// Shows bytes of unknown encoding (cm::text_document_from_bytes: UTF-8, else ANSI).
    void set_bytes(int slot, std::vector<uint8_t> bytes, const cm::TextOptions& options = {});
    /// Shows a document already built.
    void set_document(int slot, std::shared_ptr<const cm::TextDocument> doc);
    /// The same text read as @p lang (built again on the worker).
    void set_lang(int slot, cm::TextLang lang);
    /// Shows no text; @p status says why.
    void clear(int slot, const std::string& status = {});
    /// Where Copy and Ctrl+C put their text (UTF-8).
    void set_copy(std::function<void(const std::string&)> sink) { copy_ = std::move(sink); }
    /// The loop is ending.
    void shutdown();

    // ---- state, for tours and tests ----
    bool settled() const;
    std::shared_ptr<const cm::TextDocument> document(int slot) const;
    /// The rows Slint shows for @p slot (count and the wrap width they were made for).
    size_t row_count(int slot) const;
    int wrap_cols(int slot) const;
    /// What the toolbar says (the language, the notes).
    TextState state(int slot) const;
    /// The search of @p slot, and what its bar shows.
    const cm::TextFinder* finder(int slot) const { return valid(slot) ? &slots_[slot].find : nullptr; }
    /// The text between byte offsets @p a and @p b (either order) of @p slot; the
    /// whole text when @p a is negative.
    std::string copy_text(int slot, int a, int b) const;
    /// The last text that landed in @p slot: ms on the worker, and ms from the worker's
    /// end until the UI thread took it (a busy UI thread shows here).
    struct Timing {
        double work_ms = 0, wait_ms = 0;
    };
    Timing timing(int slot) const { return valid(slot) ? slots_[slot].timing : Timing{}; }
    /// Rows Slint asked for since the start, the runs they held and the ms they took
    /// (UI thread; for the tour).
    struct RowStats {
        size_t rows = 0, runs = 0;
        double ms = 0;
    };
    static RowStats row_stats();

    /// What create() binds.
    struct Binding {
        std::function<void(std::shared_ptr<slint::Model<TextState>>)> set_states;
        std::function<bool()> highlight;
        std::function<void(std::function<void(int, int)>)> on_layout;
        std::function<void(std::function<void()>)> on_highlight_changed;
        std::function<void(std::function<void(int, int, int)>)> on_copy;
        std::function<void(std::function<int(int, int, int)>)> on_word_at;
        std::function<void(std::function<void(int, int, int)>)> on_view_cols;
        std::function<void(std::function<int(int, int, int)>)> on_offset_at;
        std::function<void(std::function<int(int, int)>)> on_row_of;
        std::function<void(std::function<int(int, int)>)> on_col_of;
        std::function<void(std::shared_ptr<slint::Model<TextFind>>)> set_finds;
        std::function<void(std::function<void(int, slint::SharedString, bool, bool, int)>)> on_find;
        std::function<void(std::function<void(int, int, int)>)> on_find_step;
    };

private:
    class Rows;
    struct Slot {
        TextState state{};
        std::shared_ptr<const cm::TextDocument> doc;
        std::shared_ptr<const cm::TextLayout> layout;
        std::shared_ptr<Rows> rows;
        int want_cols = 0;          ///< the width Slint asked for (0: no wrap)
        int view_first = 0, view_count = 200;   ///< the columns on screen
        Timing timing;
        cm::TextFinder find;
        int find_shown = 0;         ///< the reveal_serial() Slint was told of
        uint64_t gen = 0;
        bool busy = false;
    };
    struct Job {
        int slot = 0;
        uint64_t gen = 0;
        std::variant<std::monostate, std::string, std::wstring, std::vector<uint8_t>,
                     std::function<std::wstring()>>
            input;   ///< text to build
        std::shared_ptr<const cm::TextDocument> doc;                     ///< or a document
        cm::TextOptions options;
        bool relang = false;        ///< doc->with_lang(options.lang)
        int cols = 0;
        bool new_text = false;      ///< the view goes back to the top
    };
    struct Result {
        int slot = 0;
        uint64_t gen = 0;
        std::shared_ptr<const cm::TextDocument> doc;
        std::shared_ptr<const cm::TextLayout> layout;
        bool new_text = false;
        double work_ms = 0;
        std::chrono::steady_clock::time_point done;
        std::string why;   ///< the job threw: what to say instead of the text
    };

    TextHub() = default;
    void bind(Binding b);
    void queue(Job job);
    void run();
    static Result work(Job& job);
    static Result failed(const Job& job, std::string why);
    void land(Result r);
    void relayout(int slot, int cols);
    void view_cols(int slot, int first, int count);
    void apply_window(Slot& s);
    void find(int slot, std::string needle, const cm::TextSearchOptions& options, int from);
    void scan(int slot, std::optional<cm::TextFinder::Request> request);
    void land_find(int slot, uint64_t gen, cm::TextSearchResult r);
    void push_find(int slot);
    void push(int slot);
    bool valid(int slot) const { return slot >= 0 && slot < static_cast<int>(slots_.size()); }

    Binding binding_;
    std::shared_ptr<slint::VectorModel<TextState>> states_ = std::make_shared<slint::VectorModel<TextState>>();
    std::shared_ptr<slint::VectorModel<TextFind>> finds_ = std::make_shared<slint::VectorModel<TextFind>>();
    std::vector<Slot> slots_;
    std::unique_ptr<cm::TextSearchWorker> searcher_;
    std::function<void(const std::string&)> copy_;
    int serial_ = 0;
    bool down_ = false;

    std::thread worker_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    bool quit_ = false;
    int in_hand_ = 0;
};

template <class Window>
std::shared_ptr<TextHub> TextHub::create(const slint::ComponentHandle<Window>& window) {
    std::shared_ptr<TextHub> hub(new TextHub());
    slint::ComponentWeakHandle<Window> weak(window);
    Binding b;
    b.set_states = [weak](std::shared_ptr<slint::Model<TextState>> m) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().set_states(std::move(m));
    };
    b.highlight = [weak] {
        auto w = weak.lock();
        return w ? (*w)->template global<TextViews>().get_highlight() : true;
    };
    b.on_layout = [weak](std::function<void(int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_layout(std::move(f));
    };
    b.on_highlight_changed = [weak](std::function<void()> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_highlight_changed(std::move(f));
    };
    b.on_copy = [weak](std::function<void(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_copy(std::move(f));
    };
    b.on_word_at = [weak](std::function<int(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_word_at(std::move(f));
    };
    b.on_view_cols = [weak](std::function<void(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_view_cols(std::move(f));
    };
    b.on_offset_at = [weak](std::function<int(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_offset_at(std::move(f));
    };
    b.on_row_of = [weak](std::function<int(int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_row_of(std::move(f));
    };
    b.on_col_of = [weak](std::function<int(int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_col_of(std::move(f));
    };
    b.set_finds = [weak](std::shared_ptr<slint::Model<TextFind>> m) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().set_finds(std::move(m));
    };
    b.on_find = [weak](std::function<void(int, slint::SharedString, bool, bool, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_find(std::move(f));
    };
    b.on_find_step = [weak](std::function<void(int, int, int)> f) {
        if (auto w = weak.lock()) (*w)->template global<TextViews>().on_find_step(std::move(f));
    };
    hub->bind(std::move(b));
    return hub;
}

} // namespace castlemist::shell
