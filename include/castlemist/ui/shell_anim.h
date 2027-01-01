/// @file
/// @brief The browser shell's animation viewer, below the Slint surface: the rows it
///        lists (clips, timeline markers, the graph tree), the session that loads
///        hosts and clips on a worker, and the bridge that shows them in the 3D view.
/// @ingroup ui
///
/// Three parts, in the order a selection passes through them:
///   - AnimSession takes the entry's bytes, reads them on its worker
///     (extract/anim_view.h) and publishes an AnimState on the UI thread: the file
///     or graph, the host model, the clip on show and its events.
///   - The row builders turn that state into what the lists and the timeline draw.
///     Pure, tested headless (tests/test_ui_shell_anim.cpp).
///   - anim_entry(), anim_show_host() and the transport calls reach the classic
///     preview pane: the 3D surface stays the classic D3D11 view, bare, and the
///     entry's own bytes stay current for Structure, Hex, Raw and the raw exports.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/anim_view.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/ripper/blend_tree.h"

namespace castlemist::ui::shell {

// ------------------------------------------------------------- clip list --

struct AnimBlend;

/// One line of the clip list: a clip, or the heading of a stance's clips.
struct AnimClipRow {
    int clip = -1;        ///< index into AnimFileView::clips; -1 = a heading
    std::string name;     ///< the clip's name, "clip N" when it has none; a heading's stance
    std::string direction;  ///< "Forward", "Left", ...; "" = its name has none
    std::string speed;      ///< "5.3 m/s"; "" = the file stores none, or it is not read yet
    std::string detail;   ///< "1.53 s  46 frames  149 bones"
    std::string flags;    ///< "streamed  additive  2 variants  3 events"
    std::string tip;      ///< the token and where the clip lives
    bool loaded = false;  ///< its facts come from a blob in the file
};
/// @brief The clips of @p view whose name contains @p filter (case ignored), stance by
///        stance as the proposed blend tree reads the names (ripper::blend_tags), each
///        stance in file order under a heading of its own. A file whose clips are all of
///        one stance has no heading.
/// @param own_first a model's own list (anim_model_clips): when it has animations of its own
///        beside the rest clip, those come first and the ones borrowed from other files after
///        them, under "Shared" headings that say so. Only the lines' order: AnimClipRow::clip
///        stays the clip's index.
/// @param blend its tree's clips, for the speeds of imported clips (their own banks store
///        them; AnimSession::build_blend reads those); null = only what @p view has.
std::vector<AnimClipRow> anim_clip_rows(const castlemist::extract::AnimFileView& view, const std::string& filter,
                                        const AnimBlend* blend = nullptr, bool own_first = false);
/// "2 of 5 clips": how many of @p total clips @p rows (a filtered list's) hold.
std::string anim_filter_summary(const std::vector<AnimClipRow>& rows, size_t total);
/// "5.3 m/s" for a clip's stored speed in game units (inches) per second; "" for none.
std::string anim_speed_label(float units_per_second);
/// "3 animations of its own and the rest clip, 2055 from 78 imported banks";
/// "No animations of its own (the rest clip only), ...".
std::string anim_file_summary(const castlemist::extract::AnimFileView& view);

/// The clip token models and rigs of the archive of 2026-12 carry (0x2cdf07c8ba; it
/// prints as "zeropose"): the rest pose by its name, what it does UNPROVEN. A file
/// whose only own clip is this one has no animations of its own.
constexpr uint64_t kAnimRestClipToken = 0x2cdf07c8baull;
/// The file's own clips (its own bank or inline clip, not the imports' declarations)
/// other than the rest clip.
size_t anim_own_animations(const castlemist::extract::AnimFileView& view);
/// What the model picker says when the clips play on the entry itself: "This file's
/// own rig" only when the file carries a skeleton of its own; a file that names an
/// external rig says which ("Referenced rig: <model_name(fileId)>"), a model without
/// a rig "This file's model". @p full: every clip is loaded (", every clip").
/// @p model_name: a model's label for its fileId; null function = "file <id>".
std::string anim_self_host_label(const castlemist::extract::AnimFileView& view, bool full,
                                 const std::function<std::string(uint32_t fileId)>& model_name);
/// Whether the preview still shows the entry an animation session works for, so its
/// host model may go up: the pane applied @p session_base, and the list selected it
/// too. A loose file (base 0, @p loose) is selected by being opened: the list's
/// selection still names the archive row shown before it.
bool anim_entry_current(uint32_t session_base, uint32_t applied_base, uint32_t selected_base, bool loose);

// -------------------------------------------------------------- timeline --

/// A marker on the timeline strip.
struct AnimMarker {
    float pos = 0.0f;      ///< 0..1 along the clip
    float span = 0.0f;     ///< 0..1 length (steps and charge stages), else 0
    int kind = 0;          ///< extract::AnimEventKind
    bool proven = true;
    bool outside = false;  ///< its time lies outside the clip (drawn at the nearer end)
    std::string label;
};
/// A line of the event list under the timeline.
struct AnimEventRow {
    float seconds = 0.0f;
    std::string time;     ///< "0.250 s"
    std::string kind;     ///< "Trigger", "Sound", ...
    std::string name;
    std::string payload;  ///< with "UNPROVEN" appended when the meaning is not established
    int kind_id = 0;
    bool proven = true;
};
struct AnimTimeline {
    std::vector<AnimMarker> markers;
    std::vector<AnimEventRow> rows;
};
/// @p what: what the bar shows, for "outside the clip".
AnimTimeline anim_timeline(const std::vector<castlemist::extract::AnimEvent>& events, float duration, const char* what = "clip");
/// "0.42 / 1.53 s"
std::string anim_time_label(float seconds, float duration);
const char* anim_event_kind_label(castlemist::extract::AnimEventKind kind);

/// The playhead after @p dt seconds at @p speed: wraps when @p loop, else stops at
/// the end (`playing` turns false). A zero or negative duration stays at 0.
struct AnimClock {
    float time = 0.0f;
    bool playing = false;
};
AnimClock anim_advance(AnimClock clock, float dt, float speed, float duration, bool loop);

// ----------------------------------------------------------------- graph --

enum class AnimNodeKind {
    Machine,
    State,
    Action,
    Transition,
    Note,             ///< a heading inside a state ("Variant x")
    Sequence,
    SequenceVariant,
    Group,            ///< a group of the proposed blend tree
    Clip,             ///< a clip in it
};

/// One line of the graph tree.
struct AnimGraphRow {
    uint64_t key = 0;         ///< stable id of the node, for the expanded set
    int depth = 0;
    AnimNodeKind kind = AnimNodeKind::Note;
    std::string text;
    std::string detail;
    bool expandable = false;
    bool expanded = false;
    bool playable = false;    ///< `sequence` names clips to play
    uint64_t sequence = 0;    ///< a PlayAnimation's template, or a seqn sequence id
    bool once = false;        ///< PlayAnimation flag 0x10 (plays once)
    int machine = -1;
    int state = -1;
    int target_state = -1;    ///< a transition's target in the same machine, -1 = not found
    int variant = -1;         ///< a sequence variant's index
    int clip = -1;            ///< a blend tree clip's index in AnimBlend::clips
};

struct AnimGraphOptions {
    int mode = 0;                  ///< 0 machines, 1 sequences
    std::string filter;            ///< state or sequence name contains (case ignored)
    std::set<uint64_t> expanded;   ///< keys of the open nodes
    /// A model's name for a machine's detail text; empty function = file ids.
    std::function<std::string(uint32_t fileId)> model_name;
};
std::vector<AnimGraphRow> anim_graph_rows(const castlemist::extract::AnimGraphView& graph, const AnimGraphOptions& options);

/// @brief The proposed blend tree of a model's clips (castlemist/ripper/blend_tree.h). The
///        game file does not store it.
struct AnimBlend {
    uint32_t model = 0;       ///< the model the clips are of; 0 = the entry itself
    std::vector<castlemist::ripper::BlendClip> clips;  ///< in the file's order
    castlemist::ripper::BlendNode tree;
};
/// The tree of @p view's own list of clips.
std::shared_ptr<const AnimBlend> anim_blend_of(const castlemist::extract::AnimFileView& view);
/// The tree's lines. @p filter shows the clips whose name or part contains it, and whole
/// groups by name; with a '?' in it, it is a sequence's template (anim_sequence_label) and
/// shows the clips it can play. A filter opens every group that leads to a match.
std::vector<AnimGraphRow> anim_blend_rows(const AnimBlend& blend, const std::string& filter, const std::set<uint64_t>& expanded);
/// The groups that are open at first: the first stance's moves.
std::set<uint64_t> anim_blend_open(const AnimBlend& blend);
/// "2058 clips, 1743 in groups, 315 in Other"
/// With a @p filter, how many clips its rows lead to: "2 of 7 clips".
std::string anim_blend_summary(const AnimBlend& blend, const std::string& filter = {});

uint64_t anim_machine_key(int machine);
uint64_t anim_state_key(int machine, int state);
uint64_t anim_sequence_key(size_t sequence);
/// A sequence template as text: its letters, '?' for an empty slot.
std::string anim_sequence_label(uint64_t sequence);
/// The models (fileIds) bound to @p machine, in file order.
std::vector<uint32_t> anim_machine_models(const castlemist::extract::AnimGraphView& graph, int machine);
/// The models bound to the machines that play @p sequence (a PlayAnimation action of
/// a state, its variants or its transitions), each once, in machine order: where a
/// sequence picked from the list, with no machine of its own, can find its clip.
std::vector<uint32_t> anim_sequence_models(const castlemist::extract::AnimGraphView& graph, uint64_t sequence);
/// "270 machines, 1481 models, 1854 sequences"
std::string anim_graph_summary(const castlemist::extract::AnimGraphView& graph);
/// The stance letters (a-z) the clips of @p tokens start with, sorted; 'u' first when present.
std::string anim_stances(const std::vector<uint64_t>& tokens);

// --------------------------------------------------------------- session --

/// How the session reads the archive. Opened and used on the session's worker only.
struct AnimSource {
    virtual ~AnimSource() = default;
    /// Decompressed bytes by fileId / by base id; empty = missing.
    virtual std::vector<uint8_t> read_file(uint32_t fileId) = 0;
    virtual std::vector<uint8_t> read_base(uint32_t baseId) = 0;
    /// A model to play clips on (extract::build_anim_host); null = no mesh and no rig.
    virtual std::shared_ptr<ModelPreview> build_host(const std::vector<uint8_t>& modl) = 0;
    /// The model as the classic window loads it, every imported clip decoded.
    virtual std::shared_ptr<ModelPreview> build_full(const std::vector<uint8_t>& modl) = 0;
};
/// The archive at @p datPath, opened on first use.
std::unique_ptr<AnimSource> anim_dat_source(const std::string& datPath);

struct AnimSkill;  // shell_anim_skill.h

/// What the viewer shows. Read on the UI thread; `serial` grows with every change.
struct AnimState {
    int kind = 0;                 ///< 0 nothing, 1 an animation file, 2 the graph, 3 a model's own clips
                                  ///< (the shell fills that one itself: anim_model_clips)
    uint64_t serial = 0;
    uint32_t base = 0;
    bool loading = false;         ///< the file or graph is being read
    bool busy = false;            ///< a host or a clip is being loaded
    std::string status;           ///< what the worker is doing, or why nothing shows
    std::string error;            ///< the last thing that failed, "" = nothing
    std::shared_ptr<const castlemist::extract::AnimFileView> file;
    std::shared_ptr<const castlemist::extract::AnimGraphView> graph;

    uint64_t host_serial = 0;     ///< grows when `host` changes (also to none)
    std::shared_ptr<ModelPreview> host;   ///< the model on show, without clips; null = none
    uint32_t host_file = 0;       ///< its fileId; 0 with a host = the entry itself
    bool host_self = false;       ///< the host is the entry's own rig
    bool host_picked = false;     ///< the user chose it
    bool host_full = false;       ///< `host` carries every clip of the entry (load_all_clips)
    bool host_searching = false;  ///< the models that use this file are being looked up
    std::vector<uint32_t> host_candidates;  ///< models known to use this file (fileIds)

    uint64_t clip_serial = 0;     ///< grows when the clip on show changes
    std::shared_ptr<ModelPreview> clip;   ///< carries the decoded clip (its clip vectors only); null = none
    int clip_index = -1;          ///< kind 1: index into file->clips
    uint64_t clip_token = 0;
    uint32_t clip_file = 0;       ///< the file the clip's curves came from, 0 = the entry
    std::string clip_name;
    float duration = 0.0f;
    castlemist::extract::AnimFit fit;     ///< the clip's bone tracks against the host's joints
    std::vector<float> parts;     ///< a clip in parts: the seconds of each clip `clip` carries, played in a row
    std::vector<castlemist::extract::AnimEvent> events;  ///< everything keyed on the clip, by time
    std::shared_ptr<const AnimSkill> skill;  ///< the clip is a sequence variant's; with `clip` null, one without a clip
    std::string stances;          ///< kind 2: the stance letters the graph model's clips have
    std::shared_ptr<const AnimBlend> blend;  ///< build_blend(): the clips as a proposed blend tree
    bool blend_busy = false;      ///< it is being built
};

/// @brief Loads what the animation viewer shows, one worker thread behind the UI.
///
/// Every call is made on the UI thread and returns at once; the worker's results
/// arrive through `post` (the UI thread's queue) and `changed` is called after each.
/// A newer open_*() or close() drops whatever the worker still owes the old entry.
class AnimSession {
public:
    struct Env {
        std::function<std::unique_ptr<AnimSource>()> open;          ///< called on the worker
        std::function<void(std::function<void()>)> post;            ///< runs the call on the UI thread
        std::function<std::shared_ptr<const nlohmann::json>()> tpl; ///< the struct template (worker)
        std::function<void()> changed;                              ///< UI thread: the state changed
    };
    explicit AnimSession(Env env);
    ~AnimSession();
    AnimSession(const AnimSession&) = delete;
    AnimSession& operator=(const AnimSession&) = delete;

    const AnimState& state() const;

    /// An animation file. @p fileIds are the entry's own; @p graphBase is the anic
    /// entry (0 = unknown), read once to learn which models use which files;
    /// @p rememberedHost (fileId, 0 = none) is tried when nothing better is known.
    void open_file(uint32_t base, std::vector<uint32_t> fileIds, std::shared_ptr<const std::vector<uint8_t>> bytes,
                   uint32_t graphBase, uint32_t rememberedHost);
    /// The animation graph. @p rememberedModel (fileId) plays the sequences list.
    void open_graph(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, uint32_t rememberedModel);
    void close();

    /// Kind 1: play clip @p index of the file.
    void play_clip(int index);
    /// Kind 2: play what template @p sequence resolves to for @p stance on the model
    /// of @p machine (-1 = the picked or remembered model). @p loops prefers the
    /// looping part of a clip family; @p variant picks a seqn variant for the events.
    void play_sequence(uint64_t sequence, int machine, bool loops, char stance, int variant);
    /// The proposed blend tree: of the file's own list of clips (kind 1), or of the picked
    /// model's, else of the one on show, else of one that can play @p sequence (0 = any;
    /// kind 2, the model then goes on show). A newer call replaces an older one. The
    /// speeds of imported clips follow, one bank at a time.
    void build_blend(uint64_t sequence);
    /// Play clip @p index of state().blend on its model.
    void play_blend_clip(int index);
    /// Show the clips on model @p fileId; 0 = back to the automatic choice.
    void pick_host(uint32_t fileId);
    /// No clip: back to the bind pose.
    void clear_clip();
    /// Kind 1, a file with a rig of its own: the whole model with every imported clip,
    /// as the classic window shows the entry (its Clip chooser lists them all and the
    /// exports carry them). Seconds for a skeleton file with 70 imports.
    void load_all_clips();

    /// Waits until the worker has nothing left to do (tests).
    void drain();
    /// Whether the worker has nothing in hand and nothing queued. Results it posted
    /// may still be on their way to the UI thread.
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// The session's reading side for the archive at @p datPath: `open` and `tpl` are
/// filled (the struct template is the application's own), `post` and `changed` are
/// the caller's.
AnimSession::Env anim_session_env(const std::string& datPath);

// ---------------------------------------------------------------- bridge --

/// What kind of animation entry the classic pane holds: 0 none, 1 an animation file
/// (a MODL packfile with an ANIM chunk and no GEOM), 2 the animation graph (anic).
int anim_entry_kind();

struct AnimEntry {
    int kind = 0;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;  ///< a copy of the decompressed entry
    std::string dat_path;
};
AnimEntry anim_entry();

/// @brief The clips of the model on show, when it has meshes and at least one clip that is
///        not the rest clip: clip i is item i + 1 of the clip chooser (Control::AnimClip).
///        Null for any other entry. An animation file (anim_entry_kind) has a viewer of its own.
std::shared_ptr<const castlemist::extract::AnimFileView> anim_model_clips();
/// The same for @p model (pure).
std::shared_ptr<const castlemist::extract::AnimFileView> anim_model_clips(const ModelPreview& model);

/// "12 clips, 3 from other files" for a model's own list.
std::string anim_model_clips_summary(const castlemist::extract::AnimFileView& view);
/// The model with meshes on show (an identity to compare, never to follow) and how many clips
/// it carries; null for an animation file or any other entry. Cheap: read every 100 ms.
const void* anim_model_on_show(size_t* clips);

/// Shows @p host (a copy, its clips included) in the 3D view in place of the entry's
/// own preview; the entry's bytes stay current. Null = nothing to do. @p host_file is its
/// fileId, which "Game 1:1" loads it by; 0: the host is the entry's own rig.
void anim_show_host(const std::shared_ptr<ModelPreview>& host, uint32_t host_file);
/// Replaces the clips of the model on show by @p carrier's and selects the first
/// (paused at 0); null = no clip, the bind pose. False when no model is on show.
bool anim_set_clips(const ModelPreview* carrier);
/// The transport: the shell owns the clock (speed, loop), the renderer shows a time.
void anim_seek(float seconds);
/// As anim_seek(), for a clip in parts (AnimState::parts): @p seconds from the first one's start.
void anim_seek_parts(const std::vector<float>& parts, float seconds);
/// Whether a clip is selected on the model on show, and its length.
float anim_clip_duration();
/// Turns the light opening of animation entries on (extract::set_animation_entries_light):
/// the shell's viewer loads hosts and clips itself, so the classic extraction no longer
/// opens every imported bank of a skeleton file, nor a model for the graph.
void anim_viewer_enable(bool on);

/// The remembered choices (HKCU, as the shell's other preferences): the host model
/// last picked for animation files and the model last picked for the graph.
uint32_t anim_remembered_host();
void anim_remember_host(uint32_t fileId);
uint32_t anim_remembered_graph_model();
void anim_remember_graph_model(uint32_t fileId);

} // namespace castlemist::ui::shell
