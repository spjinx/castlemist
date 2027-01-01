/// @file
/// @brief The shell's animation viewers (ui/anim.slint): the clips of an animation
///        file and the animation graph, played in the classic 3D view.
///
/// One AnimViewer per App. It owns the loading session (castlemist/ui/shell_anim.h,
/// AnimSession: one worker thread), turns its state into the rows and the timeline
/// the AnimView global shows, shows the session's host model and clip in the classic
/// pane, and owns the playhead: the renderer is only ever told a time.
///
/// UI thread throughout; the session's results arrive on it through
/// slint::invoke_from_event_loop.

#pragma once

#include <chrono>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "shell.h"  // generated from ui/shell.slint (AnimView and its structs)
#include "shell_anim_skill_bar.h"
#include "shell_ticker.h"

#include "castlemist/ui/shell_anim.h"

namespace castlemist::shell {

namespace cm = castlemist::ui::shell;
class App;
class MovePanel;

class AnimViewer {
public:
    explicit AnimViewer(App& app);
    ~AnimViewer();

    /// Another entry started loading: let go of the one on show.
    void entry_opened();
    /// The classic pane applied an entry: open it here if it is an animation file or
    /// the graph. Any other model entry is remembered as "the model last looked at".
    void entry_applied(uint32_t base);
    /// A model with meshes is on show: its clip list's lit line follows the Clip chooser,
    /// and the list follows the model's clips (App::viewer_timer, ten times a second).
    void follow_model();
    /// The loop is ending: stop the timers and the worker.
    void shutdown();

    // ---- what the AnimView callbacks do (also driven by the tour) ----
    void click_clip(int row);
    void set_clip_filter(const std::string& text);
    void click_node(int row);
    void toggle_node(int row);
    void set_graph_mode(int mode);
    void set_graph_filter(const std::string& text);
    /// An animation file's side: its clips as a list (0) or as the proposed blend tree (1). A
    /// model's also has the Move panel (2, shell_move.h).
    void set_clip_mode(int mode);
    void pick_host(uint32_t fileId, bool remember);
    void set_stance(char stance);
    void toggle_play();
    void rest_pose();
    void seek(float position, bool final);
    void set_speed(float speed);
    void load_all();
    /// The sequence cards' "Play in 3D" (shell_anim_docs.h): lists sequence @p sequence
    /// in the graph's sequences and plays its variant @p variant (-1 the sequence).
    /// Waits for the graph when it is still being read.
    void show_sequence(uint64_t sequence, int variant);
    /// The sequence cards' "Blend tree": the graph's proposed blend tree, filtered to the
    /// clips sequence @p sequence can play. Waits for the graph as show_sequence() does.
    void show_tree(uint64_t sequence);

    // ---- state, for the tour ----
    /// The session's state, or that of a model's own clips; null before the first of either.
    const cm::AnimState* state() const;
    /// Nothing is loading and the worker has nothing in hand.
    bool settled() const;
    /// @name An animation file's own list
    /// @{
    int file_clip() const;          ///< the clip that plays, a place in its AnimFileView::clips; -1 = none
    void play_file_clip(int clip);
    /// @}
    const std::vector<cm::AnimClipRow>& clip_rows() const { return clip_rows_; }
    const std::vector<cm::AnimGraphRow>& graph_rows() const { return graph_rows_; }
    const cm::AnimTimeline& timeline() const { return timeline_; }
    bool host_on_show() const { return host_on_show_; }
    /// What the model picker says when the entry itself plays the clips.
    std::string self_host_label() const;
    float duration() const { return duration_; }
    float time() const { return clock_.time; }
    bool playing() const { return clock_.playing; }
    SkillBar& skill_bar() { return *skill_; }
    /// The anic entry of the open index, 0 when there is none.
    uint32_t graph_base();
    MovePanel& move() { return *move_; }

private:
    using Clock = std::chrono::steady_clock;

    void wire();
    void ensure_session(const std::string& dat_path);
    void close();
    void open_model_clips();
    void open_move();             ///< the Move panel for the model on show, when it is the side's choice
    void close_model_clips();
    void play_model_clip(int clip);
    void sync();
    void apply_clip();
    void play_full_clip(int clip);
    void rebuild_clip_rows(bool speeds_only = false);
    void mark_clip_row();
    void sync_summary();          ///< the line over the lists: with a filter, how many clips match
    void rebuild_graph_rows();
    bool tree_on() const;         ///< the side shows the proposed blend tree
    void sync_tree();
    void push_timeline(const std::vector<castlemist::extract::AnimEvent>& events);
    void push_position();
    void run_clock(bool on);
    void tick();
    void open_host_menu(float x, float y);
    void open_stance_menu(float x, float y);
    void open_speed_menu(float x, float y);
    void accept_pick(const std::string& text);
    std::string model_label(uint32_t fileId) const;
    void reveal_node(int row);

    App& app_;
    std::unique_ptr<cm::AnimSession> session_;
    std::string dat_path_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);

    std::shared_ptr<slint::VectorModel<AnimClipItem>> clips_ = std::make_shared<slint::VectorModel<AnimClipItem>>();
    std::shared_ptr<slint::VectorModel<AnimNodeItem>> nodes_ = std::make_shared<slint::VectorModel<AnimNodeItem>>();
    std::shared_ptr<slint::VectorModel<AnimMarkerItem>> markers_ = std::make_shared<slint::VectorModel<AnimMarkerItem>>();
    std::shared_ptr<slint::VectorModel<AnimEventItem>> events_ = std::make_shared<slint::VectorModel<AnimEventItem>>();

    // What was last pushed, so a state change only redoes what it touched.
    uint64_t host_seen_ = 0, clip_seen_ = 0;
    const void* file_seen_ = nullptr;
    const void* graph_seen_ = nullptr;
    bool host_on_show_ = false;   ///< the session's host is the model in the classic view

    // The clip list.
    std::vector<cm::AnimClipRow> clip_rows_;
    std::string clip_filter_;
    int full_clip_ = -1;          ///< load_all() and a model's clips: the one picked from the model's own set
    const void* speeds_seen_ = nullptr;  ///< the blend whose speeds the list shows
    slint::Timer speeds_timer_;   ///< the speeds come bank by bank: the list is redone a few times a second at most
    slint::Timer clip_rest_;
    int pending_clip_row_ = -1;

    // A model with meshes and clips of its own: kind 3, no session. The classic
    // transport under the view plays them; this is only the list and the tree.
    cm::AnimState model_state_;
    const void* model_seen_ = nullptr;   ///< the ModelPreview the list was made from
    size_t model_clips_seen_ = 0;
    uint32_t model_base_ = 0;            ///< its entry
    std::unique_ptr<MovePanel> move_;
    bool move_on_ = false;               ///< the side shows the Move panel

    // The graph.
    std::vector<cm::AnimGraphRow> graph_rows_;
    int graph_mode_ = 0;
    std::string graph_filter_;
    std::set<uint64_t> expanded_;
    bool clip_tree_ = false;          ///< an animation file shows its blend tree
    bool tree_asked_ = false;         ///< for this entry, since the tree was last turned on
    const void* blend_seen_ = nullptr;
    uint32_t blend_model_ = 0;        ///< the model whose tree is on show
    struct Playing {
        bool set = false;
        cm::AnimNodeKind kind = cm::AnimNodeKind::Note;
        int machine = -1, state = -1, variant = -1;
        uint64_t sequence = 0;
        bool once = false;
        int clip = -1;            ///< a blend tree clip
    } playing_;
    char stance_ = 'u';
    struct ShowSequence {
        bool set = false;
        uint64_t sequence = 0;
        int variant = -1;
        bool tree = false;        ///< show_tree()
    } show_sequence_;   ///< show_sequence() asked before the graph was read

    // The transport.
    cm::AnimClock clock_;
    cm::AnimTimeline timeline_;
    float duration_ = 0.0f;
    float speed_ = 1.0f;
    bool loop_ = true;
    bool scrubbing_ = false;
    std::unique_ptr<SkillBar> skill_;  ///< the clip as a skill at its real speed
    bool skill_on() const { return skill_ && skill_->play().on(); }
    void skill_changed(double seconds);
    void show_pose();                  ///< the model at the playhead
    ShellTicker clock_timer_{[this] { tick(); }};
    Clock::time_point last_tick_;

    // The model choice.
    int pick_mode_ = 0;            ///< the id field takes 0 a file id, 1 a base id
    uint32_t last_model_file_ = 0; ///< the model entry last looked at (its fileId)
    uint32_t graph_base_ = 0;
    const void* graph_base_cat_ = nullptr;
};

/// CASTLEMIST_SHELL_TOUR_ANIM=<dir>: opens an animation file, plays a clip with
/// events, then the animation graph and one of its states, writes a PNG of each
/// into <dir> with tour.txt, and closes the application (shell_anim_tour.cpp).
std::shared_ptr<void> make_anim_tour(App& app, const std::string& dir);

} // namespace castlemist::shell
