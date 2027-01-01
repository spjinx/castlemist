/// @file
/// @brief The browser shell's cinematic viewer, below the Slint surface: the rows its
///        timeline, dialogue and resource lists show, the strips the timeline draws,
///        the session that reads a CINP on a worker, and the bridge to the classic pane.
/// @ingroup ui
///
/// Three parts, in the order a selection passes through them:
///   - CinematicSession takes the entry's bytes, reads them on its worker
///     (extract/cinematic_view.h) and publishes a CinematicState on the UI thread: the
///     scene, then what the archive says of its files and voices. A voice is read from
///     its bank and decoded on the worker; only starting the device happens on the UI
///     thread.
///   - The row builders and the strip painter turn that state into what the lists
///     draw. Pure, tested headless (tests/test_ui_shell_cinematic.cpp).
///   - cinematic_doc_entry() says what the classic pane holds; the entry's own bytes
///     stay current there for Structure, Hex, Raw and the raw exports, and the classic
///     movie player keeps a cinematic's movie (the "Movie" header action).

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "castlemist/extract/cinematic_view.h"
#include "castlemist/media/audio_player.h"
#include "castlemist/render/world_view.h"

namespace castlemist::ui::shell {

// ---------------------------------------------------------------- labels --

/// "58.7 s", "0.25 s", "1:02.5" from a minute on.
std::string cine_seconds_label(float seconds);
/// "sequencea (58.7 s) · start"; "sequence 2 (3.0 s)" for a nameless one.
std::string cine_sequence_label(const castlemist::extract::CinematicView& view, int sequence);
/// "58.69 s · 284 track groups · scene version 35".
std::string cine_sequence_summary(const castlemist::extract::CinematicView& view, int sequence);
/// A token64 name, or "#<hex>" when it does not print as one ("" for 0).
std::string cine_name(uint64_t token);
/// The group kind's label, "unknown (17)" when Castlemist has none.
std::string cine_kind_label(const castlemist::extract::CinematicGroupView& group);
/// The colour index of a group kind (cinematic.slint CineView.kind-color).
int cine_kind_tone(castlemist::extract::CinematicGroupKind kind);

// ------------------------------------------------------------- timeline --

/// The span of time the timeline covers for a sequence: from the earliest key (or 0)
/// to the later of its length and its last key.
struct CineSpan {
    float from = 0.0f, to = 1.0f;
};
CineSpan cine_sequence_span(const castlemist::extract::CinematicView& view, int sequence);

/// One tick of the time ruler.
struct CineTick {
    float time = 0.0f;
    float x = 0.0f;          ///< 0..1 across the visible window
    std::string label;       ///< "10s"; "" for a minor tick
};
/// Ticks for the window [@p from, @p to] drawn @p widthPx wide: a step of 1, 2 or 5
/// times a power of ten that leaves at least ~56 px between labels.
std::vector<CineTick> cine_ruler(float from, float to, float widthPx);

/// One row of the timeline: a track group.
struct CineGroupRow {
    int group = -1;          ///< index in the sequence's trackGroup; -1 the scene-level group
    std::string kind;        ///< "text"
    int tone = 0;
    std::string name;        ///< "texte"
    size_t tracks = 0, curves = 0, flags = 0, triggers = 0;
    bool unknown = false;    ///< the kind byte has no label
    std::string tip;         ///< "12 tracks · 40 curve keys · 3 flag keys · 2 triggers"
};
/// The groups of @p sequence (and the scene-level group last), filtered by @p filter
/// (name or kind contains, case ignored).
std::vector<CineGroupRow> cine_group_rows(const castlemist::extract::CinematicView& view, int sequence,
                                          const std::string& filter);

/// The group a row names: the sequence's, or the scene-level one; null when out of range.
const castlemist::extract::CinematicGroupView* cine_group(const castlemist::extract::CinematicView& view, int sequence,
                                                          int group);

/// The colours the painter uses, 0xAARRGGBB.
struct CinePalette {
    uint32_t baseline = 0xFF2C313D;
    uint32_t curve = 0xFF6EA8FE;
    uint32_t flag = 0xFF6CC57F;
    uint32_t trigger = 0xFFF08A4B;
    uint32_t line = 0xFF9AA1B2;
    uint32_t window = 0x146EA8FE;   ///< a sequence's length, behind the keys
};

/// A strip of pixels, RGBA8 with straight alpha, rows top to bottom.
struct CineStrip {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba;
    uint32_t at(int x, int y) const;   ///< 0xAARRGGBB, for tests
};

/// One group's keys across [@p from, @p to]: curve keys as dots, flag keys as bars,
/// triggers as diamonds, over a hairline; the sequence's own length shaded.
CineStrip cine_paint_group(const castlemist::extract::CinematicGroupView& group, float from, float to, float length,
                           int width, int height, const CinePalette& palette);
/// One track's curve: the curve keys joined as the client joins them
/// (extract::cinematic_curve_at), the flag keys as a step line,
/// the triggers as diamonds along the bottom, all across [@p from, @p to].
CineStrip cine_paint_track(const castlemist::extract::CinematicTrackView& track, float from, float to, int width,
                           int height, const CinePalette& palette);

/// One line of the panel a clicked group opens: a track.
struct CineTrackRow {
    int track = -1;
    std::string name;        ///< the track's qword as a name, or its hex
    std::string type;        ///< "type 7"
    std::string channel;     ///< inferred role and confidence
    std::string counts;      ///< "2 curve · 3 flag · 1 trigger"
    std::string range;       ///< "value 0 – 3"; "" without curve keys
    std::vector<std::string> triggers;  ///< "1.50 s  hello · normal", the first few
    size_t more_triggers = 0;           ///< left out of `triggers`
};
std::vector<CineTrackRow> cine_track_rows(const castlemist::extract::CinematicGroupView& group,
                                           int version, bool hide_empty);

/// One raw property, file reference, key or synchronized light sample. Each
/// event gets its own row so no payload depends on the plot's short preview.
struct CineRecordRow {
    std::string title, fields, values;
    uint32_t swatch = 0;  ///< opaque ARGB for a light sample, transparent otherwise
};
std::vector<CineRecordRow> cine_record_rows(const castlemist::extract::CinematicGroupView& group);
std::vector<CineRecordRow> cine_light_swatches(const castlemist::extract::CinematicGroupView& group);
/// "texte · text · 12 tracks · flags 0x1 · 2 properties".
std::string cine_group_detail(const castlemist::extract::CinematicGroupView& group);

// ------------------------------------------------------------- dialogue --

struct CineLineRow {
    int line = -1;              ///< index into cinematic_dialogue()
    std::string time;           ///< "1.50 s"
    std::string shown;          ///< "shown 2.00 – 5.00 s"; ""
    std::string style;          ///< the subtitle style, token2 as a name ("banner sub"); ""
    std::string text;           ///< the inline text, else the resolved voice line, else a note
    bool text_known = false;    ///< `text` is the line itself
    /// Who says it, when the line's own text names them ("Zojja: ..."): the scene's
    /// text first, else the voice record's (extract::cinematic_speaker). `text` is then
    /// the line without the name. "" when neither names one.
    std::string speaker;
    std::string voice;          ///< "voice 4567"; ""
    uint32_t voiceId = 0;
    bool playable = false;      ///< a voice the session can look for
    std::string sequence;       ///< the sequence's name
};
/// The lines of @p sequence (-1 every sequence), with @p voiceText giving the resolved
/// line of a voice id (null or "" = not known).
std::vector<CineLineRow> cine_line_rows(const castlemist::extract::CinematicView& view,
                                        const std::vector<castlemist::extract::CinematicLine>& lines, int sequence,
                                        const std::function<std::string(uint32_t voiceId)>& voiceText);
/// "30 lines · 12 name their speaker · 34 text resources · 4 no trigger loads".
/// @p named is how many of the lines have a speaker.
std::string cine_dialogue_summary(const castlemist::extract::CinematicView& view, size_t lines, size_t unplaced,
                                  size_t named = 0);

// ------------------------------------------------------------- resources --

struct CineResourceRow {
    uint32_t fileId = 0;
    std::string file;           ///< "file 123456"
    std::string kind;           ///< "model", "image", ...; "…" while unknown; "not in this archive"
    std::string name;           ///< the archive's name for it, if any
    std::string via;            ///< "file name skybox", "property of model group modela", "environment map of intro"
    std::string uses;           ///< "named 3 times"; ""
    bool link = false;          ///< the archive has it: clicking opens it
};
/// One row per resource; @p kindOf gives what the archive says of a file ("" = not
/// looked up yet, "-" = not in the archive) and @p nameOf an archive name (may be null).
std::vector<CineResourceRow> cine_resource_rows(const castlemist::extract::CinematicView& view,
                                                const std::vector<castlemist::extract::CinematicResource>& resources,
                                                const std::function<std::string(uint32_t)>& kindOf,
                                                const std::function<std::string(uint32_t)>& nameOf);
/// The kinds as chips: "model 12", "image 30", "sound 4" (most first).
std::vector<std::pair<std::string, size_t>> cine_resource_kinds(const std::vector<CineResourceRow>& rows);

// --------------------------------------------------------------- session --

/// How the session reads the archive. Opened and used on the session's worker only.
struct CineSource {
    virtual ~CineSource() = default;
    /// Kinds of files and lines of voices (extract::cinematic_lookup).
    virtual castlemist::extract::CinematicLookup lookup(const std::vector<uint32_t>& voiceIds,
                                                        const std::vector<uint32_t>& fileIds) = 0;
    /// The encoded audio of voice @p voiceId: its bank found through the bank index,
    /// the slot whose voice it is. Empty with @p why when it cannot be had.
    virtual std::vector<uint8_t> voice_audio(uint32_t voiceId, std::string& codec, std::string& why) = 0;
};
/// The archive at @p datPath; @p bankIndexBase the base id of the voice bank index (ABIX)
/// the index lists (0 = none: voices do not play).
std::unique_ptr<CineSource> cine_dat_source(const std::string& datPath, uint32_t bankIndexBase);

struct CinePlayback {
    uint64_t serial = 0;
    bool loading = false;
    bool ready = false;
    uint32_t voiceId = 0;
    std::string label;
    std::string error;
    std::string codec;
    double seconds = 0.0;
};

/// What the viewer shows. Read on the UI thread; `serial` grows with every change.
struct CinematicState {
    uint64_t serial = 0;
    uint32_t base = 0;
    bool open = false;
    bool loading = false;
    std::string error;
    std::shared_ptr<const castlemist::extract::CinematicView> view;
    std::vector<castlemist::extract::CinematicLine> lines;
    std::vector<int> unplaced;
    std::vector<castlemist::extract::CinematicResource> resources;
    bool lookup_done = false;
    uint64_t lookup_serial = 0;
    std::string lookup_error;
    std::vector<std::string> kinds;                       ///< per resource
    std::vector<castlemist::extract::CinematicVoiceText> voices;  ///< per distinct voice id, ascending
    CinePlayback playback;
};

struct CinePlayer {
    std::function<bool(castlemist::snd::Pcm&&)> start;
    std::function<void()> stop;
    std::function<bool()> playing;
    std::function<double()> position;
    std::function<double()> duration;
    /// The player's playback generation (snd::playback_generation), read when a voice
    /// is asked for: a decode that comes back under another is not started. Unset, no
    /// check.
    std::function<uint64_t()> generation;
};

/// @brief Reads the scene the viewer shows, one worker thread behind the UI.
///
/// Every call is made on the UI thread and returns at once; results arrive through
/// `post` and `changed` is called after each. A newer open() or close() drops what
/// the worker still owes the old entry.
class CinematicSession {
public:
    struct Env {
        std::function<std::unique_ptr<CineSource>()> open;      ///< called on the worker
        std::function<void(std::function<void()>)> post;
        std::function<void()> changed;
        std::function<bool(const uint8_t*, size_t, castlemist::snd::Pcm&)> decode;
        CinePlayer player;
    };
    explicit CinematicSession(Env env);
    ~CinematicSession();
    CinematicSession(const CinematicSession&) = delete;
    CinematicSession& operator=(const CinematicSession&) = delete;

    const CinematicState& state() const;
    void open(uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes);
    void close();
    /// Plays voice @p voiceId: read and decoded on the worker.
    void play_voice(uint32_t voiceId, const std::string& label);
    void stop();
    bool playing() const;
    void set_muted(bool muted);
    void drain();
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// The session's surroundings for the archive at @p datPath: `open`, `decode` and
/// `player` filled (the application's player), `post` and `changed` the caller's.
CinematicSession::Env cinematic_session_env(const std::string& datPath, uint32_t bankIndexBase);

// ---------------------------------------------------------------- bridge --

/// Whether the classic pane holds a cinematic the timeline viewer shows: a CINP with
/// a CSCN chunk, unless the movie was asked for (set_cinematic_movie).
bool cinematic_doc();
/// The cinematic on show references a movie the classic player can play.
bool cinematic_has_movie();
/// The "Movie" / "Timeline" header actions: show the classic movie player instead of
/// the timeline for cinematics with a movie. Remembered: the next cinematic, and the
/// next run, open the same way (cinematic_movie_store()).
void set_cinematic_movie(bool movie);
bool cinematic_movie();

/// Where the Movie choice is kept between runs. The application's own is the per-user
/// preference "ShellCinematicMovie" (HKCU\Software\castlemist, as the other view
/// choices); it reads nothing and writes nothing while no application is running.
struct CineMovieStore {
    std::function<bool()> read;        ///< the saved choice; false when none is saved
    std::function<void(bool)> write;
};
/// Replaces the store and forgets the choice read so far, so the next
/// cinematic_movie() reads @p store. An empty store keeps the choice in memory only
/// (the tours use that, and the tests their own). Returns the store it replaced.
CineMovieStore set_cinematic_movie_store(CineMovieStore store);
/// The application's store, as described above.
CineMovieStore cinematic_movie_registry_store();
/// The look of the 3D tab, remembered between runs on its own: the Map window keeps none.
castlemist::render::WorldShading cinematic_look();
void set_cinematic_look(castlemist::render::WorldShading look);
/// The look saved or picked as number @p n; Materials for a number that names none.
castlemist::render::WorldShading cinematic_look_from(int n);
/// Where it is kept, as CineMovieStore. The application's own is "ShellCinematicLook".
struct CineLookStore {
    std::function<int()> read;         ///< the saved number; -1 when none is saved
    std::function<void(int)> write;
};
/// As set_cinematic_movie_store().
CineLookStore set_cinematic_look_store(CineLookStore store);
CineLookStore cinematic_look_registry_store();
/// Pauses the classic player's movie if it plays (the timeline is shown over it).
void cinematic_pause_movie();
/// What the scene's music does beside the film now ("3.2 s into a piece of 184 s, volume 0.71"), or "none".
std::string film_music_text();

struct CinematicDocEntry {
    bool ok = false;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    std::string dat_path;
    uint32_t bank_index_base = 0;   ///< the index's voice bank index (ABIX); 0 = none
};
CinematicDocEntry cinematic_doc_entry();

} // namespace castlemist::ui::shell
