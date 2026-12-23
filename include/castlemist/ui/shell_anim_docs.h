/// @file
/// @brief The browser shell's animation document cards, below the Slint surface: the
///        anic file's sequences, the emote file and the bone scale files.
/// @ingroup ui
///
/// Three parts, as for the other Slint card viewers:
///   - AnimDocsSession reads the entry on its worker (extract/anim_docs.h) and
///     publishes an AnimDocsState on the UI thread.
///   - The row builders turn that state into what the cards draw. Pure, tested
///     headless (tests/test_ui_shell_anim_docs.cpp).
///   - anim_doc_kind() / anim_doc_entry() reach the classic preview pane for the
///     entry on show. The anic file has two faces: these sequence cards (the
///     default) and the animation viewer's graph with its 3D view (shell_anim.h);
///     set_anim_sequences_3d() says which one the registry picks.

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/extract/anim_docs.h"

namespace castlemist::ui::shell {

// ------------------------------------------------------------- sequences --

/// One line of the sequence list.
struct SeqListRow {
    int sequence = -1;  ///< index into AnimSequencesDoc::sequences
    std::string name;   ///< the sequence id as a template ("summon", "_gmrun____f" shown with '?')
    int variants = 0;
};
/// The sequences whose name, or the name of one of whose variants, contains
/// @p filter (case ignored), in file order.
std::vector<SeqListRow> seq_list_rows(const castlemist::extract::AnimSequencesDoc& doc, const std::string& filter);
/// "1,854 of 1,854 sequences · 8,864 variants" (the variants of the rows shown).
std::string seq_list_summary(const castlemist::extract::AnimSequencesDoc& doc, const std::vector<SeqListRow>& rows);

/// A part of a variant's time bar: one step.
struct SeqSegment {
    float start = 0, span = 0;  ///< 0..1 of the bar
    std::string label;          ///< "1.00 s ×0.5": its stored duration, and its speed when not 1
    bool move = false;          ///< a move step (else an action)
};
/// A trigger on the time bar.
struct SeqMarker {
    float pos = 0;              ///< 0..1 of the bar
    int kind = 0;               ///< the stored trigger number
    bool outside = false;       ///< its time lies past the steps' end (drawn at the end)
};
/// One line of the step table.
struct SeqStepRow {
    std::string index;      ///< "1"
    std::string step;       ///< "Action", "Move", "Action + move"
    std::string type;       ///< the stored type byte
    std::string duration;   ///< "1.00 s"
    std::string speed;      ///< "0.5"
    std::string velocity;   ///< "3, -1" for a move, else ""
    std::string flags;      ///< the stored flags, "" when 0
};
/// A trigger as a chip: "kind 3 @ 3.25 s".
struct SeqChip {
    std::string text;
    int kind = 0;
    std::string tip;        ///< the stored time and flags
};
/// One variant of a sequence, as its card draws it.
struct SeqCard {
    int variant = -1;
    std::string name;        ///< the variant token's name, "(default)" for 0
    std::string facts;       ///< "6.08 s · blend 0.25 s in / 0.25 s out"
    std::string flags;       ///< "flags 4" when not 0 (UNPROVEN), else ""
    std::string charge;      ///< "Charge stages: 0.80 s to level 3", "" when none
    float seconds = 0;       ///< the steps' total
    std::vector<SeqSegment> segments;
    std::vector<SeqMarker> markers;
    std::vector<SeqStepRow> steps;
    std::vector<SeqChip> chips;
};
std::vector<SeqCard> seq_cards(const castlemist::model::AnimSequence& sequence);
/// A sequence id as a template: its letters, '?' for an empty slot (as the graph shows it).
std::string seq_name(uint64_t sequence);
/// A token as the engine prints it ("hkryptis", "ugesit04"); its hex when it holds no letters.
std::string anim_token_name(uint64_t token);

// ---------------------------------------------------------------- emotes --

struct EmoteListRow {
    int emote = -1;      ///< index into EmotesDoc::emotes
    std::string name;    ///< the emote token's name, without the part digits ("shake")
    int variants = 0;    ///< its timings
};
std::vector<EmoteListRow> emote_list_rows(const castlemist::extract::EmotesDoc& doc, const std::string& filter);

/// One timing of an emote: one model it has its own timing for.
struct EmoteVariantRow {
    uint32_t file = 0;         ///< the model (fileId)
    std::string file_label;    ///< "1760015"
    std::string kind;          ///< what the catalogue files the model as ("Skeletons"), "" when unknown
    float intro = 0, loop = 0, outro = 0;  ///< 0..1 of the widest timing of the emote
    std::string total;         ///< "6.33 s"
    std::string parts;         ///< "intro 1.20 s · loop 3.00 s · outro 2.13 s" (or "one-shot")
    std::string blend;         ///< "0.25 / 0.25 s"
    std::string start;         ///< "0 ms" as stored
    bool one_shot = false;     ///< no loop
};
/// @p kind_of_file names a model's catalogue kind (empty function = none).
std::vector<EmoteVariantRow> emote_variant_rows(const castlemist::model::EmoteAnimation& emote,
                                                const std::function<std::string(uint32_t fileId)>& kind_of_file);
/// The clips the emote's parts would play, for the parts that last: a part (intro,
/// loop, outro) is named only when some timing gives it a duration. The names come
/// from the token, not from a model, so they are candidates:
/// "Candidate clips (not matched to a model): intro shake04". "" when no part lasts.
std::string emote_clip_line(const castlemist::model::EmoteAnimation& emote);

// ----------------------------------------------------------- bone scales --

enum class BoneRowKind { Region, Bone, MorphHeading, Morph };
struct BoneScaleRow {
    BoneRowKind kind = BoneRowKind::Bone;
    std::string name;
    std::string value;      ///< a region's or morph's value, a bone's flags
    std::string range;      ///< a bone's "min … max"
    std::string rotate, scale, translate;
};
std::vector<BoneScaleRow> bone_scale_rows(const castlemist::extract::BoneScaleDoc& doc);
/// "Version 20 · 2 body regions · 4 bones · no morph weights"
std::string bone_scale_summary(const castlemist::extract::BoneScaleDoc& doc);

// --------------------------------------------------------------- session --

struct AnimDocsState {
    int kind = 0;           ///< anim_doc_kind of the open entry: 0 none, 1 sequences, 2 emotes, 3 bone scales
    uint64_t serial = 0;    ///< grows with every change
    uint32_t base = 0;
    uint64_t doc = 0;       ///< the caller's document generation it was opened for
    bool loading = false;
    std::string error;      ///< why the document did not read
    /// The struct template the document was read with (null for bone scales, which
    /// need none, and while loading).
    std::shared_ptr<const nlohmann::json> tpl;
    std::shared_ptr<const castlemist::extract::AnimSequencesDoc> sequences;
    std::shared_ptr<const castlemist::extract::EmotesDoc> emotes;
    std::shared_ptr<const castlemist::extract::BoneScaleDoc> bones;
};

/// @brief Reads the animation documents, one worker thread behind the UI.
///
/// Every call is made on the UI thread and returns at once; the result arrives
/// through `post` (the UI thread's queue) and `changed` is called after it. A newer
/// open() or close() drops what the worker still owes the old entry.
class AnimDocsSession {
public:
    struct Env {
        std::function<void(std::function<void()>)> post;             ///< runs the call on the UI thread
        std::function<std::shared_ptr<const nlohmann::json>()> tpl;  ///< the struct template (worker)
        std::function<void()> changed;                               ///< UI thread: the state changed
    };
    explicit AnimDocsSession(Env env);
    ~AnimDocsSession();
    AnimDocsSession(const AnimDocsSession&) = delete;
    AnimDocsSession& operator=(const AnimDocsSession&) = delete;

    const AnimDocsState& state() const;
    /// @p doc: the caller's generation for this document (a new one per applied
    /// file: loose files all have base 0). Each read takes the template of that
    /// moment from Env::tpl.
    void open(int kind, uint32_t base, std::shared_ptr<const std::vector<uint8_t>> bytes, uint64_t doc = 0);
    void close();
    /// Waits until the worker has nothing left to do (tests). Results it posted may
    /// still be on their way to the UI thread.
    void drain();
    bool idle() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

/// The session's reading side: `tpl` is the application's struct template; `post`
/// and `changed` are the caller's.
AnimDocsSession::Env anim_docs_session_env();

// ---------------------------------------------------------------- bridge --

/// What the classic pane holds for these cards: 1 the anic file (with a seqn chunk)
/// while its sequence cards are the face chosen, 2 the emote file, 3 a bone scale
/// file; 0 none of them.
int anim_doc_kind();
struct AnimDocEntry {
    int kind = 0;
    uint32_t base = 0;
    std::shared_ptr<const std::vector<uint8_t>> bytes;  ///< a copy of the decompressed entry
    std::shared_ptr<const nlohmann::json> tpl;          ///< the struct template loaded now (may be null)
    std::string dat_path;                               ///< the archive open now, where an emote's models are
};
AnimDocEntry anim_doc_entry();
/// True when @p s already holds (or is reading) @p e for document generation @p doc,
/// read with the template @p e names (when it names one; bone scales need none):
/// then it need not be read again. False after a failed read.
bool anim_doc_is_open(const AnimDocsState& s, const AnimDocEntry& e, uint64_t doc);
/// The anic file's face: false the sequence cards (the default), true the animation
/// viewer's graph and 3D view. The shell sets it back to false when another entry opens.
void set_anim_sequences_3d(bool on);
bool anim_sequences_3d();

} // namespace castlemist::ui::shell
