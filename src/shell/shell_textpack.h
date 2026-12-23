/// @file
/// @brief The C++ half of the text pack view (ui/textpack.slint): the manifest, the
///        voice table and the variant table, a page of lines at a time.
///
/// One worker thread owns the cm::PackBrowser (castlemist/ui/shell_textpack.h): it
/// reads the file, the pages, the search, the speakers and each sound. The UI thread
/// only sends requests and takes page-sized results (slint::invoke_from_event_loop),
/// so it never waits on a file. Only the newest request counts.
///
/// UI thread only, except run().

#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (TextPackView, PackLine)

#include "castlemist/ui/shell_textpack.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;

class App;

class TextPackPane : public std::enable_shared_from_this<TextPackPane> {
public:
    static std::shared_ptr<TextPackPane> create(App& app);
    ~TextPackPane();
    TextPackPane(const TextPackPane&) = delete;
    TextPackPane& operator=(const TextPackPane&) = delete;

    /// Shows @p bytes (a txtm, txtv or txtV packfile of the archive at @p dat_path).
    void show(std::vector<uint8_t> bytes, std::string dat_path);
    /// Shows nothing: the view goes, its sound stops, the worker drops what it had.
    void hide();
    /// Another entry started loading: the sound of this one stops.
    void entry_opened();
    void shutdown();

    bool active() const { return active_; }
    /// Nothing is on its way (for tours).
    bool settled() const;
    /// The page on show (for tours).
    const cm::PackPage& page() const { return page_; }

private:
    explicit TextPackPane(App& app) : app_(app) {}
    void bind();
    void run();
    void request();
    void land_open(uint64_t open, std::string error);
    void land_page(uint64_t open, uint64_t serial, cm::PackPage page, bool speakers, bool refresh);
    void land_sound(uint64_t open, uint64_t serial, uint32_t voice, uint64_t player, bool ok, castlemist::snd::Pcm pcm);
    void activate(int row);
    void pick(int row);
    void stop_sound();
    void set_status(const std::string& s);
    void push_rows();

    App& app_;
    bool active_ = false;
    bool down_ = false;
    cm::PackRequest request_;      ///< what the view asks for
    cm::PackPage page_;            ///< what it shows
    bool jumped_ = false;          ///< the request on its way came from Go
    bool ours_ = false;            ///< the player holds a sound this view started
    int playing_row_ = -1;
    slint::Timer sound_timer_;
    std::shared_ptr<slint::VectorModel<PackLine>> rows_ = std::make_shared<slint::VectorModel<PackLine>>();
    std::shared_ptr<slint::VectorModel<slint::SharedString>> languages_ =
        std::make_shared<slint::VectorModel<slint::SharedString>>();

    // ---- shared with the worker (m_) ----
    struct Open {
        uint64_t id = 0;
        std::vector<uint8_t> bytes;
        std::string dat_path;
    };
    struct PageJob {
        uint64_t serial = 0;
        cm::PackRequest request;
    };
    struct Sound {
        uint64_t serial = 0;
        uint32_t voice = 0;
        uint64_t player = 0;   ///< snd::playback_generation() when it was asked for
    };
    std::thread worker_;
    mutable std::mutex m_;
    std::condition_variable cv_;
    std::optional<Open> open_job_;
    std::optional<PageJob> page_job_;
    std::optional<Sound> sound_job_;
    bool quit_ = false;
    bool drop_ = false;                      ///< the view closed: the worker lets its file and tables go
    bool speakers_due_ = false;              ///< the file on show still needs its speakers read
    std::atomic<bool> stop_{false};          ///< quit_, for the worker's cancel checks
    std::atomic<uint64_t> submits_{0};       ///< grows with every request: the speaker scan yields to one
    int in_hand_ = 0;                        ///< jobs taken or posted and not yet landed
    std::atomic<uint64_t> open_id_{0};       ///< the file wanted; a job for another stops
    std::atomic<uint64_t> page_serial_{0};   ///< the page wanted
    std::atomic<uint64_t> sound_serial_{0};
};

} // namespace castlemist::shell
