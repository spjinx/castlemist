/// @file
/// @brief The shell's font viewers (ui/font.slint): an outline font, the bitmap font
///        table (AFNT) and its glyph files.
///
/// One FontViewer per App (view kind 66). An entry the classic pane applied is read on
/// the viewer's own worker thread (castlemist/ui/shell_font.h over
/// castlemist/format/font_files.h); the UI thread only copies the result into the
/// FontView global. Drawing runs on the same worker: the sample lines, a page of the
/// character grid, a page of glyphs. Only the newest request of each counts, so typing
/// in the sample box or holding Next never queues stale work.
///
/// An outline font lives in the document the worker made (cm::OutlineFont, DirectWrite
/// over the file's own bytes; nothing is installed). It is let go when another entry
/// opens, once the worker has finished what it had in hand.
///
/// A glyph page is shown by the pane's own image viewer: a slot of App's ImageHub,
/// added for this card.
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

#include "shell.h"  // generated from ui/shell.slint (FontView and its structs)

#include "castlemist/ui/shell_font.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;

class FontViewer {
public:
    explicit FontViewer(App& app);
    ~FontViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is a font document.
    void entry_applied(uint32_t base);
    /// The loop is ending: stop the worker.
    void shutdown();

    // ---- what the FontView callbacks do ----
    void set_sample(const std::string& text);
    /// The outline card is @p width logical pixels wide.
    void set_view_width(float width);
    void grid_step(int step);
    void pick_font(int index);
    /// The text drawn with the bitmap font picked.
    void set_text(const std::string& text);
    /// Draws the text again, in place of a range's letters.
    void show_text();
    /// Shows the letters of slot @p slot in the font picked; -1 the last one shown, or the first there is.
    void show_letters(int slot);
    /// Saves what the font table's page shows as a PNG.
    void save_picture();
    /// Opens the glyph file of slot @p slot of the font picked.
    void open_slot(int slot);
    /// -1 and 1 a page; -2 the first, 2 the last.
    void page_step(int step);
    void save_page();
    void save_all();
    void open_table();
    /// The catalogue was read or read again: a glyph file that could not find the
    /// font table before looks for it now.
    /// @p failed: no catalogue came.
    void catalog_changed(bool failed = false);

    // ---- state, for tests ----
    /// Nothing is being read or drawn and the worker has nothing in hand.
    bool settled() const;
    cm::FontDoc kind() const;
    std::string error() const;
    int image_slot() const { return image_slot_; }

    /// What the worker reads a document into.
    struct Doc;

private:
    void wire();
    void post(std::function<void()> work, std::function<void()> failed);
    void run();
    void close();
    void land_doc(uint64_t gen, std::shared_ptr<Doc> doc);
    void draw_lines();
    void draw_grid();
    void show_page();
    void draw_bitmap();
    void place_glyphs();
    float scale() const;

    App& app_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    std::shared_ptr<Doc> doc_;
    uint64_t doc_gen_ = 0;              ///< grows with every entry; a result for an older one is dropped
    uint64_t lines_gen_ = 0, grid_gen_ = 0, page_gen_ = 0;
    std::atomic<uint64_t> want_doc_{0};
    std::atomic<uint64_t> want_lines_{0};   ///< the newest request, for the worker: an older one still queued is skipped
    std::atomic<uint64_t> want_grid_{0};
    std::atomic<uint64_t> want_page_{0};
    bool loading_ = false;
    int busy_ = 0;                      ///< drawings asked for and not yet landed
    bool saving_ = false;
    bool catalog_failed_ = false;
    std::string sample_;
    std::string text_;                  ///< drawn with the bitmap font; stays from one opening to the next
    bool letters_ = false;              ///< the font table's page shows a range's letters, not the text
    int slot_ = -1;                     ///< the range picked
    size_t range_pages_ = 0;            ///< the pages of the range on show
    cm::ImagePixels shown_;             ///< what the font table's page shows, to save
    std::wstring shown_name_;           ///< the file name the save window suggests for it
    float view_w_ = 0;                  ///< as Slint last said; 0 before it has
    size_t grid_page_ = 0;
    int font_ = -1;
    size_t page_ = 0;
    int image_slot_ = -1;
    bool image_used_ = false;

    std::shared_ptr<slint::VectorModel<FontSampleItem>> samples_ = std::make_shared<slint::VectorModel<FontSampleItem>>();
    std::shared_ptr<slint::VectorModel<FontTableItem>> fonts_ = std::make_shared<slint::VectorModel<FontTableItem>>();
    std::shared_ptr<slint::VectorModel<FontSlotItem>> slots_ = std::make_shared<slint::VectorModel<FontSlotItem>>();
    std::vector<uint32_t> slot_bases_;  ///< the entry each slot row opens; 0 none
    slint::Timer rest_;

    std::thread worker_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::deque<std::function<void()>> jobs_;
    bool quit_ = false;
    int in_hand_ = 0;
};

} // namespace castlemist::shell
