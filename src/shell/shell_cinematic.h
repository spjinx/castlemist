/// @file
/// @brief The shell's cinematic viewer (ui/cinematic.slint): a CINP's timeline, its
///        dialogue and the files it names.
///
/// One CinematicViewer per App. It owns the loading session (castlemist/ui/shell_cinematic.h,
/// CinematicSession: one worker thread), turns its state into the rows the CineView
/// global shows, and paints the timeline's strips for the time window on show. The
/// group and track lists are models of their own that paint a strip only when the list
/// draws its row (a scene has up to some 500 groups in a sequence).
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <map>
#include <memory>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (CineView and its structs)

#include "castlemist/ui/shell_cinematic.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class CinematicStage;
class CineGroupModel;
class CineTrackModel;

class CinematicViewer {
public:
    explicit CinematicViewer(App& app);
    ~CinematicViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is a cinematic.
    void entry_applied(uint32_t base);
    void shutdown();
    /// The "Movie" / "Timeline" header actions.
    void show_movie(bool movie);

    // ---- what the CineView callbacks do (also driven by the tour) ----
    void select_tab(int tab);
    void select_sequence(int sequence);
    void set_filter(const std::string& text);
    void click_group(int row);
    void close_detail();
    void zoom(float factor, float anchor);
    void pan_to(float from);
    void fit();
    void play_line(int row);
    void stop();
    void open_resource(int row);
    void set_muted(bool muted);

    // ---- state, for the tour ----
    const cm::CinematicState* state() const;
    bool settled() const;
    int sequence() const { return sequence_; }
    CinematicStage& stage() { return *stage_; }
    const std::vector<cm::CineGroupRow>& group_rows() const { return groups_; }
    const std::vector<cm::CineLineRow>& line_rows() const { return lines_; }
    const std::vector<cm::CineResourceRow>& resource_rows() const { return resources_; }

private:
    void wire();
    void ensure_session(const std::string& dat_path, uint32_t bank_index);
    void close();
    void sync();
    void rebuild_scene();
    void rebuild_groups();
    void rebuild_detail();
    void rebuild_lines();
    void rebuild_resources();
    void push_window();
    void push_playback();
    void open_sequence_menu(float x, float y);

    App& app_;
    std::string voice_text(uint32_t voice) const;
    std::string words_of(int text) const;

    std::unique_ptr<cm::CinematicSession> session_;
    std::unique_ptr<CinematicStage> stage_;  ///< the "3D" tab
    std::string dat_path_;
    uint32_t bank_index_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    bool muted_ = false;

    std::shared_ptr<slint::VectorModel<CineTabItem>> tabs_model_ = std::make_shared<slint::VectorModel<CineTabItem>>();
    std::shared_ptr<slint::VectorModel<CineTickItem>> ticks_ = std::make_shared<slint::VectorModel<CineTickItem>>();
    std::shared_ptr<CineGroupModel> group_model_;
    std::shared_ptr<CineTrackModel> track_model_;
    std::shared_ptr<slint::VectorModel<CineLineItem>> line_items_ = std::make_shared<slint::VectorModel<CineLineItem>>();
    std::shared_ptr<slint::VectorModel<CineTabItem>> kinds_ = std::make_shared<slint::VectorModel<CineTabItem>>();
    std::shared_ptr<slint::VectorModel<CineResourceItem>> resource_items_ =
        std::make_shared<slint::VectorModel<CineResourceItem>>();

    const void* view_seen_ = nullptr;
    uint64_t lookup_seen_ = 0, playback_seen_ = 0, serial_seen_ = 0;

    int sequence_ = 0;
    std::string filter_;
    std::vector<cm::CineGroupRow> groups_;
    int group_ = -2;          ///< the group whose tracks are open (CineGroupRow::group); -2 none
    cm::CineSpan span_;       ///< the whole sequence
    float from_ = 0.0f, to_ = 1.0f;  ///< the window on show, in seconds
    float strip_w_ = 0.0f;    ///< the strips' width, logical px
    std::vector<cm::CineLineRow> lines_;
    std::vector<cm::CineResourceRow> resources_;
    slint::Timer clock_;
};

/// CASTLEMIST_SHELL_TOUR_CINE=<dir>: opens a cinematic, shows its timeline with a group
/// open, its dialogue and its resources, writes a PNG of each into <dir> with tour.txt,
/// and closes the application (shell_cinematic_tour.cpp).
std::shared_ptr<void> make_cinematic_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
