#ifndef CASTLEMIST_RIPPER_ASSEMBLE_H
#define CASTLEMIST_RIPPER_ASSEMBLE_H

// A whole character as one rigged .glb: the race skeleton with its bare body,
// a head (face, hair, ears and beard), every visible armor piece and the back item
// bound to that skeleton, weapons on their holster/hand joints, and one
// texture atlas rebuilt the way the game composites it (dyes baked in).
// docs/superpowers/specs/2026-10-04-character-assembly-design.md

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/exportgltf/texture_issues.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/avatar_manifest.h"

namespace castlemist::ripper {

struct FaceRig;   // ripper/face_morphs.h

enum class WeaponPlacement { Stowed, Hands, None };

/// The skin pattern's colour when the look leaves it at "default" (no swatch, or no
/// content map to resolve one): a dark ink over the skin, so the pattern still shows.
inline constexpr character::DyeShift kDefaultPatternShift{-35.0f, 1.0f, 0.0f, 0.6f, 0.65f};

struct AssemblyOptions {
    /// Set: when it becomes true the assembly stops between two parts or files, and says
    /// "export cancelled". The files written before that stay.
    const std::atomic<bool>* cancel = nullptr;
    WeaponPlacement weapons = WeaponPlacement::Stowed;
    int face = 0;        // index into the race's faces
    int hair = 0;        // index into the race's hair styles
    int beard = -1;      // index into the race's beards; -1 = none
    int skin_style = 0;  // index into the race's bare-body styles
    /// The character creator's physique (body type): index into the race's
    /// bodyBoneScales presets (ripper/physique.h), baked into the meshes and
    /// the bind pose; -1 = the models as they come.
    int physique = -1;
    /// Real-world metres (GW2 inches x 0.0254) for going straight to
    /// Unity/VRChat. Off by default: the same GW2 units as castlemist's other
    /// exports, so pieces and characters line up in one Blender scene.
    bool metres = false;
    /// Combined export: leave out what the worn armor covers in game (bare-body parts, undergarments,
    /// beard and hair strands), as the game does. Off by default: the file holds the whole body, each
    /// part a mesh of its own that says which piece covers it (MeshPartNote). The previews turn it on.
    /// The VRChat and research exports always keep the whole body.
    bool hide_covered_body = false;
    /// The face keeps the paint a worn helm puts on it in game. Off by default: a character's face is bare, in
    /// every view and file. NPCs turn it on. The one file with the whole body (not hide_covered_body) still has the
    /// paint, on a material of its own: the skin's MeshPartNote names it, or with this on the skin draws with it.
    bool painted_skin = false;
    /// Per-piece mode: also write the aquatic helm (the aquabreather, slot HelmAquatic) as its own piece.
    /// Off by default: it never joins the land armor (the combined character, the body hiding).
    bool aquatic = false;
    /// Character-creator colours, as dye shifts (ripper/look.h resolves a saved
    /// look to these). skin_tint colours the bare body, face and ears;
    /// hair_tint / hair_tint2 the hair's two dye channels (sylvari: skin, then
    /// hair colour); hair texels outside the masks keep their authored colours.
    /// None = as the texture is authored.
    std::optional<character::DyeShift> skin_tint, hair_tint, hair_tint2;
    /// NPC beard component colours. Unset channels use the corresponding hair tint.
    std::array<std::optional<character::DyeShift>, 2> beard_tints{};
    int ears = 0;                                // index into the race's ears
    std::optional<character::DyeShift> eye_tint;  // the iris (sylvari: the face's cut mask)
    int pattern = -1;                            // index into the race's skin patterns; -1 = none
    std::optional<character::DyeShift> pattern_tint;  // none: kDefaultPatternShift
    /// Glow (sylvari): the pattern lit in this colour, as an emissive texture.
    std::optional<std::array<uint8_t, 3>> glow_rgb;
    float glow_intensity = 1;
    /// The game's face sliders as shape keys (ripper/face_morphs.h) on every mesh they move;
    /// `face_sliders` (name -> 0..1, missing = the middle; older names are matched) sets their
    /// default weights.
    bool face_morphs = true;
    std::map<std::string, float> face_sliders;
    /// The keys' default weights stay 0: the face as its model is. NPCs turn it on.
    bool face_as_made = false;
    /// VRChat preparation (ripper/vrchat.h make_vrchat_ready) before writing
    /// the combined file: face keys, meshes merged, humanoid bone names.
    bool vrchat = false;
    /// With `vrchat`: keep the body's weapon and hand actionpoints (vrchat.h
    /// kVrchatActionpoints) as AP_* joints even when unweighted. Off by default:
    /// they are then pruned as before and only recorded in the avatar manifest.
    bool vrchat_keep_actionpoints = false;
    /// The race's animation set (the Composite race's skeleton file: locomotion,
    /// weapon skills, emotes) on the combined character, mirrored with it for glTF.
    /// Off by default: Character Ripper characters stay as they were.
    bool animations = false;
    /// With `animations`: carry only these clips (by token64), each renamed to
    /// its name here. Empty = every clip, named as in the dat. A player race
    /// carries ~1700 clips once its streamed banks load; an animator needs a few
    /// dozen (ripper/animator.h picks them).
    std::vector<std::pair<uint64_t, std::string>> clip_select;
    /// With `animations`: also keep only the clips whose name (clean_clip_name)
    /// starts with one of these; applied after `clip_select`. Empty = no filter.
    std::vector<std::string> clip_prefixes;
    /// Max-fidelity research export (G2-T10; combined mode only): the race
    /// skeleton exactly as the dat has it (no VRChat preparation, no joint
    /// folding, pruning or renaming), clips under their dat names even when
    /// `clip_select` picks them, the bare body and the full hair kept under
    /// armor (on the pre-armor atlas), every weapon on its holster, and a
    /// `<glb stem>.research.json` sidecar (research_sidecar) beside the .glb.
    /// Off by default: nothing else changes.
    bool research = false;
    /// The previews: the in-game look (as hide_covered_body), but a bare-body part under worn
    /// armor stays in the model, on its UV1 tile and marked ModelMeshCPU::uvDiscarded (the view
    /// skips it), instead of being left out. Off by default: a file has nothing to skip it with
    /// and holds the whole body as meshes in view (hide_covered_body).
    bool keep_covered_body = false;
    /// The Ripper's preview: every part keeps its own material and the game's shaders for it
    /// (ModelPreview::gameMaterials), their `diffuse` / `normal` samplers on the character's
    /// atlas and a back item's dye constants set, so the model view's Shader mode draws the
    /// character. Off by default: the exports write one atlas material.
    bool game_materials = false;
    /// Research: every use the animator plans and the emote table make of a clip
    /// (CharacterAnimator::uses), whatever `clip_select` / `clip_prefixes` keep; the
    /// sidecar resolves each clip's stance and loop from these (research_clip_playback).
    std::vector<AnimatorClipUse> clip_uses;
    /// Research: the stance letters the plans covered ("u", "uw"); "" = no plan was made.
    std::string clip_uses_stances;
    /// Research: why no plan was made (written where a stance or loop would be).
    std::string clip_uses_unavailable = "no animator plan was made for this export";
    /// Research: also record who and where from (the character's name, level and
    /// equipment tab, item names, and the file basenames in `research_source`).
    /// Off by default: the sidecar carries a research projection of the manifest
    /// (research_manifest) and never a path.
    bool research_identity = false;
    /// Research: more `source` entries for the sidecar (e.g. the CLI's
    /// research_cli_record, the animator plan, the look), merged in as given.
    nlohmann::json research_source = nlohmann::json::object();
};

struct AssemblyClip {
    std::string name;
    float duration = 0;  // seconds
    uint64_t token = 0;  // token64 (stance letter, intro/loop/outro variant); 0 = unknown
};

struct AssemblyPart {
    std::string name;    // "body chest", "face", "hair", "Coat", "WeaponA1", ...
    std::string status;  // "used", "hidden" (texture only, or keep_covered_body's kept mesh), "dropped"
    std::string reason;  // why it was hidden/dropped; armor: how its surface is made
    uint32_t mesh = 0;
    std::string file;    // separate mode: the .glb it went into (file name only)
    std::vector<std::string> covered_by;  // a body or head part: the worn slots that cover it in game
};

/// The armor slot worn over a body part or undergarment by its report name ("body chest": "Coat"); "" for any
/// other part (what hides hair and beard is up to the piece).
std::string slot_over(const std::string& part);

struct AssemblyReport {
    std::vector<exportgltf::TextureIssue> missingTextures;
    bool ok = false;
    std::string error;
    std::vector<AssemblyPart> parts;
    size_t joints = 0;
    std::vector<std::string> physbone_chains;  // vrchat: chain roots for VRC PhysBones
    std::vector<AssemblyClip> clips;           // options.animations: the clips the character carries
    VrchatPrep vrchat_prep;                    // vrchat (assemble_character): for the avatar manifest
    /// Things the export did on a best-effort basis (it still succeeded): at most one entry per
    /// cause, each a whole sentence for the user (Q35: warn, never refuse).
    std::vector<std::string> warnings;
    /// The ones of these about CharacterManifest::infusion: what of it is not in the file.
    std::vector<std::string> infusion_notes;
    /// options.face_morphs: the race's sliders with the chosen face's bone regions; null when the
    /// game's data has none.
    std::shared_ptr<const FaceRig> face_rig;
};

/// The one warning for clips that could not be rebased, within the contract's tolerance
/// (ripper/clip_rebase.h), onto a skeleton whose bind pose changed under them (T05-F01):
/// `changes` names what changed it ("the physique", "VRChat joint folding"). Empty when nothing did.
std::string clip_bind_warning(const std::vector<std::string>& changes);

/// The combined (non-research) character's last steps once it is built, as assemble_character
/// runs them: the VRChat preparation (opt.vrchat, its clips rebased onto the folded rig), the
/// one clip-bind warning in `rep.warnings` (Q35; `clip_bind_changes` holds what already changed
/// the bind pose under clips that could not follow -- "the physique"), the .glb at `glb_path`,
/// and the avatar manifest (from `rep.clips`). Sets rep.ok, or rep.error.
void finish_combined_character(ModelPreview model, const std::string& glb_path, const AssemblyOptions& opt,
                               std::vector<std::string> clip_bind_changes, AssemblyReport& rep);

/// Combined: the whole character as ONE rigged .glb, body and hair under the armor
/// too (options.hide_covered_body leaves those out); every weapon of the kit
/// sits on its own holster (one with no free holster is left out). Opens its own handle on
/// the dat (safe on a worker thread). `glb_path` is UTF-8.
AssemblyReport assemble_character(const character::CharacterManifest& manifest, const std::string& dat_path,
                                  const std::string& glb_path, const AssemblyOptions& options = {});

/// The combined character exactly as assemble_character builds it, as a model
/// for the viewer: GW2 space (not mirrored or turned for glTF), nothing written.
/// `out` is set when the report is ok. Opens its own handle on the dat.
AssemblyReport assemble_character_model(const character::CharacterManifest& manifest, const std::string& dat_path,
                                        ModelPreview& out, const AssemblyOptions& options = {});

/// assemble_character_model() for one character again and again, as the "Dress up" page does: the
/// same model, but the archive's handle, the rig, and every model and texture the last builds used stay in
/// memory, so changing one piece reads that piece only. One thread at a time.
class CharacterComposer {
public:
    CharacterComposer();
    ~CharacterComposer();
    AssemblyReport compose(const character::CharacterManifest& manifest, const std::string& dat_path, ModelPreview& out,
                           const AssemblyOptions& options = {});
    /// Lets go of all it keeps.
    void clear();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Separate: a folder holding `body.glb` (the full bare body + head, nothing
/// hidden) and one .glb per armor piece, back item and weapon, every file on
/// the same full race skeleton with the same root, so each piece fits onto the
/// body. Every weapon of the kit gets a file, on its holster. `out_dir` is UTF-8; files are named NN_<Slot>_<skin name>.glb.
AssemblyReport assemble_character_separate(const character::CharacterManifest& manifest,
                                           const std::string& dat_path, const std::string& out_dir,
                                           const AssemblyOptions& options = {});

const char* to_string(WeaponPlacement w);

/// Writes an assembled character (GW2 space, as built) as the .glb every
/// assemble_* function writes: mirrored for glTF's handedness (clips with it
/// when `options.animations`), turned upright, GW2 units unless
/// `options.metres`, clips sampled at 30 fps. Only `animations` and `metres`
/// of `options` are read. false + `*error` on failure.
bool write_character_glb(ModelPreview model, const std::string& glb_path, const AssemblyOptions& options,
                         std::string* error = nullptr);

/// What write_character_glb writes, kept in memory: the .glb's bytes and the
/// glTF indices the writer gave the model's joints, clips and textures.
struct CharacterGlb {
    std::vector<uint8_t> bytes;
    std::vector<int> jointNodes;        ///< per model joint, its glTF node
    std::vector<size_t> animationClips; ///< per glTF animation, the model clip
    std::vector<int> textureImages;     ///< per model texture, its glTF image (-1 = none)
    /// per model material, glTF slot -> the model map in it (GltfExportResult::materialSlotMaps)
    std::vector<std::map<std::string, std::string>> materialSlotMaps;
};

/// write_character_glb into `out` instead of a file. `glb_path` still names
/// the file (its stem names unnamed joints and mesh nodes): the bytes are the
/// ones write_character_glb would write there.
bool render_character_glb(ModelPreview model, const std::string& glb_path, const AssemblyOptions& options,
                          CharacterGlb& out, std::string* error = nullptr);

/// The combined selection's policy (assemble_character). The defaults are the
/// in-game look (AssemblyOptions::hide_covered_body).
struct CombinedPolicy {
    bool hide_body_under_armor = true;       ///< the body part an armor piece covers is not in view
    bool hair_under_helm_scalp_only = true;  ///< a hair-hiding helm leaves the scalp only
    bool drop_shared_holster = true;         ///< no two weapons on one holster
    bool pre_armor_body_atlas = false;       ///< body and hair on the atlas as it is before armor
    bool dat_clip_names = false;             ///< clips keep their dat names under clip_select
    bool vrchat_prepare = false;             ///< make_vrchat_ready before writing
    bool painted_skin = false;               ///< AssemblyOptions::painted_skin
    bool named_body_parts = false;           ///< every bare part a named mesh with a MeshPartNote
};
CombinedPolicy combined_policy(const AssemblyOptions& options);

enum class LookPart { Face, Hair, Ears, Beard };

/// How many physiques (character-creator body types) the manifest's race has;
/// 0 + `*error` when the dat or its race can't be read. Opens the dat: run it
/// off the UI thread.
int physique_count(const character::CharacterManifest& manifest, const std::string& dat_path, std::string* error = nullptr);

/// Thumbnails of every face / hair style / ear / beard option of the
/// manifest's race: the head in `options`' look with that
/// one choice swapped, `size` px square, in option order. Empty + `*error` on
/// failure. Slow-ish (one head build per option): run it off the UI thread.
/// `without`, when given, gets one image per tile: that tile's head, atlas,
/// view and framing (every vertex kept) with the part's triangles not drawn,
/// what the tile would be if the part drew nothing; a crossed-out tile again
/// for a crossed-out tile.
std::vector<ImageRgba> look_thumbnails(const character::CharacterManifest& manifest, const std::string& dat_path,
                                       LookPart part, const AssemblyOptions& options, int size,
                                       std::string* error = nullptr, std::vector<ImageRgba>* without = nullptr);

/// One swatch per skin pattern of the race: its chest mask blended from
/// `skin_rgb` (no pattern) to `pattern_rgb`, `size` px wide (2:1).
std::vector<ImageRgba> pattern_thumbnails(const character::CharacterManifest& manifest, const std::string& dat_path,
                                          std::array<uint8_t, 3> skin_rgb, std::array<uint8_t, 3> pattern_rgb,
                                          int size, std::string* error = nullptr);

/// Every weapon slot of the kit, in placement priority: the active set, the
/// second set, then the underwater weapons.
extern const char* const kWeaponSlots[6];

/// Picks a body holster for each stowed weapon. `stow_joints[i]` are weapon
/// i's own stow points ("actionpoint:RStowBack", ...), weapons in priority
/// order (`slots[i]` names them, e.g. "WeaponB2"). Maximises the weapons on a
/// holster of their own; ties favour earlier slots, then main hands (x1,
/// AquaticA) on the right and off-hands (x2, AquaticB) on the left. Returns the
/// chosen weapon stow joint per weapon ("" = it has none); a weapon that could
/// only share gets the same holster as an earlier one.
std::vector<std::string> choose_holsters(const std::vector<std::string>& slots,
                                         const std::vector<std::vector<std::string>>& stow_joints);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_ASSEMBLE_H
