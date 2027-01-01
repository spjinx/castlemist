#ifndef CASTLEMIST_GW2BGFX_VIEW_H
#define CASTLEMIST_GW2BGFX_VIEW_H

#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include <windows.h>

#include "castlemist/extract/clip_visibility.h"
#include "castlemist/extract/foot_pose.h"
#include "castlemist/extract/item_versions.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/native/granny_pose.hpp"  // MixLayer, PoseMixer
#include "castlemist/native/gw2dat.h"
#include "castlemist/render/clip_run.h"

/// @file
/// @brief The "Game 1:1" surface -- a second, independent 3D view that draws a
///        model with Guild Wars 2's own shaders through the bgfx the client
///        itself vendors.
///
/// This does not replace castlemist::render. That renderer stays exactly as it
/// was: its own Direct3D 11 device, the map scene, instancing, picking, the
/// gizmo, particles, cloth, the skeleton, LOD selection and its GameShader mode.
/// This surface is a reference view to hold beside it -- same model, drawn the
/// way the client would draw it, so the two can be compared directly.
///
/// It owns a separate bgfx device on its own child window. bgfx is a process
/// singleton, so it is initialised once, lazily, the first time the view is
/// opened, and torn down at shutdown.
///
/// The model is loaded straight out of the archive by MFT index rather than
/// from an already-built ModelPreview, deliberately: the whole point of the view
/// is that nothing between the .dat and the draw call has been reinterpreted.
namespace castlemist::infusion { struct Effects; }
namespace castlemist::extract { struct PortraitCamera; }
namespace castlemist::render { struct CharacterPlace; }
namespace castlemist::extract { struct RiderScene; struct WornLive; struct WornMore; }

namespace castlemist::gw2bgfxview {

/// @brief Whether this build has the bgfx surface compiled in.
///
/// False when the tree was configured without external/bgfx. Callers should
/// hide the mode rather than fail: every other entry point below is safe to
/// call regardless and does nothing when this is false.
bool available();

/// @brief Creates the bgfx device against @p target_window. Idempotent.
/// @return false if bgfx could not initialise; last_error() says why.
bool initialize(HWND target_window);

void shutdown();

/// @brief The graphics device was taken away (driver update, sleep, reset). Until shutdown() and a
///        new initialize() nothing is drawn or loaded. shutdown() empties every create_view() too.
bool device_lost();

/// @brief Call from the surface window's WM_SIZE handler.
/// @return true when the size changed (the next render() resets the back buffer);
///         false for a same-size call or a zero size, which change nothing.
bool on_resize(int width, int height);

struct DecodedTextures;   ///< decode_model_textures()

/// @brief Loads and frames one model.
/// @param mft_index Index into @p dat 's MFT list -- i.e. `baseId - 1`.
/// @return false and fills @p error if the entry is not a usable model, or when its
///         shaders declare more uniforms than bgfx has handles for (or one name as two
///         types); then nothing of it is loaded. `GW2_GAME11_UNIFORM_LIMIT=<n>`, read at
///         each call, lowers that budget to n handles, for testing the failure. A pass
///         whose shaders, program or buffers bgfx will not make is left out of an
///         otherwise good load, and last_status() counts it ("N passes not built").
/// @param decoded The model's textures, decoded ahead (decode_model_textures); it is emptied.
///        Such a load is for a bake: it reads no clips.
/// @param materials The named set of materials to take (ModelLoadOptions::permutation); 0: the first.
bool set_model(Gw2Dat& dat, uint32_t mft_index, std::string& error, DecodedTextures* decoded = nullptr, uint64_t materials = 0);

/// @brief Decodes the textures of model row @p mft_index on all cores, for set_model(): most of a
///        load's time. For any thread; it draws nothing. @p cancel (or null) stops it early. A
///        texture it leaves out is decoded by set_model() as ever. @p materials as for set_model().
std::shared_ptr<DecodedTextures> decode_model_textures(Gw2Dat& dat, uint32_t mft_index,
                                                       const std::atomic<bool>* cancel = nullptr, uint64_t materials = 0);
/// @brief Gives one more of them to the device, a short piece of work for the window's thread.
///        False when there is no more to give. set_model() then has little left to do.
bool upload_decoded(DecodedTextures& decoded);
/// @brief Frees them (window's thread), where no set_model() came to take them.
void drop_decoded(DecodedTextures& decoded);

/// @brief Stand-ins for the character armor atlas the game fills at runtime: a
///        material `diffuse` / `normal` slot naming fileId 0 samples these
///        instead of white. Taken by the next set_model(); nullptr clears one.
///        See ripper::build_armor_preview.
void set_atlas_textures(const ModelTextureCPU* diffuse, const ModelTextureCPU* normal);

/// @brief Uniform values, by bgfx uniform name, that win over every draw's own
///        material constants: the viewer's shader dyes (`hsmnt*`, see
///        ripper/shader_dye.h). Kept across set_model(); an empty map clears.
void set_uniform_overrides(const std::map<std::string, std::array<float, 4>>& values);

void clear_model();
bool has_model();

/// @name Character mode
///
/// The Character Creation editor (castlemist/ui/char_editor.h): a race's rig as the
/// model, with clips, and one model per equipment slot drawn with it -- armour and
/// hair skinned to the rig by bone name (a cape too), weapons, shields and back items hung from
/// a socket bone through their grip (render/character_rig.h). After upstream
/// castlemist 2d56a6f (Ridwan Hidayatullah, MIT); docs/research/character-editor.md.
/// set_model() and clear_model() leave character mode.
/// @{

/// @brief Loads the rig file @p rig_file_id (a Composite race's skeleton file) as the
///        character: its bones and clips, framed on its body bones and stood upright.
///        Its own geometry, if any, is drawn as part 0. Equips nothing.
/// @return false + @p error when the file has no skeleton.
bool load_character_rig(Gw2Dat& dat, uint32_t rig_file_id, std::string& error);

/// @brief A rig file read from the archive: its skeleton and its clips, decoded. The slow
///        half of load_character_rig().
struct CharacterRig;
/// @brief Reads one. Touches no view: any thread, with a Gw2Dat of its own.
/// @return null + @p error when the file has no skeleton.
std::shared_ptr<CharacterRig> read_character_rig(Gw2Dat& dat, uint32_t rig_file_id, std::string& error);
/// @brief load_character_rig() with the reading done. Empties @p rig: it loads once.
bool load_character_rig(Gw2Dat& dat, CharacterRig& rig, std::string& error);
bool character_mode();

/// Slots from here up hold the bare body's parts (chest, feet, hands, legs, ears):
/// the base the hide list can take away. They skin to the rig like armour.
constexpr int kBaseSlot = 100;

/// One slot's model, as equip() takes it.
struct EquipItem {
    int slot = 0;            ///< render::character::Slot, or kBaseSlot + n
    uint32_t fileId = 0;     ///< the model (MODL) fileId
    int wield = 0;           ///< render::character::Wield, for a socket slot
    std::string socket;      ///< character bone override; empty = automatic
    std::string grip;        ///< item bone override; empty = automatic
    bool itemPose = true;    ///< play the item's own Drawn / Stowed clip when it has one
    char version = 0;        ///< which of its versions to show (extract/item_versions.h), by letter; 0 = the one it rests as
    /// The piece's armour atlas stand-ins (ripper::build_armor_preview), sampled where
    /// a material slot names fileId 0. Copied; null = none.
    const ModelTextureCPU* atlasDiffuse = nullptr;
    const ModelTextureCPU* atlasNormal = nullptr;
    /// Only their size counts yet: the pixels come with set_part_atlases(), before the next frame.
    bool atlasLater = false;
    /// More meshes of the model, drawn with its own materials: its cloth in its rest shape
    /// (ripper::cloth_meshes), which the model's geometry leaves out. `extraBones` names
    /// the bones their vertices count by.
    std::vector<ModelMeshCPU> extraMeshes;
    std::vector<std::string> extraBones;
    /// Shader values by uniform name for this item only, over its materials' own (its dyes).
    std::map<std::string, std::array<float, 4>> uniforms;
    /// A back item's parts that the game hides while worn, by bone, to draw all the same (extract/back_item.h).
    std::set<uint64_t> backParts;
    /// Whether the back item's skin puts it on the body's own bones (cmap::back_on_body()); empty: its bones say.
    std::optional<bool> backOnBody;
    /// What kind of weapon it is and the place its skin names (cmap::weapon_facts()), which say where it goes; empty: not known.
    std::optional<uint8_t> weaponType;
    uint8_t weaponPlace = 0;
    /// The infusion on the body, for a piece worn on it; null = none. Not for what hangs from a bone.
    std::shared_ptr<const castlemist::infusion::Effects> infusion;
    /// What of it lives (ripper::WornReader::piece): its own bones' clips, effects and glow; null = nothing. For a piece
    /// worn on the body.
    std::shared_ptr<const castlemist::extract::WornLive> live;
};

/// @brief Puts @p item in its slot. The slot's previous model is replaced only once
///        the new one has drawn; on failure it stays and @p error says why (no such
///        model, no geometry, no socket, an override naming no bone, ...).
bool equip(Gw2Dat& dat, const EquipItem& item, std::string& error);
void unequip(int slot);

/// @brief Draws the piece in @p slot again with @p infusion (null = none), all else as it was.
///        Nothing is read when the infusion does the same to it as the one before.
/// @return whether the slot was drawn again; @p error when it had to be and could not.
bool infuse(Gw2Dat& dat, int slot, std::shared_ptr<const castlemist::infusion::Effects> infusion, std::string& error);

/// As castlemist::render's (render/worn_view.h), for the character of this view.
void set_in_combat(bool on);
bool in_combat();
bool has_combat_look();
void advance_worn(double seconds);
/// What the character on show leaves at its steps and shows with an emote (extract/worn_live.h). After load_character_rig(),
/// for as long as that character is on; @p dat must stay as long.
void set_worn_more(Gw2Dat& dat, std::shared_ptr<const castlemist::extract::WornMore> more);

/// @brief Re-uploads a slot's atlas stand-ins in place (a re-tint): no reload.
bool set_part_atlas(int slot, const ModelTextureCPU* diffuse, const ModelTextureCPU* normal);
/// @brief The same for several slots that share one atlas; its smaller levels are made once.
void set_part_atlases(const std::vector<int>& slots, const ModelTextureCPU* diffuse, const ModelTextureCPU* normal);

/// @brief The skin pattern's glow on the character, for every part whose skin has a glow mask without a file
///        (kGlowMaskSide square, white where it glows). Null: black, nothing glows. A new character has none.
inline constexpr int kGlowMaskSide = 640;
void set_character_glow(const ModelTextureCPU* mask);

/// @brief The guild emblem on what is worn: kEmblemSide wide and high, RGBA8, the alpha as ripper::draw_emblem()
///        leaves it. Null: clear, as without a guild. Read by nothing again; a new character has none.
inline constexpr int kEmblemSide = 256;
void set_character_emblem(std::shared_ptr<const std::vector<uint8_t>> rgba);

/// @brief EquipItem::uniforms' value @p name on every piece there: another glow colour without reading them again.
void set_character_uniform(const std::string& name, const std::array<float, 4>& value);

/// What is equipped, for the editor's status line.
struct PartInfo {
    int slot = -1;
    uint32_t fileId = 0;
    int draws = 0, geosets = 0, skipped = 0, brokenPasses = 0, missingTextures = 0;
    int skinned = 0, rigid = 0;
    std::string socket, grip;  ///< bone names when hung from a socket; grip "" = item origin
    std::string how;           ///< render::character::Pairing::how
    std::string pose;          ///< the item's own clip, "" = bind
    int hidden = 0;            ///< a back item's meshes left out: the game hides them while worn
    std::vector<castlemist::extract::ItemVersion> versions;   ///< of what hangs from a socket; empty = it has one
    bool emblem = false;       ///< it has a place for a guild's emblem
    bool underShield = false;  ///< a back item that is not drawn, as a shield or a weapon is on the middle of the back
};
std::vector<PartInfo> equipped_parts();

/// @brief How a body type or a face setting changes one bone of the character, as 4x4
///        matrices for row vectors (ripper::body_shape). `place` are factors on the bone's
///        place on its parent, along the parent's axes; `local` goes before the bone's own
///        turn on it. Both carry down to the bones under it. `skin` reshapes only what the
///        bone itself moves, in the bone's axes.
struct BoneShape {
    std::string bone;
    std::array<float, 16> local, skin;
    std::array<float, 3> place{1, 1, 1};
};
/// @brief Gives the character of load_character_rig() a shape, in every pose; empty = the
///        rig's own. A new rig starts without one.
void set_character_shape(const std::vector<BoneShape>& shape);

/// @brief Puts the character's models' own shapes on at these weights, by their names'
///        token64 (ripper::face_shape_weights); a shape not listed is off. Parts equipped
///        later take them too. A new rig starts without. Positions only: the light on a
///        shaped face is the plain face's.
void set_character_morphs(const std::vector<std::pair<uint64_t, float>>& weights);
/// @brief Whether a part the character wears has a shape of this name (token64).
bool character_has_morph(uint64_t token);

/// @brief Frames the character on this sphere (model space) in place of its rig's bones,
///        which leave out what stands past them (a charr's horns). A new rig starts without.
void set_character_bounds(const float centre[3], float radius);

std::vector<std::string> character_bone_names();
/// The bones of the item in @p slot (its own rig), empty when it has none.
std::vector<std::string> part_bone_names(int slot);

/// @brief Every draw (all parts), for the editor's hide list: a label ("Chest mesh
///        3"), its slot (-1 = the base), and whether it is hidden by hand.
int draw_count();
std::string draw_label(int draw);
int draw_slot(int draw);
int draw_mesh(int draw);      ///< its mesh's place in the model file
int draw_material(int draw);  ///< that mesh's material index, as the file numbers it
bool draw_user_hidden(int draw);
void set_draw_user_hidden(int draw, bool hidden);

/// @brief Playback speed multiplier, 0..8 (1 = real time).
void set_speed(float speed);
float speed();
/// @}

/// @brief Orbit deltas in radians. Pitch is unclamped: the camera basis is
///        derived from the angles, so it rolls through the poles.
void orbit(float d_yaw, float d_pitch);
/// @brief Multiplies the orbit radius (>1 pulls back).
void zoom(float factor);
/// @brief Back to the view the model opened with: its front, or its broadest side when the
///        front is a thin edge (a sword stored end-on, a flat disc).
void reset_view();

/// @brief How the user turned and zoomed the model; set_model() starts both afresh.
struct ViewTurn {
    float rot[16];
    float distance;
};
ViewTurn view_turn();
void set_view_turn(const ViewTurn& turn);
/// @brief castlemist::render::place_portrait() for this view: the same camera and light. reset_view()
///        ends it; orbit() then turns about the head.
void place_portrait(const castlemist::extract::PortraitCamera& camera);
/// @brief Nobody turned or zoomed since.
bool at_portrait();
/// @brief Where this view's camera is now, when it is or was at a portrait; and the light it has.
struct PortraitNow;
std::optional<PortraitNow> portrait();
/// @brief The game's own camera before a character on this view, as castlemist::render::place_character().
///        reset_view() and set_view_turn() end it. orbit() and zoom() are not for it: place it again.
void place_character(const castlemist::render::CharacterPlace& place);

/// @brief Gives this view what set_model() and a bake take from the surface: the main one's atlas
///        stand-ins, uniform overrides, rotation trim, rig turn and two-sided switch. Before
///        set_model(). Does nothing on the main surface.
void copy_main_look();

/// @brief Turns all the lights of this surface together: about the vertical (-180..180 degrees)
///        and up or down (-90..90). 0 and 0 is the game's own light. Kept from model to model;
///        BakeLight::Game bakes it in.
void set_rig_turn(float turn, float height);

/// @brief Model-space orientation trim in degrees, applied before the
///        Z-up -> Y-up conversion.
///
/// The archive does not agree with itself about which way up a geoset sits:
/// props arrive upright, while a character's armour pieces are stored in a
/// bind-pose space whose root rotation lives in a skeleton this view does not
/// read, and arrive inverted. This is the manual correction -- (180,0,0) stands
/// such a model back up.
void set_rotation_trim(float x_deg, float y_deg, float z_deg);
void rotation_trim(float out_deg[3]);

/// @brief Draw every surface two-sided rather than honouring the effect's cull
///        bits. On by default.
///
/// The client suppresses culling per surface when the runtime material word has
/// bit 0x4000 set (`BgfxShader_SelectEffect` guards the cull OR with it). That
/// word is built at load time from data this view does not reconstruct, so it
/// reads zero here -- meaning no surface is ever two-sided and every effect's
/// cull applies. `shaderPassFlags` bit 0 is set on essentially every GW2 effect,
/// so that is CULL_CCW on everything, and GW2's single-sided sheet geometry
/// (capes, tabards, skirts, hair cards) disappears when viewed from its back
/// side -- most obviously when orbiting underneath a character.
///
/// Turning this off restores true 1:1 culling, with that caveat.
void set_force_two_sided(bool on);
bool force_two_sided();

/// @name Animation
///
/// The surface poses the model's rig with its own embedded Granny clips and
/// hands the result to the game's vertex shaders as `grbones` -- the engine's
/// own bone-palette uniform, `mat4[255]`, global param index 115 in
/// `GrGetGlobalParamIndex`'s table. Nothing here reimplements the skinning: the
/// game's skinned vertex shader does it, exactly as the client would.
///
/// The clip list mirrors castlemist::render's for the same model, index for
/// index, so ONE clip selection in the UI can drive both views and the two stay
/// comparable frame by frame. A model whose MODL carries no rig (armour pieces
/// bind to a skeleton the character assembly supplies at runtime, and it is not
/// referenced from the piece) reports zero clips and draws unskinned.
/// @{

/// @brief Whether the loaded model resolved a rig -- inline or via the SKEL
///        chunk's external `fileReference`. False means the animation calls
///        below are all no-ops.
bool has_skeleton();

/// @brief Bones in the resolved rig, or 0. Only meaningful for diagnostics: the
///        palette is indexed per geoset, not by this.
int skeleton_bone_count();

int animation_count();
const char* animation_name(int clip_index);
float animation_duration(int clip_index);
uint64_t animation_token(int clip_index);      ///< its name as the game's files write it; 0 = no such clip
float animation_move_speed(int clip_index);    ///< the ground speed it was made for, inches a second; 0 = none stored

/// @brief Which file a clip came from: 0 for the model's own ANIM chunk, else
///        the fileId of an imported animation bank
///        (`ModelFileAnimationBank.imports`). Most rigged models keep only a
///        zeropose locally and import the rest, so this is usually non-zero.
uint32_t animation_bank_file(int clip_index);

/// @brief Clips of the loaded model whose Granny blob was malformed and so are
///        not among the animation_count() playable ones (granny_clips.hpp).
///        Each message is one line: "clip 0x<token> (bank <id>): <fault>". The
///        first is also appended to last_status().
int malformed_clip_count();
const std::string& malformed_clip_message(int index);

/// @brief Replaces the loaded model's clips with @p model 's decoded ones
///        (ModelPreview::animClips and what goes with them), as
///        castlemist::render::set_model_clips does: a clip from an animation file or graph,
///        played on the model on show. Its bone tracks bind to this model's rig by name.
///        Nothing else of @p model is read, and the draws stay loaded. Stops playback and
///        selects no clip. Does nothing when no model is loaded.
void set_model_clips(const ModelPreview& model);

/// @brief Selects a clip. -1 = bind pose, which uploads an identity palette and
///        so leaves every vertex where the archive put it.
void set_animation(int clip_index);
int current_animation();
/// As castlemist::render::play_clip_run and clip_run.
void play_clip_run(const castlemist::render::ClipRun& run);
const castlemist::render::ClipRun& clip_run();

/// @brief Scrub to an absolute time in seconds. Wrapped into the clip's
///        duration at sample time, so a value past the end is not an error.
void set_anim_time(float seconds);
/// As castlemist::render::begin_pose_mix and its two companions.
void begin_pose_mix(castlemist::granny::PoseMixer::Clips clips,
                    std::shared_ptr<const std::vector<castlemist::extract::ClipVisTracks>> parts = {});
void set_pose_mix(const std::vector<castlemist::granny::MixLayer>& layers, float yaw_radians, float pitch_radians,
                  float roll_radians = 0.0f);
void end_pose_mix();
/// As castlemist::render::set_ground_offset: here only what effects leave behind goes along.
void set_ground_offset(float x, float y);
float anim_time();

/// @brief Advance `anim_time` from the frame clock inside render().
void set_playing(bool playing);
bool is_playing();

/// The model bent by hand (render/pose_view.h): one entry a bone, in place of the clip's pose until
/// the clip plays or another clip, moment or model is chosen. Empty: none.
void set_hand_pose(std::vector<castlemist::granny::PoseXform> pose);

/// How fast the clip and the effects play here, as render::set_playback_speed: 1 = as
/// authored, clamped 0.05..8, kept across models. This view's own.
void set_playback_speed(float factor);
float playback_speed();

/// Shows or hides the part made of the file's mesh @p slot (render::part_slot) whatever the
/// clip says, until reset_parts() or another model. The view only: a bake does not read it.
void set_part_shown(uint32_t slot, bool on);
void reset_parts();
/// The file's blend shapes, as render::has_clip_shapes and its companions: the clip moves them, a
/// held one stays. Not a character's: set_character_morphs.
bool has_clip_shapes();
void hold_shape(const std::string& name, float weight);
void release_shapes();
float shape_weight(const std::string& name);
/// The particle effects of the model on show, which @p model (the same file's preview) holds.
/// They play at the view's speed beside its clip, until another model loads.
/// @return false when there are none.
bool set_effects(const ModelPreview& model);
/// The model on show looks at the camera (render/aim_view.h), with the settings and what the
/// clips ask for of @p model (the same file's preview), until another model loads. @p at_once: the next
/// frame shows it done. set_look_at_camera() without a rig that can does nothing.
void set_aim_rig(const ModelPreview& model);
void set_look_at_camera(bool on, bool at_once = false);
/// The model on show stands on this ground (render/ground_view.h), when the game puts its feet there; a
/// character has its rig from load_character_rig(), any other model from set_aim_rig().
void set_ground(const castlemist::extract::SlopedGround& ground);
bool can_stand_on_ground();
void set_show_effects(bool on);   ///< on at first; hidden, they wait where they are
/// How many sprites the last frame drew.
size_t effect_sprites();
/// Where emitter @p emitter of the effects (in fxsim::make_input's order) spawns now, in model
/// space: on its bone as the clip poses it, else its bind-pose place. False without one.
bool effect_origin(size_t emitter, float out[3]);
/// The next frame can differ with nobody touching anything: the clip, live effects, or a shown
/// part whose material moves by the clock (scrolling water, a pulsing glow).
bool moves_by_itself();
/// 1 = the part is drawn now, 0 = the clip or the user hides it, or it is a far copy, which the user
/// can tick on (this view shows full detail else); -1 = never drawn here (no such mesh).
int part_state(uint32_t slot);

/// @brief Whether playback would actually change the picture.
///
/// True only when playing AND a clip is selected AND a rig resolved. Callers
/// driving a repaint timer should gate on this rather than ::is_playing: this
/// surface paints on the UI thread, so a repaint that cannot change anything
/// still costs a frame and makes the whole window feel unresponsive.
bool is_animating();

/// @brief How many of this model's draws the game would skin, i.e. carry both
///        blend weights and blend indices and resolved against the rig.
///        Zero on an unrigged model even when clips exist.
int skinned_draw_count();
/// @}

/// @brief Draws and presents one frame. Cheap no-op when no model is loaded.
void render();

/// @brief Renders until bgfx hands back the frame, and writes it to @p path as a
///        32-bit BMP. The headless check behind `GW2_GAMESHOT`.
/// @return False when the view is not initialised, no frame came back, or the file
///         could not be written in full (then it is removed).
bool save_screenshot(const char* path);

/// @brief Bakes every material of the currently loaded model (see set_model())
///        into a flat UV-space texture, using this view's own real GW2
///        shaders/programs/textures, and writes the result into `model`'s
///        matching material (correlated by `ModelMaterialCPU::index`, which
///        this view's geosets carry as the same MODL material index).
///
/// This is the one place this view touches a ModelPreview at all -- see the
/// file comment on why that is normally deliberately avoided. It exists
/// because the exporter needs GW2's real combined shader output as a portable
/// texture, and this view already draws that output correctly (verified
/// against real captures), where castlemist::render's own DXBC "Shader" mode
/// is a hand-translated reimplementation that does not always match it.
///
/// Renders each material's geometry with every position-related uniform
/// (World/View/WorldView/ViewProjection) forced to identity and each vertex's
/// own UV0 substituted for its position, so whatever the real pixel shader
/// computes lands at that UV's texel -- see material_bake.h (castlemist::render)
/// for the fuller rationale; this is the same technique, run through bgfx
/// instead of hand-built Direct3D 11 state.
///
/// Must be called on the UI thread (same constraint as every other entry
/// point here): it issues bgfx calls, including a few extra bgfx::frame()
/// calls per material to drive the (necessarily frame-delayed) texture
/// readback bgfx requires.
///
/// @param model Modified in place. Must be the SAME model currently loaded
///        here via set_model() -- the caller typically loads it into this
///        view specifically to bake it, then discards that load.
/// @return true if at least one material was baked.
bool bake_model_textures(ModelPreview& model);

/// @brief The light bake_model_atlas() bakes in.
enum class BakeLight {
    Game, ///< the light of the Game 1:1 view, baked in
    None, ///< the material's own colour, for an engine that lights it itself
};

/// @brief How bake_model_atlas() runs beside a window that stays alive.
struct BakeHost {
    /// Runs the piece on the window's thread, in the ViewScope of the surface that holds the
    /// model, and returns when it is done. False: it did not run and never will (the surface is
    /// gone), which ends the bake. Called from several threads.
    std::function<bool(const std::function<void()>&)> on_window;
    /// How many of the materials are done. Called from several threads.
    std::function<void(size_t done, size_t total)> progress;
    const std::atomic<bool>* cancel = nullptr;   ///< true stops the bake
};

/// @brief Like bake_model_textures(), but for materials whose own UVs have no
///        meaningful "flatten to one texture" reading -- a trim sheet tiled
///        far outside [0,1], reused (unwrapped once each) across many
///        unrelated parts of the mesh. bake_model_textures() rasterizes by
///        the mesh's OWN uv0, so on a trim-sheet material almost none of the
///        geometry lands inside the render target at all.
///
/// Generates a brand-new, non-overlapping UV layout per material with
/// xatlas (external/xatlas), one shared atlas texture per material combining
/// every geoset that uses it, and rasterizes the real GW2 shader output into
/// that new UV space instead -- the mesh's original uv0 is kept as a real
/// vertex attribute so the shader still samples the source trim sheet
/// correctly; only the OUTPUT position (and therefore where a texel lands in
/// the new atlas) changes. Replaces each affected ModelMeshCPU's vertices
/// (position/normal preserved, seams duplicated as xatlas requires; the
/// tangent frame rebuilt from the new UVs) and indices with the new
/// atlas-mapped geometry, each affected material's diffuseTex with the newly
/// baked texture, and its normalTex with the normal map re-expressed in that
/// new frame (render/detail/atlas_resample.h, bake_normal_map) -- unlike
/// bake_model_textures(), this changes exported topology, not just pixels.
/// Materials with no real shader available (see bake_model_textures's own
/// per-material fallback) are left completely untouched: original mesh,
/// original UVs, original texture.
///
/// @param model Modified in place, same calling convention as
///        bake_model_textures().
/// @param resolution Output atlas size in texels (one side; atlases are
///        square). A material whose unwrap does not fit -- xatlas splits into
///        more than one sub-atlas -- keeps only the first; see the .cpp.
/// @param onlyMaterials When non-null, bake only materials whose
///        ModelMaterialCPU::index is in this set -- everything else is left
///        completely untouched (original mesh, UVs, texture), exactly like a
///        material with no real shader available. Baking is a one-way trip
///        (see this function's own doc comment above), so the caller
///        (do_export_gltf_model_atlas, via show_bake_select_dialog) lets the
///        user opt specific materials out rather than forcing all-or-nothing.
///        Null (the default) bakes every material that can be.
///        BakeLight::Game's light falls as the model (view_turn()) and the lights (set_rig_turn())
///        are turned now.
/// @param light BakeLight::None leaves the light out; its glow, if any, becomes the
///        material's emissiveTex.
///        A material whose render fails keeps its own textures. A texture that no material uses
///        any more after the bake loses its pixels, so an export does not write it.
/// @param host Set: called on a thread of its own, it hands only its renders to the window's
///        thread and does the rest (nearly all the time) itself, on all cores. The result is the
///        same. Default: everything here, on the window's thread.
/// @return true if at least one material was baked. False when cancelled: @p model is then as
///         it was.
bool bake_model_atlas(ModelPreview& model, uint32_t resolution = 2048,
                      const std::set<uint32_t>* onlyMaterials = nullptr, BakeLight light = BakeLight::Game,
                      const BakeHost& host = {});

/// @name Riders
/// The people on the model, drawn beside it and in step with it, as castlemist/render/riders.h does
/// it for the other modes. They are no part of the model: no list, bake or export here knows them. A
/// new model takes them off.
/// @{
/// Null takes them off. False + @p error when the body could not be drawn.
bool set_riders(Gw2Dat& dat, std::shared_ptr<const castlemist::extract::RiderScene> scene, std::string& error);
bool has_riders();
/// A rider had no clip for what the model does in the last frame, and holds a pose.
bool rider_holds_pose();
/// @}

/// @brief Human-readable summary of the last load ("9 draws from 9 geosets"),
///        or the reason it failed. Shown in the UI's status text.
const std::string& last_status();

/// @name Views
///
/// Surfaces of their own for tool windows, as castlemist::render has them
/// (render/model_view.h). bgfx is one device per process, so they share it: each has
/// its own window and swap chain, model, character, camera and clip. Every function
/// above works on the current surface: the main one, unless a ViewScope is alive.
/// @{
struct View;

/// @brief A surface that draws in @p window, which must outlive it. initialize() must
///        have made the device. null + @p error when there is none, or too many views.
View* create_view(HWND window, std::string& error);
/// Frees the view's model and swap chain. Fine after shutdown(), and for null.
void destroy_view(View* view);

/// Makes @p view (null: the main surface) current for its lifetime. Nothing inside a
/// scope may run another window's code (no message loop).
class ViewScope {
public:
    explicit ViewScope(View* view);
    ~ViewScope();
    ViewScope(const ViewScope&) = delete;
    ViewScope& operator=(const ViewScope&) = delete;

private:
    View* previous_;
    bool switched_;
};

View* current_view();
int view_count();   ///< how many views are open, for tests
/// @}

} // namespace castlemist::gw2bgfxview

#endif // CASTLEMIST_GW2BGFX_VIEW_H
