/// @file
/// @brief The shell's web browser viewers (ui/web.slint): ICU data, Chromium resource
///        packs, V8 startup snapshots and Flash movies.
///
/// One WebViewer per App (view kind 53). An entry the classic pane applied is read on
/// the viewer's own worker thread (castlemist/format/web_*.h); the UI thread only
/// copies the result into the WebView global. Picking an entry or a resource runs on
/// the same worker (unpacking, decoding an image, drawing a font sheet, building a
/// bundle's text), and only the newest request counts, so running down the list never
/// queues stale work. Images and texts are shown by the pane's own viewers: a slot of
/// App's ImageHub and of its TextHub (image_view.h, text_view.h), added for this card.
///
/// UI thread throughout, except the worker; results arrive on the UI thread through
/// slint::invoke_from_event_loop.

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (WebView and its structs)

#include "castlemist/ui/shell_web.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class WebViewer {
public:
    explicit WebViewer(App& app);
    ~WebViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is a web browser file.
    void entry_applied(uint32_t base);
    /// The loop is ending: stop the worker.
    void shutdown();

    // ---- what the WebView callbacks do (also driven by the tour) ----
    void select_chip(int chip);
    void set_filter(const std::string& text);
    /// Shows row @p row of the list (an index into the rows on show).
    void pick_row(int row);
    /// pick_row, and the list scrolled to show it (the tour; a click needs no scroll).
    void show_row(int row);
    void toggle_hex();
    /// The row whose entry is resource @p id (a pack) or named @p name (ICU); -1 none.
    int row_of_id(uint32_t id) const;
    int row_of_name(const std::string& name) const;
    /// The first row whose line @p pred accepts; -1 none.
    int find_row(const std::function<bool(const cm::WebRow&)>& pred) const;

    // ---- state, for the tour and tests ----
    /// Nothing is being read and the worker has nothing in hand.
    bool settled() const;
    cm::WebDoc kind() const;
    size_t row_count() const;
    std::string error() const;
    int image_slot() const { return image_slot_; }
    int text_slot() const { return text_slot_; }

    /// What the worker reads a document into.
    struct Doc;

private:
    void wire();
    void post(std::function<void()> work, std::function<void()> failed);
    void run();
    void close();
    void land_doc(uint64_t gen, std::shared_ptr<Doc> doc);
    void rebuild_rows(bool pick_first = false);
    void clear_item();
    void show_item();
    void layout_chips();

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    class RowModel;
    std::shared_ptr<Doc> doc_;
    uint64_t doc_gen_ = 0;          ///< grows with every entry; a result for an older one is dropped
    uint64_t item_gen_ = 0;         ///< grows with every pick
    std::atomic<uint64_t> want_doc_{0};
    std::atomic<uint64_t> want_rows_{0};
    std::atomic<uint64_t> want_item_{0};   ///< item_gen_ for the worker: an older pick still queued is skipped
    bool loading_ = false;
    bool item_busy_ = false;
    bool rows_busy_ = false;
    int chip_ = 0;
    std::string filter_;
    int row_ = -1;
    bool hex_ = false;
    int image_slot_ = -1, text_slot_ = -1;
    bool image_used_ = false, text_used_ = false;

    std::shared_ptr<slint::VectorModel<WebChipItem>> chips_ = std::make_shared<slint::VectorModel<WebChipItem>>();
    std::shared_ptr<RowModel> row_items_;
    std::shared_ptr<slint::VectorModel<WebFactItem>> facts_ = std::make_shared<slint::VectorModel<WebFactItem>>();
    std::shared_ptr<slint::VectorModel<WebSectionItem>> sections_ = std::make_shared<slint::VectorModel<WebSectionItem>>();
    float strip_w_ = 0;             ///< the chip strip's width, as Slint last said
    slint::Timer rest_;
    int pending_row_ = -1;

    std::thread worker_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> jobs_;
    bool quit_ = false;
    int in_hand_ = 0;
};

/// CASTLEMIST_SHELL_TOUR_WEB=<dir>: opens the archive's ICU data, a resource pack with
/// an image, a text and a font picked, a V8 snapshot and a Flash movie, writes a PNG of
/// each into <dir> with tour.txt, and closes the application (shell_web_tour.cpp).
std::shared_ptr<void> make_web_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
