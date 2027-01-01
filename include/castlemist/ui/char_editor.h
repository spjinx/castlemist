/// @file
/// @brief The Character Creation editor's controller: a playable race on the Game
///        1:1 surface, its clips, and what each equipment slot holds.
/// @ingroup ui
///
/// No Slint here: the shell's window (src/shell/tool_windows.cpp) and the
/// real-data render test drive this. It resolves what the user types or pastes
/// (char_editor_source.h) against the content map and our Composite parse
/// (ripper::load_composite), builds each armour piece's atlas with the Ripper's
/// own builder (ripper::build_armor_preview), and hands models to the surface
/// (gw2bgfx_view.h, character mode): the main one, or a view of the caller's own. The
/// editor never writes anything: the character export, dyes, VRChat and Ripper paths
/// are untouched.
///
/// After upstream castlemist's Character Creation editor (2d56a6f, 5028893,
/// f2aa4fe; Ridwan Hidayatullah, MIT); docs/research/character-editor.md.
///
/// UI thread only, the thread that owns the Gw2Dat and the surface.

#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "castlemist/character/look_store.h"
#include "castlemist/character/manifest.h"
#include "castlemist/extract/item_versions.h"
#include "castlemist/extract/model_types.h"
#include "castlemist/format/face_sliders.h"
#include "castlemist/format/infusions.h"
#include "castlemist/native/gw2dat.h"
#include "castlemist/ui/char_editor_source.h"

namespace castlemist::ripper {
struct AssemblyOptions;
}
namespace castlemist::extract { struct WornLive; struct WornMore; }
namespace castlemist::composite {
struct Composite;
struct CompositeFileData;
struct CompositeRace;
struct BlitRect;
}
namespace castlemist::gw2bgfxview {
struct View;
struct CharacterRig;
}

namespace castlemist::ui::char_editor {

/// A preview colour (0..255 per channel).
struct Rgb {
    uint8_t r = 255, g = 255, b = 255;
    bool operator==(const Rgb&) const = default;
};

/// Multiplies @p rgba's colour (not its alpha) by @p tint, in place: the preview
/// tint the editor gives a piece or the skin. White leaves it unchanged.
void tint_rgba(std::vector<uint8_t>& rgba, Rgb tint);

/// The ten playable race / gender names, in the Composite file's spelling.
bool is_playable_race(const std::string& composite_name);
/// A race's name for people: "HumanMale" is "Human Male".
std::string race_label(const std::string& composite_name);

/// A Composite FileData token's name ("chaintvabi"): 5 bits a letter, a = 1.
std::string token_name(uint64_t token);

/// Whether a fileId is a model (MODL) in the archive.
bool is_model_file(Gw2Dat& dat, uint32_t file);

struct WardrobePieces;   // char_wardrobe.h
struct LookChoices;      // char_random.h

/// What the user asked for in one slot.
struct SlotRequest {
    SourceKind kind = SourceKind::Skin;
    std::string text;
    int wield = 0;           ///< render::character::Wield
    std::string socket;      ///< "" = automatic
    std::string grip;        ///< "" = automatic
    bool item_pose = true;   ///< the item's own Drawn / Stowed clip
    uint64_t token = 0;      ///< of a model file: which of the race's pieces it is, where several share it
    uint32_t skin = 0;       ///< the skin it turned out to be: apply() writes it
    char version = 0;        ///< of a weapon with several versions, one of versions(); 0 = as it rests
    bool operator==(const SlotRequest&) const = default;
};

/// What Editor::composed() leaves out of the character on show. With it Editor::plan() makes the same one again.
struct Extras {
    std::map<Slot, SlotRequest> worn;   ///< how each weapon and the back item is worn; kind and text say nothing
    std::map<Slot, Rgb> colors;         ///< preview colours
    std::optional<Rgb> skin;
    std::map<Slot, uint32_t> head;      ///< hair or a face that is not the race's own: its model
    std::set<Slot> gone;                ///< with nothing at all, not even the underwear, hair or face of the race
    std::set<std::array<int64_t, 3>> hidden, shown;   ///< meshes, by hand: slot, model, mesh
    int weapon_set = 0;                 ///< the one in the hands; `worn` is of its weapons
    std::map<std::pair<int, Slot>, SlotRequest> put_by;   ///< how the weapons of the other sets are worn
};

/// A character's weapon sets: two on land, two under water. One of them is in its hands.
inline constexpr int kWeaponSets = 4;
inline bool is_water_set(int set) { return set >= 2; }
const char* weapon_set_label(int set);   ///< "Set 1", "Set 2", "Water 1", "Water 2"
/// The manifest's slot for what @p set has in @p slot: "WeaponA1", "WeaponB2", "WeaponAquaticA". A shield has a name
/// of the editor's own ("Shield", "ShieldB"). "" where the set has no such hand: water weapons take both.
std::string weapon_key(int set, Slot slot);
/// The way back; nullopt for what is no weapon.
std::optional<std::pair<int, Slot>> weapon_place(const std::string& key);
/// The set the game has in the hands: the first, or the second when only that one has weapons.
int worn_weapon_set(const castlemist::character::CharacterManifest& manifest);

/// The editor slot a ripped character's piece goes in ("Coat" -> Chest, "WeaponA1" ->
/// main hand, "Shield", ...); nullopt for what the editor leaves out (the aquatic helm and
/// weapons, the second weapon set, trinkets).
std::optional<Slot> slot_for_manifest(const std::string& manifest_slot);

class Editor {
public:
    /// @p view: the Game 1:1 view the character is built on (gw2bgfxview::create_view), null
    /// for the main one. It must outlive the editor's calls; every call makes it current.
    explicit Editor(Gw2Dat& dat, castlemist::gw2bgfxview::View* view = nullptr);
    ~Editor();

    /// The playable races of this archive's Composite file ("HumanFemale", ...).
    /// Empty (with last_error()) when the file does not parse.
    const std::vector<std::string>& races();

    /// Builds race @p index: its rig on the surface, its bare body (the base, which
    /// the hide list can take away), its first face and hair, their atlas painted as the
    /// Character Ripper paints a character with nothing on. Clears every slot.
    bool set_race(int index, std::string& error);
    /// The face, hair and colours set_race() gives race @p index.
    castlemist::ripper::AssemblyOptions first_look(int index) const;
    int race() const { return race_; }
    uint32_t rig_file() const;                ///< the race's skeleton, which its clips and its moves go by; 0 = no race
    /// The weapon type (cmap::SkinFacts::part) of what is in the main hand, else in the other one. Nothing for empty
    /// hands, for weapons on the back and for what is no weapon.
    std::optional<int> weapon_drawn() const;

    /// @name The same in steps, so that the slow one can leave the UI thread
    /// @{
    struct Plan;        ///< what to build: a race by hand, or a ripped character
    struct Groundwork;  ///< the race's rig, the character's skin and its parts, read and painted
    struct Change;
    /// The plan for set_race() and for load_manifest(); null + @p error without such a race.
    std::shared_ptr<const Plan> plan(int index, std::string& error);
    std::shared_ptr<const Plan> plan(const castlemist::character::CharacterManifest& manifest,
                                     const castlemist::ripper::AssemblyOptions& look, std::string& error,
                                     castlemist::character::WornOutfit outfit = {},
                                     std::shared_ptr<const Extras> extras = nullptr);
    /// Seconds of work. Any thread, with a Gw2Dat of its own; never null.
    static std::shared_ptr<Groundwork> prepare(Gw2Dat& dat, const Plan& plan);
    /// Puts it on the surface, in place of the character there. @p notes as load_manifest().
    /// A failed @p ground leaves that character as it is.
    bool build(const Plan& plan, Groundwork& ground, std::vector<std::string>& notes, std::string& error);
    /// build() a part at a time, so that the window's messages come in between: begin(), then
    /// put_next() until it is false. Nothing else may change the character meanwhile, and what the
    /// view shows is half done.
    bool begin(std::shared_ptr<const Plan> plan, Groundwork& ground, std::vector<std::string>& notes, std::string& error);
    bool put_next(std::vector<std::string>& notes);
    /// @}

    /// Builds a ripped character (the Character Ripper's manifest): its race, then each
    /// piece it wears in its slot by skin id, its model file when the skin finds none.
    /// Pieces wear their own dyes; @p look gives the head (its beard too), the body type, the
    /// face settings, the skin pattern and the colours. A helm that hides the hair hides it here.
    /// @p outfit goes on over them. @p notes gets one line per thing left out. False + @p error when the race fails.
    bool load_manifest(const castlemist::character::CharacterManifest& manifest,
                       const castlemist::ripper::AssemblyOptions& look, std::vector<std::string>& notes,
                       std::string& error, castlemist::character::WornOutfit outfit = {});
    /// Whether the surface still holds this editor's character: something else
    /// loading a model there (browsing the archive) ends it.
    bool live() const;

    /// @name Clips (the rig's)
    /// @{
    int clip_count() const;
    std::string clip_label(int clip) const;   ///< "3  walk (1.20 s)"
    void set_clip(int clip);                  ///< -1 = bind pose
    void set_playing(bool on);
    void set_speed(float speed);
    void seek(float seconds);
    std::string clip_name(int clip) const;    ///< as the archive has it
    float clip_duration(int clip) const;      ///< seconds
    uint64_t clip_token(int clip) const;      ///< the name as the game's files write it
    float clip_move_speed(int clip) const;    ///< inches a second over the ground, 0 = none stored
    /// What the character shows and starts with an emote and at its steps, as this view plays it.
    const std::shared_ptr<const castlemist::extract::WornMore>& worn_more() const { return worn_more_; }
    bool playing() const;
    float time() const;                       ///< the clip's clock; it runs on past the end of a loop
    /// @}

    /// The character on show for the Character Ripper's assembly (ripper/assemble.h): its race,
    /// face, hair and look, and what each slot holds as a manifest piece. Left out: a piece
    /// that is not one of the race's, preview colours, hidden meshes, hidden pieces and picked bones.
    /// The weapons are those in its hands, as the first set ("WeaponA1"), whichever set it is.
    /// With @p outfit it is for plan(): the armor under an outfit and the hidden pieces too, the outfit there, and
    /// the weapons of every set by weapon_key().
    void composed(castlemist::character::CharacterManifest& manifest, castlemist::ripper::AssemblyOptions& look,
                  castlemist::character::WornOutfit* outfit = nullptr) const;
    Extras extras() const;
    /// The Composite file, once races() has read it.
    std::shared_ptr<const castlemist::composite::Composite> composite_file() const { return comp_; }

    /// @name The face
    /// The game's own face sliders for this race and sex (ripper/face_morphs.h), at 0..1 with
    /// 0.5 the middle. A change shows at once.
    /// @{
    /// Null before a race is built, or when the archive has none for it.
    const castlemist::face::SliderSet* face_sliders() const { return sliders_ ? &*sliders_ : nullptr; }
    float face_slider(const std::string& name) const;
    void set_face_slider(const std::string& name, float position);
    /// Whether it moves anything on the face worn: a named character's face has nothing for it.
    bool face_slider_works(const castlemist::face::Slider& slider) const;
    /// Every slider back to the middle.
    void reset_face();
    /// @}

    /// @name Its meshes
    /// @{
    int draw_count() const;
    std::string draw_label(int draw) const;
    /// The editor hides the bare body under a worn piece, and the hair strands and the beard
    /// under a helm that covers them (never the scalp). hide_draw() overrules it: what the
    /// user hid stays hidden whatever is put on or taken off; what they showed under a piece
    /// stays shown until that piece comes off.
    bool draw_hidden(int draw) const;
    void hide_draw(int draw, bool hidden);
    void show_all_draws();
    /// Turns the character upside down, and back.
    void flip();
    /// The action point bones a socket item can hang from, and the item's own to hold it by.
    std::vector<std::string> socket_bones() const;
    std::vector<std::string> grip_bones(Slot slot) const;
    /// The versions of the weapon in @p slot, "Plain, Red, Green, Blue"; the first is the one that shows without a choice.
    /// Empty: it has one look, as nearly all.
    std::vector<castlemist::extract::ItemVersion> versions(Slot slot) const;
    /// What puts version @p letter of that weapon on: how it is worn stays, its skin too.
    SlotRequest with_version(Slot slot, char letter) const;
    /// @}

    /// @name Slots
    /// @{
    /// Resolves @p request and equips the first candidate. The candidates stay for
    /// step(). On failure the slot keeps what it had and @p error says why.
    bool apply(Slot slot, const SlotRequest& request, std::string& error);
    /// Equips the next (+1) or previous (-1) candidate: the last apply()'s, or the
    /// race's wardrobe for the slot when nothing was applied.
    bool step(Slot slot, int direction, std::string& error);
    void remove(Slot slot);
    /// What step() counts from: the slot's model; for Slot::Outfit every "model" of these three is an outfit's id.
    uint32_t stands_at(Slot slot) const;
    /// The model step() puts on, counted from @p from; 0 when there is nothing to step through.
    uint32_t next(Slot slot, int direction, uint32_t from);
    /// step() to that model.
    bool step_to(Slot slot, uint32_t model, std::string& error);

    /// @name The slow half of a slot's change, so that it can leave the UI thread
    /// apply(), step_to() and remove() read the new piece's model and paint its texture: tenths of
    /// a second. want_*() lists what they will read, read() reads it, and stock() gives it to the
    /// next call. What is missing, or is not what the call needs after all, is read then.
    /// @{
    struct Wanted;
    struct Stock;
    /// Null + @p error when @p request finds no model.
    std::shared_ptr<const Wanted> want_apply(Slot slot, const SlotRequest& request, std::string& error) const;
    std::shared_ptr<const Wanted> want_model(Slot slot, uint32_t model) const;
    std::shared_ptr<const Wanted> want_remove(Slot slot) const;
    /// Any thread, with a Gw2Dat of its own; never null.
    static std::shared_ptr<Stock> read(Gw2Dat& dat, const Wanted& wanted);
    void stock(std::shared_ptr<Stock> parts);
    /// Whether @p parts still go with the rest of the head: a hair's skin is painted with the face
    /// worn when it was asked for, and a face's with the hair.
    bool fits(const Stock& parts) const;
    /// Parts read by the calls themselves so far: none of them was in stock.
    int read_late() const { return read_late_; }
    /// @}
    uint32_t equipped(Slot slot) const;  ///< model fileId, 0 = empty; for an outfit its coat's

    /// @name An outfit
    /// Slot::Outfit dresses the whole character, over the armor: the armor's slots keep what they
    /// hold, hidden, and show it again when the outfit comes off. Weapons and the back item stay.
    /// @{
    uint32_t outfit() const { return outfit_id_; }   ///< its id; 0 = none, or a coat put on by model file
    /// Whether the outfit worn brings a hat, helm or mask of its own.
    bool outfit_has_helm() const;
    /// Hides it, as the game can: the head is bare. Kept for the next outfit.
    void show_outfit_helm(bool on);
    bool outfit_helm_shown() const { return outfit_helm_; }
    /// The outfit is on and not hidden: it is what is seen, not the armor.
    bool outfit_seen() const { return equipped(Slot::Outfit) != 0 && piece_shown(Slot::Outfit); }
    /// The model file seen on @p slot: the outfit's where it is on; 0 = bare.
    uint32_t seen_model(Slot slot) const;
    /// @}

    /// @name Hidden pieces
    /// The game's boxes in the wardrobe: the slot keeps what it holds, but nobody sees it, here or in what
    /// composed() gives the exports. Without the outfit the armor under it shows. Another piece in the slot is seen.
    /// @{
    static bool can_hide(Slot slot);   ///< not the chest, the legs, the boots, the hair and the face
    bool piece_shown(Slot slot) const { return !hidden_.count((int)slot); }
    void show_piece(Slot slot, bool on);
    /// @}
    /// @name Weapon sets
    /// The main hand, the off hand and the shield hold one set; the others wait, as they are. Which one is in the
    /// hands is no step for undo: only what a set holds is.
    /// @{
    int weapon_set() const;
    bool weapon_set_filled(int set) const;
    /// What puts @p set in the hands. Null when it is there already.
    std::shared_ptr<const Change> plan_weapon_set(int set) const;
    /// What was asked for in @p slot of @p set; null when nothing was, or it is empty.
    const SlotRequest* weapon_request(int set, Slot slot) const;
    /// The game's rule for two hands, after @p slot got a weapon: one that needs both leaves no room for another, and
    /// the left hand has a weapon or a shield. Takes off what has no room; its slots.
    std::vector<Slot> make_room(Slot slot);
    /// @}
    const std::vector<uint32_t>& candidates(Slot slot) const;
    /// The race's Composite pieces for @p slot, first-seen order, no repeats. Slot::Outfit: outfit ids, in order.
    std::vector<uint32_t> wardrobe(Slot slot);
    /// What the race, and any race, has a model for: what a skin must be one of.
    WardrobePieces pieces() const;
    /// "2596928" plus, for a Composite piece, its token name.
    std::string model_label(uint32_t model) const;
    /// How the slot's model was found ("skin link: skin 10702 -> its model").
    std::string note(Slot slot) const;
    /// @}

    /// @name The infusion
    /// One at a time, on the body and what is worn on it; not on weapons and back items.
    /// @{
    uint32_t infusion() const { return infusion_; }   ///< its item id; 0 = none
    /// What item @p id does to @p race ("CharrMale"); null when it is no infusion. A second of work
    /// the first time for an archive. Any thread, with a Gw2Dat of its own.
    static std::shared_ptr<const castlemist::infusion::Effects> read_infusion(Gw2Dat& dat, uint32_t id, const std::string& race);
    /// Takes @p effects (null: none) of item @p id for the pieces from now on; infuse_next() puts it on
    /// those there already, one at a time, until it is false. @p error: why one stayed as it was.
    void set_infusion(uint32_t id, std::shared_ptr<const castlemist::infusion::Effects> effects);
    bool infuse_next(std::string& error);
    /// @}

    /// @name The guild emblem
    /// On every worn piece that has a place for one.
    /// @{
    using EmblemPicture = std::shared_ptr<const std::vector<uint8_t>>;
    const castlemist::character::GuildEmblem& emblem() const { return emblem_; }
    /// Its picture (ripper::emblem_picture()); null: none is on.
    const EmblemPicture& emblem_picture() const { return emblem_picture_; }
    /// Something it wears has a place for one.
    bool takes_emblem() const;
    /// @p picture: ripper::emblem_picture() of @p e; null takes it off.
    void set_emblem(const castlemist::character::GuildEmblem& e, EmblemPicture picture);
    /// @}

    /// @name Several changes at once
    /// A random pick (char_random.h) dresses the whole character or gives it another look. Read on a worker
    /// like the build, put on a part at a time, one atlas at the end. What it does not name stays.
    /// @{
    struct Picks {
        /// Skin ids by slot, in the order to try them: one that does not load, or lacks a texture, is passed
        /// over. An empty list empties the slot. A piece takes the dyes its slot has now.
        std::map<Slot, std::vector<uint32_t>> skins;
        std::vector<uint32_t> outfits;   ///< the same for the outfit; empty: it stays as it is
        std::vector<castlemist::character::CharacterLook> looks;   ///< the same for the head, the colours and the body type
        std::optional<std::array<uint32_t, 4>> dyes;   ///< dye colour ids by channel, for the armor or the outfit seen
        /// The very dyes of armor pieces and the back item, and of the outfit's pieces (char_dyes.h). A slot that has
        /// another piece by the time they go on stays as it is.
        std::map<Slot, std::vector<castlemist::character::ManifestDye>> slot_dyes, outfit_dyes;
    };
    /// Null + @p error when nothing of @p picks can be done. Reads the content map.
    std::shared_ptr<const Change> plan_change(const Picks& picks, std::string& error) const;
    /// The slow half. Any thread, with a Gw2Dat of its own; never null. @p stop ends it early.
    static std::shared_ptr<Stock> read(Gw2Dat& dat, const Change& change, const std::atomic<bool>* stop = nullptr);
    /// Starts to put it on; then change_next() until it is false. Nothing else may change the character
    /// meanwhile, and what the view shows is half done.
    void begin_change(std::shared_ptr<const Change> change, std::shared_ptr<Stock> parts);
    /// @p error gets a line for each slot no pick went on for: it is as it was before.
    bool change_next(std::string& error);
    /// The slots @p change touches. Its look: Slot::Face and Slot::Hair.
    static std::vector<Slot> touched(const Change& change);
    /// What the race's own character creator offers. Reads the content map.
    LookChoices look_choices() const;
    /// Picks passed over so far.
    int passed_over() const { return passed_over_; }
    /// What was asked for in @p slot; null when nothing was.
    const SlotRequest* request(Slot slot) const;
    /// @}

    /// @name The character as a state, for undo and redo (char_history.h)
    /// @{
    /// Everything a person can change on it, as numbers and names: a few KB, no models and no pictures. Never
    /// changes. Not in it: the camera, the clip and the pose.
    struct State;
    std::shared_ptr<const State> state() const;
    /// Whether two are the same character. @p to_the_letter: also what the window says of it (notes, what < and >
    /// go through, how a piece was asked for).
    static bool same(const State& a, const State& b, bool to_the_letter = false);
    /// What a person did between the two, for "Undo: Chest armor".
    std::string what_changed(const State& before, const State& after) const;
    /// What makes the character @p to again: only what differs is read and put on. Null when it is of another race.
    std::shared_ptr<const Change> plan_state(std::shared_ptr<const State> to) const;
    /// Whether @p change reads files; else read() has nothing to do.
    static bool reads(const Change& change);
    /// Whether @p to first needs its race built with nothing on (plan_bare()), and then plan_state().
    bool needs_build(const State& to) const;
    std::shared_ptr<const Plan> plan_bare(const State& to, std::string& error);
    /// @}

    /// @name Preview colours (never exported)
    /// @{
    bool set_piece_color(Slot slot, std::optional<Rgb> color, std::string& error);
    std::optional<Rgb> piece_color(Slot slot) const;
    void set_skin_tone(std::optional<Rgb> tone);
    std::optional<Rgb> skin_tone() const { return skin_; }
    /// @}

    /// The status line for @p slot: draws, skipped, missing textures and the bone pairing.
    std::string status(Slot slot) const;

private:
    struct Piece;
    /// The character's head and colours; a race built by hand has its palettes' first ones.
    struct Look {
        int face = 0, hair = 0, ears = 0, beard = -1;
        std::optional<castlemist::character::DyeShift> skin, hair1, hair2;
        int skin_style = 0;   // which bare body
    };
    /// The character's atlas with nothing worn, as the Ripper paints it: the skin pattern, the
    /// eye colour, the beard and the hair on the skin. The parts it already shows are not painted again.
    struct Bare {
        ModelTextureCPU diffuse, normal;
        std::optional<ModelTextureCPU> glow;   // the skin pattern's, when it glows
        std::map<int, uint32_t> models;   // by slot
        std::array<float, 3> centre{};    // of the whole character, standing
        float radius = 0.0f;
    };
    struct Head;   // a Bare to paint for another hair or face
    struct Rest;   // what is left of a build
    struct Held;   // what a slot has, enough to put it back
    struct Try;    // a pick for a slot
    struct Bag;    // which weapon set is in the hands, and what the others hold
    struct OutfitTry;
    struct LookTry;
    struct Going;  // a change being put on
    struct Want;   // a model to read, and as what
    struct Part;   // it, read
    /// What decides how a part is read and painted.
    struct Dress {
        int race = -1;
        std::optional<Look> look;
        std::map<int, std::vector<castlemist::character::ManifestDye>> dyes;   // by slot
        std::set<uint32_t> underwear;   // the race's
        std::map<int, uint32_t> skins;  // by slot, where it is known: two skins can share a piece, one with sparks and one without
    };
    Dress dress() const;
    std::set<uint32_t> underwear_of(int race) const;
    uint32_t underwear_under(Slot slot) const;
    static Look look_of(const castlemist::ripper::AssemblyOptions& look);
    Want want(const Dress& dress, int slot, uint32_t model, uint64_t token = 0) const;
    void want_piece(Wanted& into, const Dress& dress, int slot, uint32_t model, uint64_t token = 0) const;   // and its overlap mesh
    static uint64_t skin_piece(Slot slot, const Resolution& r);
    uint64_t piece_token(int race, Slot slot, const Resolution& r, uint64_t said) const;
    struct Garment;   // a piece of an outfit
    std::vector<Garment> garments(int race, uint32_t outfit, uint32_t coat,
                                  const castlemist::character::WornOutfit* dyed = nullptr) const;
    void want_garments(Wanted& into, Dress dress, const std::vector<Garment>& set) const;
    bool wear_garments(uint32_t outfit, const std::vector<Garment>& set, std::string& error);
    using Parts = std::map<int, const Piece*>;
    Parts parts() const;
    std::vector<int> worn(const Parts& parts) const;
    bool covers(int by, const Piece& piece, int body) const;
    bool shows(const Parts& parts, int slot) const;
    void want_plan(Plan& plan) const;
    Held held(int slot) const;
    Try to_put_back(int slot) const;
    std::vector<int> skin_coloured() const;   // the pieces worn whose colour is, in part, the skin's
    OutfitTry outfit_now() const;
    std::vector<Garment> garments_now() const;
    void put_rest(const State& to);
    static const Held* held_in(const State& state, int slot);   // null: nothing on
    static bool same_piece(int slot, const Held* a, const Held* b);
    static bool same_garments(const State& a, const State& b, bool dyes);
    static std::map<int, Held> weapons_in(const State& state, int set);
    static bool same_weapons(const State& a, const State& b, int set);
    static State with_set(const State& state, int set);   // the same character, that set in its hands
    static int set_to_show(const State& from, const State& to);   // from's, or the one with the change
    void swap_sets(int set);
    void bag_piece(int set, Slot slot, const castlemist::character::ManifestPiece& piece, std::vector<std::string>& notes);
    Try in_dyes(int slot, const std::optional<std::vector<castlemist::character::ManifestDye>>& dyes) const;
    std::shared_ptr<const Change> dyes_now(const Change& planned) const;
    std::vector<castlemist::character::ManifestDye> dyes_on(int slot, uint32_t model, uint64_t token,
                                                            const std::vector<castlemist::character::ManifestDye>& dyes) const;
    std::vector<castlemist::character::ManifestDye> present_dyes(int slot) const;
    LookTry look_try(castlemist::ripper::AssemblyOptions options, std::map<int, uint32_t> models) const;
    bool put_try(int slot, const Try& pick, std::string& error);
    bool put_outfit(const OutfitTry& pick, std::string& error);
    void put_look(const LookTry& look, std::optional<Bare> bare);
    bool whole(int slot) const;
    /// The bare race: slot and token, in the order they go on.
    std::vector<std::pair<int, uint64_t>> race_parts(int race, const std::optional<Look>& look, bool beard) const;
    std::shared_ptr<Part> take(const Want& want);
    static std::shared_ptr<Part> read_part(Gw2Dat& dat, const Want& want);
    static std::shared_ptr<const castlemist::extract::WornLive> read_live(Gw2Dat& dat, const Want& want);
    std::shared_ptr<const Head> head_with(int slot, uint32_t model) const;
    static std::optional<Bare> paint_head(const Head& head);
    std::optional<Bare> take_head(const Head& head);
    std::vector<uint32_t> step_list(Slot slot);
    using DrawKey = std::array<int64_t, 3>;   // slot, model, mesh
    DrawKey draw_key(int draw) const;
    bool covered(int draw) const;
    void refresh_hidden();
    void put_piece(const castlemist::character::ManifestPiece& piece, std::vector<std::string>& notes);
    bool in_bare(int slot, const Piece& piece) const;
    static std::optional<Bare> paint_bare(const std::string& dat_path, const castlemist::character::CharacterManifest& manifest,
                                          const castlemist::ripper::AssemblyOptions& look);
    std::vector<castlemist::character::ManifestDye> dyes_for(const Dress& dress, int slot, uint32_t model) const;
    void equip_overlap(int slot);
    void take_off(int slot);
    int face_index() const;
    void shape_body();
    std::vector<castlemist::composite::BlitRect> face_rects(int race, uint32_t model) const;
    bool equip_model(int slot, uint32_t model, std::string& error, uint64_t token = 0);
    std::optional<Rgb> tint_for(int slot) const;
    void compose(const Parts& parts, std::optional<ModelTextureCPU>& diffuse,
                 std::optional<ModelTextureCPU>& normal) const;
    void refresh_atlases();
    void share_atlas(const ModelTextureCPU* diffuse, const ModelTextureCPU* normal);
    void share_glow() const;   // the skin pattern's glow, out under what is worn
    bool load_composite(std::string& error);
    std::vector<uint32_t> race_models(int race, uint64_t token, int slot) const;
    std::vector<const castlemist::composite::CompositeRace*> piece_sources(int race) const;
    uint64_t token_of(uint32_t model, int slot) const;
    const castlemist::composite::CompositeFileData* file_data(int race, uint64_t token, uint32_t model) const;
    uint32_t hides(const Piece& piece) const;
    std::vector<size_t> own_places(const Piece& piece) const;
    uint32_t overlap_model(int race, uint64_t token, uint32_t model) const;
    Lookups lookups(int race) const;

    Gw2Dat& dat_;
    castlemist::gw2bgfxview::View* view_ = nullptr;
    std::shared_ptr<const castlemist::ripper::AssemblyOptions> look_options_;   // the plan's
    std::shared_ptr<const castlemist::composite::Composite> comp_;
    std::shared_ptr<const ModelPreview> joints_;                // the race's rig, its joints alone
    std::optional<castlemist::face::SliderSet> sliders_;        // the race's
    std::map<std::string, float> slider_values_;                // the ones not in the middle
    std::vector<std::string> races_;
    std::vector<int> race_index_;   // races_[i] -> Composite::races index
    int race_ = -1;
    std::map<int, SlotRequest> requests_;
    std::map<int, std::vector<uint32_t>> candidates_;
    std::map<int, std::string> notes_;
    std::map<int, std::unique_ptr<Piece>> pieces_;  // by slot (base parts: 100 + k)
    std::map<int, Rgb> colors_;
    std::optional<Rgb> skin_;
    std::optional<Look> look_;
    std::optional<Bare> bare_;           // the build's, then the last hair's or face's
    std::unique_ptr<Rest> rest_;         // between begin() and the last put_next()
    std::set<DrawKey> hidden_by_hand_, shown_by_hand_;
    std::map<int, std::vector<castlemist::character::ManifestDye>> piece_dyes_;   // by slot, load_manifest's
    uint32_t outfit_id_ = 0;
    bool outfit_helm_ = true;
    std::set<int> hidden_;     // the slots whose piece is not seen
    uint32_t dyed_back_ = 0;   // the back item's skin piece_dyes_ is for; another gets its own dyes
    std::map<uint32_t, std::string> names_;   // Composite piece model -> token name
    std::map<uint32_t, uint32_t> hides_;      // Composite piece model -> its hideFlags
    std::map<uint32_t, uint8_t> types_;       // Composite piece model -> its FileData type
    std::map<uint32_t, uint32_t> overlaps_;   // Composite piece model -> its overlap mesh
    std::string last_error_;
    bool rebuilding_ = false;            // set_race: the bare atlas shows every part
    bool atlas_later_ = false;           // build: one atlas at the end, not one per part
    int read_late_ = 0;
    uint32_t infusion_ = 0;
    std::shared_ptr<const castlemist::infusion::Effects> effects_;   // the infusion's, for this race
    std::shared_ptr<const castlemist::extract::WornMore> worn_more_;
    std::vector<int> to_infuse_;         // the slots set_infusion() has still to do
    castlemist::character::GuildEmblem emblem_;
    EmblemPicture emblem_picture_;
    std::shared_ptr<Stock> stock_;       // stock()'s, until the next one
    std::set<uint32_t> undergarments_;   // the race's undergarment models
    std::unique_ptr<Going> going_;       // between begin_change() and the last change_next()
    int passed_over_ = 0;
    std::unique_ptr<Bag> bag_;
    std::array<float, 4> bounds_{};      // the centre and the size the view was told
};

} // namespace castlemist::ui::char_editor
