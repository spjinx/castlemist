/// @file
/// @brief A character's GW2 locomotion state machine, resolved to clips:
///        the plan a Unity Animator Controller is built from.
/// @ingroup ripper
///
/// GW2 drives a character with an animation machine (`anic` file, `mach`
/// chunk; docs/research/gw2-anim-blend-trees.md): named states that play a
/// clip, transitions that may play a transition clip on the way, crossfade
/// times on both, and SetRotation on diagonal states (the straight clip,
/// turned). Clip ids are name templates whose empty slots the client fills;
/// the first is the stance (`u` unarmed, weapon letters otherwise).
///
/// plan_animator() resolves one machine against one model's clips for one
/// stance and keeps the states a caller asks for. Nothing here knows about
/// Unity or VRChat; animator_json() writes the plan for the editor script.

#pragma once

#include "castlemist/extract/model_types.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/native/gw2model.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace castlemist::ripper {

/// One machine state, resolved.
struct AnimatorState {
    std::string name;      ///< GW2's state name ("Ground Run Forward Left")
    int clip = -1;         ///< index into the clip tokens given to plan_animator; -1 = none found
    uint64_t sequence = 0; ///< the template it came from (0 = the state plays nothing)
    float blendIn = 0;     ///< PlayAnimation.blendInTime (s): crossfade into this state's clip
    uint32_t flags = 0;    ///< PlayAnimation.flags, as stored
    float yawDegrees = 0;  ///< SetRotation about GW2's up axis (+Z); 0 = none
};

/// One machine transition, resolved.
struct AnimatorTransition {
    std::string from, to;
    std::string event;   ///< the transition's name ("Land", "Land Hard"); "" = the client's choice
    int clip = -1;       ///< transition clip played on the way; -1 = none
    uint64_t sequence = 0;
    float blendIn = -1;  ///< from the transition's action; -1 = it has none (use the target's)
    float blendOut = -1; ///< -1 = the stored "default"
    uint32_t flags = 0;  ///< the last PlayAnimation / SetAnimationOptions action's, as stored
    uint32_t playFlags = 0;  ///< the PlayAnimation action's own flags (the one that plays `clip`)
};

struct AnimatorPlan {
    char stance = 'u';
    std::vector<AnimatorState> states;
    std::vector<AnimatorTransition> transitions;  ///< only between kept states
    std::vector<int> clips;                       ///< every clip index used, sorted, unique
    std::vector<std::string> missing;             ///< templates no clip matched (decoded)
    /// Clips outside the machine the stance also has, by role ("draw", "stow"); -1 = none.
    std::vector<std::pair<std::string, int>> extras;
};

/// The template with its empty first slot filled by `stance` (a-z).
/// Templates that already name a stance come back unchanged.
uint64_t fill_stance(uint64_t sequence, char stance);

/// True when `token` has every letter `sequence` names (empty slots match
/// anything; the variant nibble 60-63 is ignored).
bool sequence_matches(uint64_t sequence, uint64_t token);

/// The clip a template plays for `stance`: an exact stance match first, then
/// the unarmed one (`u`), then any. Within each: variant 0, then the part the
/// state wants (8, the loop, for a looping state; 4, the intro, otherwise),
/// then the rest. -1 when nothing matches.
int find_clip(uint64_t sequence, const std::vector<uint64_t>& tokens, char stance, bool loops = true);

/// One use the animation machine (or the emote table) makes of a clip: the
/// research export's stance and loop metadata come from these, never from the
/// clip's name.
struct AnimatorClipUse {
    uint64_t token = 0;        ///< the clip's token64
    char stance = 0;           ///< the plan's stance letter; 0 = not stance-bound (emotes)
    /// The clip carries the stance the machine asks for (sequence_matches on the template
    /// filled with `stance`), not one of find_clip's fallbacks (unarmed, then any).
    bool exactStance = false;
    std::string role;          ///< "state", "transition", "draw", "stow", "emote intro|loop|outro"
    std::string name;          ///< the state, "<from> -> <to>", or the emote's label
    int loop = -1;             ///< 1 loops, 0 plays once, -1 unknown (nothing says)
    std::string loopSource;    ///< what `loop` rests on; "" when unknown
    std::string loopReason;    ///< why `loop` is unknown, when this use knows; "" otherwise
};

/// What the plan's states, transitions and stance extras (draw, stow) do with
/// each clip: `tokens` are the ones given to plan_animator. A state or
/// transition's loop comes from the flags of the PlayAnimation action that
/// plays the clip (AnimatorTransition::playFlags; 0x10 = plays once:
/// inferred from the data, docs/research/gw2-anim-blend-trees.md); draw and
/// stow have none. Clips with no index (-1) are skipped.
/// A transition's clip is resolved again here with that same flag
/// (find_clip(sequence, tokens, stance, loops)), as a state's is, so the use
/// names the variant its loop label describes. AnimatorTransition::clip keeps
/// plan_animator's one-shot choice: the ordinary exports select by it, and the
/// embedded plan (animator_json) names it, so when the two differ that clip
/// gets a use of its own too, loop unknown with the reason.
std::vector<AnimatorClipUse> animator_clip_uses(const AnimatorPlan& plan, const std::vector<uint64_t>& tokens);

/// The clips animator_clip_uses names that `plan` does not select (R6 BR4): a transition's
/// flag-preferred variant when it differs from plan_animator's one-shot choice and no state or
/// extra already selects it (e.g. no variant 0: the loop 8 where the plan plays the intro 4).
/// Sorted, unique. The research export adds these so the clip its metadata describes is present.
std::vector<int> research_extra_clips(const AnimatorPlan& plan, const std::vector<uint64_t>& tokens);

/// Resolves `machine` against clips `tokens`, keeping the states `keep`
/// accepts (all when empty).
AnimatorPlan plan_animator(const model::AnimMachine& machine, const std::vector<uint64_t>& tokens, char stance,
                           const std::function<bool(const std::string&)>& keep = {});

/// The locomotion states: ground idle, alert (a weapon stance's ready idle),
/// fidget, walk, run, sprint, turn; air jump (and its prepare) and fall; water
/// idle, fidget, float, sink, swim and surface swim. No mounts, gliding,
/// limping, evades, hits or deaths.
bool is_locomotion_state(const std::string& name);

/// Every state a character on foot has: the locomotion above plus evades,
/// slides, gliding, hits, knockbacks and knockdowns with their recoveries,
/// stuns, downed, deaths, kneel, pickups, limping. Only mounts are left out.
bool is_character_state(const std::string& name);

/// A clip name safe for glTF/FBX/Unity ("ugmrun    f " -> "ugmrun_f"):
/// runs of spaces become one '_', ends trimmed.
std::string clean_clip_name(const std::string& granny_name);

/// Keeps only the clips listed (by token64), renamed. Every parallel clip
/// vector of `model` (bank, tokens, speeds, vis, consts, uvs) follows.
void select_clips(ModelPreview& model, const std::vector<std::pair<uint64_t, std::string>>& keep);

/// Which animation clips a plain model export keeps. A big creature rig
/// carries hundreds of clips, and Blender bakes each one into the .fbx.
enum class ClipChoice {
    Auto,    ///< all when the model has at most kManyClips, else Basic
    None,    ///< no clips
    Basic,   ///< basic_clips: idle, walk, run, jump, swim and the like
    Picked,  ///< the names in ClipPick::names
    All,
};

/// Past this many clips a model export keeps only the basic ones unless told otherwise.
/// Measured with Blender 4.5 (human rig 16010): about half a second, 1.3 MB of .fbx and
/// 6 MB of .blend per clip, so 60 clips stay under a minute and about 80 MB of .fbx.
inline constexpr size_t kManyClips = 60;

/// Past this many clips a model export writes no .blend unless asked (about 900 MB). Higher
/// than kManyClips: the basic clips of a player rig alone can be 80.
inline constexpr size_t kBlendClips = 150;
inline constexpr size_t kBlendMbPerClip = 6;

struct ClipPick {
    ClipChoice choice = ClipChoice::Auto;
    /// For Picked: clean clip names (clean_clip_name) or their beginnings, any case.
    std::vector<std::string> names;
};

struct ClipPickResult {
    ClipChoice used = ClipChoice::All;  ///< what Auto turned into; otherwise the choice
    size_t total = 0, kept = 0;
    std::vector<char> keep;             ///< per clip of the model: 1 = kept
    std::vector<std::string> unmatched; ///< Picked: names no clip starts with
    /// One plain line when clips were left out or a big set was kept
    /// ("Exported 49 of 648 animations (idle, walk, run and the like)."); empty when the
    /// model keeps its few clips. How to get the rest is the caller's to say.
    std::string note;
};

/// The basic clips of a model, by their names (docs/research/gw2-anim-blend-trees.md:
/// stance, medium, kind). One entry per name: 1 = basic.
///  - Unarmed movement (`u`, then `g` ground, `a` air or `w` water, then `m`): "ugmidle",
///    "ugmrun    f ", "uamjump", "uwmswim   f ".
///  - No unarmed idle, or no unarmed walk or run (creatures, mounts): all movement of the
///    stance that has them ("wgm...", "rgm...", a mount's "umm..."). Failing an idle, its
///    "alert"; failing a walk or run, its "swim".
///  - The mounted idle, walk, run and sprint ("ummidle", "ummrun    f ") always.
std::vector<char> basic_clips(const std::vector<std::string>& names);

/// Which of idle, walk, run (else sprint, swim) the clips marked in `keep` really hold:
/// "idle, walk, run"; empty when none.
std::string clip_words(const ModelPreview& model, const std::vector<char>& keep);

/// "auto", "none", "basic", "all", or clip names split by commas (Picked).
/// False when the text is empty or holds no name.
bool parse_clip_pick(const std::string& text, ClipPick& out);

/// What `pick` keeps of the model's clips. Changes nothing.
ClipPickResult plan_clip_pick(const ModelPreview& model, const ClipPick& pick);

/// The question before a big export: "Export all 648 animations? ... No exports only the 49
/// basic ones (idle, walk, run and the like)." Right for a Yes / No box.
std::string clip_question(const ModelPreview& model);

/// Picked names that match no clip at all: a plain error with some of the model's own names.
/// Empty when the plan is fine.
std::string clip_pick_error(const ModelPreview& model, const ClipPickResult& plan);

/// Keeps the clips `keep` marks (one entry per clip; missing = dropped). Every parallel
/// clip vector of `model` follows; clip names and order stay as they are.
void keep_clips(ModelPreview& model, const std::vector<char>& keep);

/// The plan for the editor script: states with their clip's export name,
/// duration and authored ground speed (metres per second when `metres`),
/// transitions, and the stance.
nlohmann::json animator_json(const AnimatorPlan& plan, const std::vector<std::string>& clipNames,
                             const std::vector<float>& durations, const std::vector<float>& moveSpeeds,
                             bool metres);

/// The player emote a clip is ("ugesit04" -> "Sit", "thumbsup" -> "Thumbs Up"),
/// or "" when the emote table's clip is not one (NPC gestures, skill clips,
/// gathering, mounted variants).
std::string emote_label(const std::string& clip_name);

/// An emote table row resolved against a rig's clip tokens
/// (resolve_emote_parts). `intro` / `loop` / `outro` are the exact variant
/// 4 / 8 / 12 clips of the parts the row times (> 0 ms), else -1. When the
/// row times neither an intro nor a loop that exists, `fallback` is the clip
/// whose token is the table's own (any variant), else -1: what the ordinary
/// animator JSON plays as the intro. `fallbackRole` is "intro" only when the
/// timing and the token back that one role: the token's variant is 0 (the
/// plain clip) and the row times an intro and neither a loop nor an outro
/// (Timing: loop 0 = a one-shot). Otherwise it is "" with `fallbackReason`:
/// the clip's playback is unknown. A fallback that is already an exact part
/// (an outro token) is that part only: `fallbackDuplicate`.
struct EmoteParts {
    int intro = -1, loop = -1, outro = -1;
    int fallback = -1;
    std::string fallbackRole;
    std::string fallbackReason;
    bool fallbackDuplicate = false;
};

/// See EmoteParts. `intro_ms` / `loop_ms` / `outro_ms` are the row's timing
/// for this rig (model::EmoteAnimation::Timing).
EmoteParts resolve_emote_parts(uint64_t token, uint32_t intro_ms, uint32_t loop_ms, uint32_t outro_ms,
                               const std::vector<uint64_t>& tokens);

/// The uses an emote's parts make of their clips (role "emote intro|loop|outro",
/// name `label`): an exact timed part loops when it is the loop part and plays
/// once otherwise (the emote table's own parts). A fallback with a backed
/// role is "emote intro" playing once, its source naming the inference; any
/// other is "emote fallback" with loop unknown and EmoteParts::fallbackReason;
/// a duplicate fallback adds nothing.
std::vector<AnimatorClipUse> emote_clip_uses(const EmoteParts& parts, const std::string& label,
                                             const std::vector<uint64_t>& tokens);

/// A playable race's locomotion animator, from the dat.
struct CharacterAnimator {
    bool ok = false;
    std::string error;
    uint32_t skeletonFile = 0;  ///< the race's Composite skeleton file (its clips and machine binding)
    int machine = -1;           ///< index into the anic file's machines
    std::vector<AnimatorPlan> plans;  ///< one per stance asked for, in that order
    /// For AssemblyOptions::clip_select: every clip any plan uses, by token, under its export name.
    std::vector<std::pair<uint64_t, std::string>> clipSelect;
    /// clipSelect plus research_extra_clips of every plan (R6 BR4), named after every ordinary
    /// name so clipSelect and `json` are unchanged: what a research export selects.
    std::vector<std::pair<uint64_t, std::string>> researchClipSelect;
    /// Version 2: race / machine / skeleton / units, "stances" (one animator_json() each) and
    /// "emotes" (the race's emotes from the emoc file: clip, label, blend, intro/loop/outro).
    nlohmann::json json;
    /// Every use the plans (animator_clip_uses) and the emote table make of a clip, by token:
    /// what the research export resolves each clip's stance and loop from.
    std::vector<AnimatorClipUse> uses;
};

/// `race_key` is the Composite race name ("SylvariFemale"); `stances` the stance
/// letters to plan ("u" unarmed, "w" one-handed: axe, sword, mace..., "g"
/// greatsword, ...). Reads the anic file through the index DB (it must be open)
/// and the race's clips (streamed banks included, so this takes seconds).
/// `metres` scales ground speeds as the avatar is scaled. `extra_prefixes`: every clip of the race
/// whose (cleaned) name starts with one of them is exported too and listed under "extraClips" --
/// e.g. the mounted rider's "umm"/"uma"/"umr"/"umt" clips, which no character state plays.
CharacterAnimator plan_character_animator(Gw2Dat& dat, const std::string& race_key, const std::string& stances, bool metres,
                                          const std::vector<std::string>& extra_prefixes = {});

}  // namespace castlemist::ripper
