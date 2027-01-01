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
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "castlemist/character/manifest.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/exportgltf/texture_issues.h"
#include "castlemist/ripper/animator.h"
#include "castlemist/ripper/atlas.h"
#include "castlemist/ripper/avatar_manifest.h"

namespace castlemist::composite {
struct BoneScalePreset;
struct Composite;
struct CompositeRace;
}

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
    int face_variant = 0;  // 1..15: the same face with another surface, where the race has one (0 = the face's own)
    int hair = 0;        // index into the race's hair styles
    int beard = -1;      // index into the race's beards; -1 = none
    /// Index into the race's bare-body styles (its muscles); -1 = the one the game has for `physique`
    /// (skin_style_of()). Set for NPCs and for the body types the game has twice, once with each skin.
    int skin_style = -1;
    /// The character creator's physique (body type): index into the race's
    /// bodyBoneScales presets (ripper/physique.h), baked into the meshes and
    /// the bind pose; -1 = the models as they come.
    int physique = -1;
    /// An NPC's body: index into the presets all races share (Composite::bone_scales), used where
    /// `physique` is -1; -1 = none.
    int npc_build = -1;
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
    /// The parts of the back item the game hides while it is worn (AssemblyReport::back_parts), by bone, that are
    /// to be there all the same.
    std::set<uint64_t> back_parts;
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
    float glow_intensity = 1;   ///< 0..kMostGlow
    /// The glow colour's own swatch, which is dim: the game's shaders make it brighter themselves. None: from glow_rgb.
    std::optional<std::array<uint8_t, 3>> glow_swatch;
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
    /// With `animations`: read these clips alone (token64), not all of the race's ~70 animation
    /// files, which take many seconds. For a still pose. Empty = as above.
    std::vector<uint64_t> only_clips;
    /// With `animations`: the clips of these files too, before all others (a rider's clips for one
    /// mount, ripper/riders.h). Set, the race's own files are read for `only_clips` alone.
    std::vector<uint32_t> clip_files;
    /// With `clip_prefixes`: the game's stand-in list (read_clip_fallbacks). A name the prefixes
    /// ask for and the race has no clip for brings the clip the game plays in its place
    /// (stand_ins_for; AssemblyReport::clip_stand_ins says which). Empty = only what the names match.
    std::vector<castlemist::model::AnimFallback> clip_fallbacks;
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
    /// The views: also what of the armor lives, its own moving bones, effects and glow
    /// (ModelPreview::live). Off by default: a file has none of it.
    bool live = false;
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
    std::vector<std::string> hides;       // an armor piece: the bare body parts its hideFlags hide (bracelets: none)
};

/// The armor slot worn over a body part or undergarment by its report name ("body chest": "Coat"); "" for any
/// other part (what hides hair and beard is up to the piece).
std::string slot_over(const std::string& part);

/// Parts of the back item that the game hides while it is worn: the meshes on one bone.
struct BackPart {
    uint64_t bone = 0;    // ModelMeshCPU::visBone
    std::string name;     // the bone's, as the file has it
    size_t meshes = 0;
    size_t vertices = 0;
    bool shown = false;   // AssemblyOptions::back_parts asked for it
};

struct AssemblyReport {
    std::vector<exportgltf::TextureIssue> missingTextures;
    bool ok = false;
    std::string error;
    std::vector<AssemblyPart> parts;
    size_t joints = 0;
    std::vector<std::string> physbone_chains;  // vrchat: chain roots for VRC PhysBones
    std::vector<AssemblyClip> clips;           // options.animations: the clips the character carries
    /// options.clip_fallbacks: the clip names asked for that the race lacks, each with the game's
    /// stand-in that is in the file (one entry per clip).
    std::vector<std::pair<std::string, std::string>> clip_stand_ins;
    VrchatPrep vrchat_prep;                    // vrchat (assemble_character): for the avatar manifest
    /// Things the export did on a best-effort basis (it still succeeded): at most one entry per
    /// cause, each a whole sentence for the user (Q35: warn, never refuse).
    std::vector<std::string> warnings;
    /// The ones of these about CharacterManifest::infusion: what of it is not in the file.
    std::vector<std::string> infusion_notes;
    /// The slots of the pieces that show CharacterManifest::emblem.
    std::vector<std::string> emblem_on;
    std::vector<BackPart> back_parts;
    /// What of these is not in the file, in a sentence; "" when nothing is left out.
    std::string back_note;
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
    bool only_worn_set = true;               ///< as the game: the weapon set in use alone (the second when the first is
                                             ///< empty), and no back item under a shield on the back
    bool pre_armor_body_atlas = false;       ///< body and hair on the atlas as it is before armor
    bool dat_clip_names = false;             ///< clips keep their dat names under clip_select
    bool vrchat_prepare = false;             ///< make_vrchat_ready before writing
    bool painted_skin = false;               ///< AssemblyOptions::painted_skin
    bool named_body_parts = false;           ///< every bare part a named mesh with a MeshPartNote
};
CombinedPolicy combined_policy(const AssemblyOptions& options);

enum class LookPart { Face, Hair, Ears, Beard };

/// The preset @p options shapes the body with (`physique`, else `npc_build`); null for none.
const composite::BoneScalePreset* body_build(const composite::Composite& comp, const composite::CompositeRace& race,
                                             const AssemblyOptions& options);

/// How many physiques (character-creator body types) the manifest's race has;
/// 0 + `*error` when the dat or its race can't be read. Opens the dat: run it
/// off the UI thread.
int physique_count(const character::CharacterManifest& manifest, const std::string& dat_path, std::string* error = nullptr);

/// A body type to pick: a size, and its skin when the game has that size with another one too.
struct BodyType {
    int physique = -1;
    int skin_style = -1;   ///< AssemblyOptions::skin_style
    bool operator==(const BodyType&) const = default;
};
/// physique_count()'s, then the ones that are an earlier size with another skin.
std::vector<BodyType> body_types(const character::CharacterManifest& manifest, const std::string& dat_path, std::string* error = nullptr);

/// The pictures of every option of one part of a look (the race's faces, hair styles...), or of its skin patterns, one at
/// a time and in any order: for a list that shows them as they come. Opens the dat and builds a head for each: use it off
/// the UI thread, all of it on one.
class LookPictures {
public:
    /// The head in @p options' look, with that one choice swapped.
    LookPictures(const character::CharacterManifest& manifest, const std::string& dat_path, LookPart part, const AssemblyOptions& options);
    /// Skin patterns: the chest mask blended from @p skin_rgb (no pattern) to @p pattern_rgb.
    LookPictures(const character::CharacterManifest& manifest, const std::string& dat_path, std::array<uint8_t, 3> skin_rgb,
                 std::array<uint8_t, 3> pattern_rgb);
    ~LookPictures();
    LookPictures(const LookPictures&) = delete;
    LookPictures& operator=(const LookPictures&) = delete;

    const std::string& error() const;   ///< why there are none; "" when the dat was read
    size_t count() const;
    /// False: a style with no model in this dat; draw() gives a crossed-out picture.
    bool has_model(size_t option) const;
    /// @p size px square; a pattern is @p size wide and half as high. @p without as in look_thumbnails().
    ImageRgba draw(size_t option, int size, ImageRgba* without = nullptr);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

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

/// Where the character atlas holds what the game's glow mask shows, a square from this texel to the far corner: the skin
/// shaders read the mask at (uv - 0.375488) * 1.601251.
inline constexpr int kGlowMaskAt = 384, kGlowMaskSide = 640;
/// The strongest glow a player can pick: the look has a number from 0 to 255, and the game takes it times 2 / 255.
inline constexpr float kMostGlow = 2.0f;
/// The `sylglow` constant of the game's shaders for these options: the glow colour and how strong it is. All zero
/// without a glow colour: then nothing glows, as in Full and in the exports.
std::array<float, 4> shader_glow(const AssemblyOptions& options);

} // namespace castlemist::ripper

#endif // CASTLEMIST_RIPPER_ASSEMBLE_H
