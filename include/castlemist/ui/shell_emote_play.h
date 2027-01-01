/// @file
/// @brief Playing an emote's variant on its model, inside the emote card
///        (shell_anim_docs.h): which clips the variant names, which body they belong
///        to, and the clock that runs the marker along the variant's bar.
/// @ingroup ui
///
/// Three parts, in the order a click passes through them:
///   - EmoteResolver turns a variant (the emote's token and one timing) into a body and
///     its clips, reading the archive through an EmoteSource.
///   - EmotePlaySession runs the resolver on a worker; the newest click wins.
///   - emote_advance() / emote_bar_pos() are the clock. Pure.
///
/// How a body is found (measured on the 1,484 variants of the 2026-12 archive). A
/// variant names a model file, and the file is one of three things:
///   1. a model with meshes: it is the body;
///   2. a race's skeleton: the Composite says which race and gender it belongs to
///      (CompositeRace::skeleton_file), and the body is that race's bare body, composed
///      as the Character Ripper does;
///   3. a skeleton of its own with no mesh: the body is a model the animation graph
///      lists, or another variant names, that imports the file's clips AND has its bones;
///      of several, the one that has the most of them, then the nearest file.
/// Nothing else is tried: a clip is never put on a rig the files do not tie it to.
///
/// How the clips are found: ripper::resolve_emote_parts, with one rule before it. A
/// token that carries a part number and has a single timed part names that clip itself:
/// "ugesit12" is timed as an intro of 3,666 ms, the length of ugesit12, not of ugesit04
/// (so on all 11 models that have it).

#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/anim_view.h"
#include "castlemist/format/composite.h"

namespace castlemist::ui::shell {

// ----------------------------------------------------------------- clips --

/// One clip of a variant, and the stretch of the variant's bar it runs along.
struct EmotePart {
    enum Kind { Intro = 0, Loop = 1, Outro = 2, Whole = 3 };
    int kind = Whole;
    int clip = -1;              ///< emote_parts: index into the model's clips; EmotePlay: into its carrier's
    float start = 0, span = 1;  ///< 0..1 of the variant's own bar (intro + loop + outro)
    float seconds = 0;          ///< the clip's own length, once it is decoded
    float play = 0;             ///< how long it runs: the rest of the clip, or a loop's own time when that is longer
    float from = 0;             ///< seconds into the clip where it starts (the emote's start offset; the first part only)
};
/// The clips of a variant among a model's clip @p tokens, in playing order. Empty when
/// the model has none. @p missing gets the names of timed parts that have no clip while
/// others do ("outro"). A clip of the whole emote is a Loop when only a loop is timed.
std::vector<EmotePart> emote_parts(uint64_t token, const castlemist::model::EmoteAnimation::Timing& timing,
                                   const std::vector<uint64_t>& tokens, std::vector<std::string>* missing = nullptr);

// ---------------------------------------------------------------- bodies --

/// The race whose skeleton file is @p skeletonFile and that has a bare body to show:
/// a player race and gender before the creature sets that share its rig. Null when none.
const castlemist::composite::CompositeRace* emote_body_race(const castlemist::composite::Composite& comp,
                                                            uint32_t skeletonFile);
/// "HumanFemale" -> "Human female"; a name of another shape as it is.
std::string emote_race_label(const std::string& race);
/// How much of a skeleton a model has, 0..1: the share of @p skeleton's bones that are
/// among @p model's, by name. One way: a prop with three of its hundred bones has 3%.
float emote_rig_coverage(const std::vector<std::string>& skeleton, const std::vector<std::string>& model);
/// A model stands in for a bare skeleton from this coverage on (some leave out a helper).
inline constexpr float kEmoteRigCoverage = 0.95f;
/// What the body cache counts for a body: its textures, cube maps and meshes, in bytes.
size_t emote_body_bytes(const ModelPreview& body);
/// The bodies kept at hand, in bytes. A race's is 9 to 17 MB, the largest model's 295 MB.
inline constexpr size_t kEmoteBodyCache = size_t(256) << 20;

/// A model file as the resolver needs it.
struct EmoteModel {
    uint32_t file = 0;
    bool meshes = false;            ///< it has meshes of its own
    std::vector<uint64_t> tokens;   ///< its clips, its imports' included
    std::vector<uint32_t> banks;    ///< per clip, the import it is in (0 = the file itself)
    std::vector<uint32_t> imports;  ///< the files it takes clips from
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::shared_ptr<const castlemist::extract::AnimFileView> view;
};

/// How the resolver reaches the archive. Used on one worker, but for race_body(). Any call
/// may throw on a malformed file: the resolver takes that as "not there".
struct EmoteSource {
    virtual ~EmoteSource() = default;
    /// The model file @p file; null when it is missing or not a model.
    virtual std::shared_ptr<const EmoteModel> model(uint32_t file) = 0;
    /// Its rig, meshes and textures, without clips; null when it has neither mesh nor rig.
    virtual std::shared_ptr<ModelPreview> build(const EmoteModel& model) = 0;
    /// The Composite race emote_body_race() finds for a skeleton file; "" when none.
    virtual std::string race_of(uint32_t skeletonFile) = 0;
    /// The bare body of a Composite race; null when it does not build. Slow, and called
    /// from another thread than the rest.
    virtual std::shared_ptr<ModelPreview> race_body(const std::string& race) = 0;
    /// Clip @p index of @p model (into its tokens), with its full curves.
    virtual bool clip(const EmoteModel& model, int index, castlemist::model::AnimClip& out, std::string& error) = 0;
    /// Whether an animation file can be read at all.
    virtual bool readable(uint32_t file) = 0;
    /// The models the emote file and the animation graph (base id @p graphBase, 0 =
    /// unknown) name: where a body for a bare skeleton is looked for.
    virtual std::vector<uint32_t> listed_models(uint32_t graphBase) = 0;
};
/// The archive at @p datPath, opened at the first read. @p tpl is the struct template;
/// @p emoteModels the model files the open emote file names.
std::shared_ptr<EmoteSource> emote_dat_source(const std::string& datPath, std::shared_ptr<const nlohmann::json> tpl,
                                              std::vector<uint32_t> emoteModels);

// -------------------------------------------------------------- resolver --

enum class EmoteWhy {
    Ok = 0,
    NoFile,      ///< the variant's model file is missing or not a model
    NoClip,      ///< the model has no clip for the emote
    BankFailed,  ///< an animation file the model takes clips from did not read
    NoBody,      ///< a bare skeleton no model with meshes uses
    BodyFailed,  ///< the body is known but did not load
    ClipFailed,  ///< the clip did not read or decode
    WrongRig,    ///< the clip's bones are not the body's: not played
    Cancelled,   ///< a newer click came
};

/// What a variant plays.
struct EmotePlay {
    EmoteWhy why = EmoteWhy::Ok;
    std::string message;                        ///< why nothing plays, in plain words; "" when it does
    std::shared_ptr<const ModelPreview> body;   ///< its own clips are not set
    uint32_t body_file = 0;                     ///< the model shown; the skeleton file for a race body
    std::string race;                           ///< the Composite race of a race body
    std::string label;                          ///< "Human female", "Model 989077"
    std::shared_ptr<const ModelPreview> clips;  ///< carries the decoded clips only
    std::vector<EmotePart> parts;               ///< in playing order
    std::string clip_names;                     ///< "shake04 + shake08 + shake12"
    std::string note;                           ///< what the viewer should know ("" = nothing)
    float seconds() const;                      ///< how long the parts run together
};

struct EmoteAsk {
    uint64_t token = 0;
    castlemist::model::EmoteAnimation::Timing timing;
    uint32_t graph_base = 0;
    /// Only the body of `timing.modelFileId`, no clip (the bone scale view,
    /// shell_bone_play.h). `body_models` is where the body of a bare skeleton is looked for,
    /// in place of the models the emote file and the graph name.
    bool body_only = false;
    std::vector<uint32_t> body_models;
};

class EmoteResolver {
public:
    using Cancelled = std::function<bool()>;
    using Progress = std::function<void(const std::string&)>;
    /// Builds a race's body (null = failed or cancelled). Set by the session, which runs
    /// it on a thread of its own; by default the source's, on the caller's.
    using RaceBody = std::function<std::shared_ptr<ModelPreview>(const std::string& race, const Cancelled&)>;

    explicit EmoteResolver(std::shared_ptr<EmoteSource> source, RaceBody race_body = {},
                           size_t body_cache = kEmoteBodyCache);
    EmoteResolver(const EmoteResolver&) = delete;
    EmoteResolver& operator=(const EmoteResolver&) = delete;
    /// @p load false: finds the clips and the body and says whether both are there, but
    /// decodes no clip and composes no race body (the census over the whole file).
    EmotePlay resolve(const EmoteAsk& ask, const Cancelled& cancelled = {}, const Progress& progress = {}, bool load = true);

private:
    /// What the search for a bare skeleton's body knows of a listed model. One that did
    /// not read, or threw, is remembered empty and not tried again.
    struct Rig {
        bool meshes = false;
        std::vector<uint32_t> imports;
        bool built = false;  ///< `joints` is known
        std::vector<std::string> joints;
    };
    std::shared_ptr<const EmoteModel> model(uint32_t file);
    std::shared_ptr<const ModelPreview> body(const std::string& key,
                                             const std::function<std::shared_ptr<ModelPreview>()>& make);
    std::shared_ptr<const ModelPreview> body_of(const EmoteModel& m);
    Rig& rig(uint32_t file);
    uint32_t unread_bank(const EmoteModel& m, const Cancelled& cancelled);

    std::shared_ptr<EmoteSource> source_;
    RaceBody race_body_;
    std::vector<std::pair<std::string, std::shared_ptr<const ModelPreview>>> bodies_;  ///< newest first
    std::vector<std::shared_ptr<const EmoteModel>> models_;                            ///< newest first
    size_t body_cache_;
    std::map<uint32_t, Rig> rigs_;
    std::map<uint32_t, bool> readable_;
    std::vector<uint32_t> listed_;
    std::optional<uint32_t> listed_graph_;  ///< the graph `listed_` was read with
};

// --------------------------------------------------------------- session --

struct EmotePlayState {
    uint64_t serial = 0;                    ///< grows with every change
    bool busy = false;
    std::string status;                     ///< what it is doing while busy
    std::shared_ptr<const EmotePlay> play;  ///< the newest click's result; null before one
};

/// @brief Resolves clicks on a worker. Every call is made on the UI thread and returns at
/// once. A newer play(), stop() or release() drops what is still under way, and a click
/// whose body is at hand does not wait for a race body another click asked for.
///
/// Destroying it does not wait either: its threads own what they use, finish the read in
/// hand and end. The application waits for them a moment before it exits
/// (emote_wait_workers, shutdown_tail).
class EmotePlaySession {
public:
    struct Env {
        std::function<std::shared_ptr<EmoteSource>()> open;  ///< worker
        std::function<void(std::function<void()>)> post;     ///< runs the call on the UI thread
        std::function<void()> changed;                       ///< UI thread: the state changed
    };
    explicit EmotePlaySession(Env env);
    ~EmotePlaySession();
    EmotePlaySession(const EmotePlaySession&) = delete;
    EmotePlaySession& operator=(const EmotePlaySession&) = delete;

    const EmotePlayState& state() const;
    void play(const EmoteAsk& ask);
    /// Nothing plays any more; the bodies read so far stay at hand.
    void stop();
    /// stop(), and lets go of the archive and every body.
    void release();
    bool idle() const;
    void drain();  ///< waits until nothing is under way (tests)

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// Waits up to @p ms for every session's threads to end. False: one still runs, so the
/// process must not run its static destructors.
bool emote_wait_workers(int ms);

// ----------------------------------------------------------------- clock --

/// Where the playing is.
struct EmoteClock {
    int part = 0;    ///< index into EmotePlay::parts
    float time = 0;  ///< seconds into that part (EmotePart::play)
    bool playing = false;
};
/// @p clock after @p dt seconds: one part after the other, then from the top again when
/// @p loop, else it stops on the last frame.
EmoteClock emote_advance(const std::vector<EmotePart>& parts, EmoteClock clock, float dt, bool loop);
/// Where in its clip a part is @p time seconds in: a loop starts its clip over.
float emote_clip_time(const EmotePart& part, float time);
/// The marker's place, 0..1 of the variant's own bar.
float emote_bar_pos(const std::vector<EmotePart>& parts, const EmoteClock& clock);
/// Seconds since the first part began.
float emote_elapsed(const std::vector<EmotePart>& parts, const EmoteClock& clock);

/// Whether the 3D view may be on the screen. It is a window of its own that Slint cannot
/// draw over, so everything that takes its place on the page has to hide it.
struct EmoteViewFacts {
    bool has_entry = false;
    bool emote_page = false;  ///< the emote card is the viewer on show, on the Preview tab
    bool selected = false;    ///< an emote of the list is on show (the filter can hide it)
    bool overlay = false;     ///< a panel of the shell covers the page
    bool minimized = false;
    bool has_body = false;    ///< there is something to show
};
bool emote_view_shown(const EmoteViewFacts& f);
/// The page is gone (another entry, tab or viewer): stop and free, not only hide.
bool emote_view_left(const EmoteViewFacts& f);

} // namespace castlemist::ui::shell
