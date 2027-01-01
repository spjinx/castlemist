/// @file
/// @brief The research export (G2-T10): a combined character .glb plus the
///        `<stem>.research.json` sidecar tools/blender/castlemist_research.py
///        turns into an annotated .blend.
/// @ingroup ripper
///
/// Sidecar version 2 (R3 review):
///  - identity by glTF index: every joint row carries its glTF node, every clip
///    its glTF animation (or null), every map its glTF image, all as the writer
///    emitted them (CharacterGlb), with the names the .glb holds;
///  - bound to its .glb: `glb.sha256` and `glb.bytes` of the exact file;
///  - private by default: a research projection of the manifest
///    (research_manifest), only recognised and normalised CLI settings
///    (research_cli_record), no file names or paths unless
///    AssemblyOptions::research_identity;
///  - stance and loop resolved per clip from the animator plans and emote table
///    (research_clip_playback); a value nothing backs is null with its reason.

#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/assemble.h"

namespace castlemist::ripper {

/// The sidecar format version this code writes (castlemist_research.py accepts only it).
inline constexpr int kResearchSidecarVersion = 2;

/// SHA-256 of `n` bytes as 64 lower-case hex digits.
std::string sha256_hex(const uint8_t* data, size_t n);

/// The manifest as the research sidecar records it: race, gender, profession
/// and per piece its slot, status, skin (id, name, type, weight class, token),
/// item id, fileIds and dyes. `identity` adds the character's name, level and
/// equipment tab and each piece's item name; without it they are left out.
/// A profession that is not a known GW2 profession name (is_gw2_profession) is recorded as
/// null with "professionReason" (R6 BR5): the manifest's field is free text.
nlohmann::json research_manifest(const character::CharacterManifest& manifest, bool identity);

/// One of the nine GW2 profession names as the API spells them ("Guardian", ..., "Revenant").
bool is_gw2_profession(const std::string& name);

/// The `character-assemble` arguments (key without "--" -> value as given,
/// UTF-8) as the sidecar records them: only the flags the command knows, each
/// normalised to its type (bare flags true, numbers as numbers, --stance as its
/// letters). Unknown flags are dropped. The file arguments (--manifest, --dat,
/// --out, --index, --cmap) are recorded only with `identity`, and then as their
/// base name: never a path.
/// Free text is projected the same way with or without `identity` (a path can
/// be typed anywhere): --sliders keeps only known slider names (face::known_slider_name)
/// ("slidersWithheld" counts the rest), and --clips is "all" / "locomotion" or
/// {"prefixes": <count>} (the sidecar lists the clips they selected).
nlohmann::json research_cli_record(const std::map<std::string, std::string>& args, bool identity);

/// The applied look as the sidecar records it (`saved`: it came from the look
/// store): every setting, with `sliders` holding only known slider name
/// entries ("slidersWithheld" counts the others, which no morph reads).
nlohmann::json research_look_record(const character::CharacterLook& look, bool saved);

/// A clip's stance and loop, resolved from `uses` (every use of every clip;
/// only those with `token` count):
///  - "stance": the letters of the plans whose machine asks for exactly this
///    clip (AnimatorClipUse::exactStance), or null + "stanceReason";
///  - "loop": true / false when every use with loop data agrees, else null +
///    "loopReason" (no data, or the uses disagree: the reason names them);
///    "loopSource" says what a known value rests on;
///  - "ambiguous": the clip plays in more than one state, transition or part;
///  - "uses": each use (stance, exact, role, name, loop or null; "source": its "own" clip,
///    the "game"'s stand-in or our "guess", null for an emote).
/// `stances` = the letters the plans covered ("" = no plan; `unavailable` says why).
nlohmann::json research_clip_playback(uint64_t token, const std::vector<AnimatorClipUse>& uses,
                                      const std::string& stances, const std::string& unavailable);

/// The research sidecar for `model` (GW2 space, as built: before the writer's
/// mirror) written as `glb` (render_character_glb of the same model and
/// options to `glb_path`): format, version, the .glb's SHA-256 and size, units
/// and the GW2 -> glTF conversion; every joint (its glTF node and name, GW2
/// name, parent, token64, actionpoint flag, bind local TRS and model-to-bone
/// bind matrix as GW2 stores them); the actionpoints (by joint index); every
/// clip (glTF animation index and name or null, dat name, token64, bank,
/// duration, move speed, research_clip_playback); every mesh (glTF node name,
/// group, material, shape keys); every material's maps (role, UV set, model
/// texture, glTF image, the glTF slots wired to it); and `source` merged with
/// AssemblyOptions::research_source. The options record face sliders as
/// research_look_record does and clip prefixes as a count only. A mesh with no
/// group name (whose glTF node the writer names "<file stem>_mesh<i>") is
/// "mesh_<i>" without `research_identity`; each mesh row carries its glTF node.
nlohmann::json research_sidecar(const ModelPreview& model, const AssemblyOptions& options, const CharacterGlb& glb,
                                const std::string& glb_path, const nlohmann::json& source);

/// The sidecar's path for a .glb: "<dir>/<stem>.research.json".
std::string research_sidecar_path(const std::string& glb_path);

/// The research export: render_character_glb, research_sidecar generated once
/// from it, both staged as temporary files beside the targets (written, closed,
/// size-checked), then published under an exclusive lock file "<stem>.research.lock"
/// keyed on the sidecar's stem (R6 BR3; one publication per pair at a time). The lock
/// file is created new (CREATE_NEW / O_EXCL) and removed with its handle; an existing
/// file at that name is never taken over or deleted: the writer waits, then fails
/// "busy or stale lock: <path>" (R6 BR1). `glb_path` must end in ".glb" (any case), and
/// a directory or reparse point at the .glb or sidecar name is refused before anything
/// moves (R6 BR2):
///  1. the old sidecar is moved aside (a reader holding it open fails this
///     step, and nothing has changed);
///  2. the old .glb is kept restorable (hard link, else copy);
///  3. the new .glb replaces it;
///  4. the new sidecar takes its place; if that fails, the old .glb and
///     sidecar go back (or the new .glb is removed when there was no pair).
/// A reader never finds a sidecar beside a .glb it does not belong to, other
/// than for the instant it reads one before the other (the SHA-256 binding
/// rejects that). false + `*error` (the step, the OS error and what is on disk
/// now) on failure.
bool write_research_export(const ModelPreview& model, const std::string& glb_path, const AssemblyOptions& options,
                           const nlohmann::json& source, std::string* error = nullptr);

/// Test seams for write_research_export's publication (tests only).
struct ResearchPublishTestHooks {
    /// Called with the .glb path after the new .glb is in place and before the
    /// sidecar is (the lock held).
    std::function<void(const std::string&)> between_renames;
    /// How long to wait for another writer's lock (ms).
    int lock_wait_ms = 10000;
};
void set_research_publish_test_hooks(ResearchPublishTestHooks hooks);

}  // namespace castlemist::ripper
