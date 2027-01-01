#ifndef CONTENT_MAP_H
#define CONTENT_MAP_H

// Offline chat-link id -> dat asset map, built from the GW2 content datastore
// (cntc / PackContent packfiles). A chat link carries a game/API id (item id,
// skin id, ...); the .dat addresses assets by fileId. The content datastore
// bridges the two: each content object has a contentType (item = 35) at +16, its
// API / chat-link "dataId" at +40 (+20 is an internal uid, NOT the chat-link id),
// and its asset references in slots recorded by the pack's `fileIndices` fixup
// table. Each slot holds an index into the datastore's single shared fileRefs
// table (carried by one pack), which decodes to the real fileId. Verified against
// a live Gw2.dat + the GW2 API: item 76158 / skin 6506 (Astralaria) -> icon
// 1200325, skin model 1200313.
//
// build() parses every cntc pack once into an in-memory (contentType,id)->fileId
// table; resolve() answers lookups. The table can be cached to disk so it only
// has to be built once per game version.

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "castlemist/native/gw2dat.h"

namespace castlemist::cmap {

/// GW2 Content::CONTENT_TYPE_* values (from the client, IDA-verified). The map
/// stores every type it sees; these are the ones the chat link decoder maps.
constexpr uint32_t CONTENT_TYPE_ITEM = 35;
constexpr uint32_t CONTENT_TYPE_OUTFIT = 51;
constexpr uint32_t CONTENT_TYPE_SKIN = 66;
constexpr uint32_t CONTENT_TYPE_CREATURE = 67;     // an NPC, a pet, an enemy
constexpr uint32_t CONTENT_TYPE_CONTAINER = 240;   // a container item's contents list
constexpr uint32_t CONTENT_TYPE_MOUNT_SKIN = 302;  // dataId = /v2/mounts/skins id

/// The chat link header byte -> content type it resolves against (0 = unmapped).
uint32_t content_type_for_header(uint8_t header);

/// What the outside world calls a content type: a label, the public GW2 API
/// endpoint its dataIds are ids of (/v2/<api>, no key needed), and the chat
/// link header for one of them (0 = the game has no chat link for it).
struct ContentKind {
    const char* name;
    const char* api;
    uint8_t chat_header;
};

/// The kind for `content_type`, nullptr for types whose dataId isn't known to
/// be an API id.
const ContentKind* content_kind(uint32_t content_type);

struct TextSource;

bool built();
size_t size();  // number of (type,id) entries currently held
void clear();

/// Parse the supplied cntc entries (raw MftData, copied by the caller so this is
/// safe on a background thread) and build the map. `dat_path` is the archive the
/// entries live in. `file_ids[i]` is entry i's fileId (any of them; 0 = unknown) --
/// cross-pack links address packs by fileId order, so item_links() needs these.
/// `progress(done,total)` is called after each pack. Returns the number of
/// (type,id) entries collected. Adds to whatever is already loaded. With `texts`
/// (content_text_names.h) it also reads the names in the game's own text.
size_t build(const std::string& dat_path, const std::vector<MftData>& cntc_entries,
             const std::vector<uint32_t>& file_ids,
             const std::function<void(size_t done, size_t total)>& progress, const TextSource* texts = nullptr);

/// One already-decompressed cntc pack, for build_from_packs().
struct PackBytes {
    uint32_t base_id = 0;
    uint32_t file_id = 0;
    std::vector<uint8_t> bytes;
};

/// build() over already-decompressed cntc packs.
size_t build_from_packs(const std::vector<PackBytes>& packs);

/// All asset fileIds a content object references, in object order (item: icon;
/// skin/outfit: model first, then icon/variants). Keyed by dataId. Empty = not found.
/// The caller classifies each fileId (texture/model/audio) via the dat/index.
const std::vector<uint32_t>& resolve_all(uint32_t content_type, uint32_t id);

/// One appearance object an item grants: a skin, mount skin or outfit (`type` is
/// its CONTENT_TYPE_*, `id` its dataId -- look its assets up with resolve_all()).
/// `via_item` is the item inside a container it came from, 0 if direct.
struct ContentLink {
    uint32_t type = 0;
    uint32_t id = 0;
    uint32_t via_item = 0;
};

/// What an item grants, in field order: its own skin (weapons/armor/backs), an
/// unlock consumable's skin / mount skin / outfit, and for a container the skins
/// of the items inside it (at most 1024: the largest box of the live game holds 108).
/// Empty if none/unknown. Part of the disk cache.
const std::vector<ContentLink>& item_links(uint32_t item_id);

/// A skin's composite appearance token from its appearance block,
/// the key into the Composite file's per-race armor entries (composite.h).
/// 0 when the skin is unknown or carries none. Part of the disk cache.
uint64_t skin_token(uint32_t skin_id);

/// What a skin's record says it is (docs/research/gw2-armor-skins-and-dyes.md, section 1).
struct SkinFacts {
    static constexpr uint8_t kArmor = 0, kBack = 2, kTool = 9, kWeapon = 24;   ///< type
    static constexpr uint8_t kUnknown = 0xFF;
    uint8_t type = kUnknown;
    /// Armor: 0 coat, 1 leggings, 2 gloves, 3 helm, 4 breather, 5 boots, 6 shoulders. Weapon:
    /// 0 sword, 1 hammer, 2 longbow, 3 short bow, 4 axe, 5 dagger, 6 greatsword, 7 mace,
    /// 8 pistol, 10 rifle, 11 scepter, 12 staff, 13 focus, 14 torch, 15 warhorn, 16 shield,
    /// 17 and 18 bundles, 19 spear, 20 harpoon gun, 21 trident; the rest are what only NPCs hold.
    /// Back item: how it is worn; see kOnBodyBones.
    uint8_t part = kUnknown;
    static constexpr uint8_t kOnBodyBones = 2;   ///< in a back item's `part`: it moves with the body's own bones, as a cape
    uint8_t weight = kUnknown;   ///< armor: 0 clothing, 1 light, 2 medium, 3 heavy
    uint8_t place = 0;           ///< weapon: where it hangs when put away, by the client's number (extract/weapon_place.h);
                                 ///< 0 = as its type. Eight skins of the live game name one.
    bool operator==(const SkinFacts&) const = default;
};
/// Every skin's, by skin id. Part of the disk cache.
const std::unordered_map<uint32_t, SkinFacts>& skin_facts();

/// The sound script (AMSP) a record names as its own, 0 = none: a skin's (what a weapon plays when it is drawn and
/// put away), a creature's, a mount skin's. Part of the disk cache. docs/research/gw2-engine-character-effects.md.
uint32_t own_sound(uint32_t content_type, uint32_t id);
/// The script of the skins, creatures and mount skins that name @p file among their files. Where they differ:
/// the one most of them name, then the lowest id.
struct ModelSound {
    uint32_t script = 0;         ///< 0: none names one
    uint32_t content_type = 0;   ///< whose it is
    bool operator==(const ModelSound&) const = default;
};
ModelSound sound_of_model(uint32_t file);

/// What the dat says about one armor skin (cntc type 66 whose skin type at +128 is 0).
/// Measured 2026-12-19 (docs/research/gw2-armor-skins-and-dyes.md): the appearance block the
/// +136 pointer names holds the token (+0), four default-dye colour pointers (+8..+32), the
/// slot (+48) and the weight class (+52). Part of the disk cache.
struct ArmorSkinFacts {
    static constexpr uint8_t kUnknown = 0xFF;
    uint32_t skin_id = 0;
    uint8_t slot = kUnknown;    ///< 0 Coat, 1 Leggings, 2 Gloves, 3 Helm, 4 HelmAquatic, 5 Boots, 6 Shoulders
    uint8_t weight = kUnknown;  ///< 0 Clothing, 1 Light, 2 Medium, 3 Heavy
    uint64_t token = 0;         ///< as skin_token(); 0 = none (no model)
    std::array<uint32_t, 4> default_dyes{};  ///< dye colour ids (/v2/colors), 0 = none
    uint32_t sibling = 0;       ///< uid of the type-378 record shared by the same piece in other weights, 0 = none
    /// The races that may wear it (skin +84, measured 2026-12-21 on the cultural sets): bits
    /// kRaceAsura.. below; 0 = every race.
    uint8_t races = 0;
};
constexpr uint8_t kRaceAsura = 4, kRaceCharr = 8, kRaceHuman = 16, kRaceNorn = 32, kRaceSylvari = 64;

/// Every armor skin, by skin id. Empty without a map.
const std::vector<ArmorSkinFacts>& armor_skins();
/// One armor skin's facts, nullptr when `skin_id` is not an armor skin.
const ArmorSkinFacts* armor_skin(uint32_t skin_id);

/// The armor skins that outfits (type 51) point at, sorted: an outfit's own pieces, which
/// are not wardrobe armor. Part of the disk cache.
const std::vector<uint32_t>& outfit_skins();

/// A content-reference list (cntc type 317) that names at least three armor skins: its
/// 16-byte GUID and those skins in list order. What the game uses them for is not proven.
struct SkinList {
    std::array<uint8_t, 16> guid{};
    std::vector<uint32_t> skins;
};
/// By GUID. Part of the disk cache.
const std::vector<SkinList>& skin_lists();

/// The armor skins an achievement leads to through its reward items (achievement -> item ->
/// [container or item -> item] -> skin, at most four pointers), sorted. Only achievements
/// that reach 3..kMaxAchievementSkins armor skins are kept: the ones that reach more are
/// wardrobe-wide unlock lists, not sets.
struct AchievementSkins {
    uint32_t achievement = 0;
    std::vector<uint32_t> skins;
};
constexpr size_t kMaxAchievementSkins = 36;
/// By achievement id. Part of the disk cache.
const std::vector<AchievementSkins>& achievement_skins();

/// A colour's shift for one material, in the units the GW2 API uses for dyes
/// (/v2/colors cloth/leather/...): brightness -128..127, contrast/saturation/
/// lightness as multipliers, hue in degrees. Stored as floats x128 (+128 for
/// brightness) in the colour object.
struct ColorShift {
    float brightness = 0, contrast = 1, hue = 0, saturation = 1, lightness = 1;
};

/// A colour content object (cntc type 9; dye colours are the API /v2/colors
/// ids): its per-material shifts in stored order (cloth, leather, metal, fur
/// for a dye; one entry for most character-creator colours).
struct PaletteColor {
    uint32_t id = 0;
    std::vector<ColorShift> materials;
};

/// A colour palette (cntc type 147), e.g. a race's skin or hair colours in the
/// character creator. `base` is the RGB the palette's shifts are calibrated
/// against -- the colour a texture tinted by it is authored in.
struct Palette {
    uint32_t id = 0;
    std::array<uint8_t, 3> base{};
    std::vector<PaletteColor> colors;
};

/// The dye a back item wears by itself in one channel (0-3), with that colour's
/// shift for the channel's material: 1 cloth, 2 leather, 3 metal, 4 fur (0 = not
/// said, taken as cloth).
struct BackDye {
    uint32_t slot = 0, color_id = 0, material = 0;
    ColorShift shift;
};

/// The back item's own dyes, by channel; a channel that takes no dye has no entry.
/// Empty when the skin is no back item or takes no dye. The API has none of this:
/// /v2/skins gives no dye_slots for backs. Part of the disk cache.
const std::vector<BackDye>& back_dyes(uint32_t skin_id);

/// One model of a back item, with the race and sex the skin says it is for. race: 0 Asura,
/// 1 Charr, 2 Human, 3 Norn, 4 Sylvari. sex: 0 male, 1 female, 3 either.
struct BackModel {
    uint32_t race = 0, sex = 0, file = 0;
};

/// The back item's models by race and sex, in stored order (which says nothing: read the
/// tags). Empty when the skin is no back item or lists none. Part of the disk cache.
const std::vector<BackModel>& back_models(uint32_t skin_id);

/// The model in `models` for a Composite race name ("NornFemale"): the one tagged with that
/// race and sex, else that race and "either", else that race's other sex. 0 = none for the race.
uint32_t pick_back_model(const std::vector<BackModel>& models, std::string_view race_key);

/// pick_back_model() over back_models(skin_id).
uint32_t back_model(uint32_t skin_id, std::string_view race_key);

/// Whether the game puts a back item on the body's own bones (true) or hangs it from the back (false): what
/// skin @p skin_id says, or, for 0, what the skins with model @p file say. Nothing when they do not say.
std::optional<bool> back_on_body(uint32_t skin_id, uint32_t file);

/// What a weapon's skin says of it, found the same way: its type (SkinFacts::part) and its place.
std::optional<SkinFacts> weapon_facts(uint32_t skin_id, uint32_t file);

/// The armor skins an outfit is made of, in record order: a coat (most cover the whole body)
/// and a helm, or up to five pieces. Each has its own skin_token(), skin_facts() and
/// outfit_dyes(). Empty when the outfit is unknown or names none. Part of the disk cache.
const std::vector<uint32_t>& outfit_skins(uint32_t outfit_id);
/// Every outfit that names a skin, by outfit id.
const std::unordered_map<uint32_t, std::vector<uint32_t>>& outfits();

/// The dye a skin wears by itself in one channel (0-3), with that colour's shift for cloth,
/// leather, metal and fur: which one counts is up to the race's piece (its dyeFlags).
struct SkinDye {
    uint32_t slot = 0, color_id = 0;
    std::array<ColorShift, 4> shifts;
};
/// The own dyes of a skin that is part of an outfit, by channel. Empty for any other skin.
/// Part of the disk cache.
const std::vector<SkinDye>& outfit_dyes(uint32_t skin_id);

/// One thing an armor skin hangs on whoever wears it, or does to its own piece: sparks at the wrists, wings in a
/// fight (docs/research/gw2-engine-body-and-gear.md, section 5).
struct ArmorEffect {
    /// Bits of `when`; none = always.
    static constexpr uint8_t kInCombat = 1, kOutOfCombat = 2, kOnce = 4;
    uint8_t when = 0;
    uint32_t file = 0;          ///< the model; 0: the piece's own glow changes to `glow` instead
    uint64_t at = 0, clip = 0;  ///< token64: the body's bone it hangs on, and its clip
    float scale = 1, speed = 1;
    uint32_t glow = 0;          ///< without a model: ARGB
    bool operator==(const ArmorEffect&) const = default;
};
/// What armor skin @p skin_id shows, in the skin's own order; empty for most. Its sounds are left out. Part of the
/// disk cache.
const std::vector<ArmorEffect>& armor_effects(uint32_t skin_id);
/// The same by a skin's token, for a piece whose skin is not known: what every skin with that token shows. Empty
/// when they differ.
const std::vector<ArmorEffect>& armor_effects_of(uint64_t token);

/// One model a character shows for another reason than its armor (docs/research/gw2-engine-character-effects.md, part 3).
struct ShownEffect {
    ArmorEffect shows;               ///< always with a file; `when` is a weapon's in combat or out of it
    /// Bits of `races`, for the races of a player; all of them: 0x1f.
    static constexpr uint8_t kAsura = 1, kCharr = 2, kHuman = 4, kNorn = 8, kSylvari = 16;
    uint8_t races = 0x1f;
    uint8_t sexes = 3;               ///< bits: 1 male, 2 female
    bool off_hand = false;           ///< shown by the weapon in the off hand
    bool stays = false;              ///< it does not go along with the character
    bool fades = false;              ///< an emote's: at its end the model is taken away softly
    uint32_t pause_ms = 0;           ///< not again before that
    uint32_t length_ms = 0;          ///< 0: as long as its clip, or while its cause lasts (`shows.when` without kOnce)
    std::array<float, 3> offset{};   ///< from its place, in the character's own directions
    bool operator==(const ShownEffect&) const = default;
};
/// What a weapon skin shows around the character. Part of the disk cache.
const std::vector<ShownEffect>& weapon_effects(uint32_t skin_id);
/// What it leaves at every step, in place of dust and prints. Part of the disk cache.
const std::vector<ShownEffect>& weapon_steps(uint32_t skin_id);
/// What the clip of an emote shows, by the clip's name (token64). Many emotes can share a clip: what most of those say
/// that show something, when they are half of them or more. Part of the disk cache.
const std::vector<ShownEffect>& emote_effects(uint64_t clip);
/// A sound the effects of an emote start.
struct ShownSound {
    ShownEffect by;                  ///< the effect; without a file it is only a sound
    uint32_t script = 0;             ///< file id; 0: the script of the body
    std::vector<std::pair<uint64_t, float>> cues;   ///< what it fires there, and after how many seconds; none: the whole script
    uint32_t delay_ms = 0;           ///< the effect starts so long after the emote
    bool operator==(const ShownSound&) const = default;
};
/// The sounds of the emote that emote_effects() shows for this clip; one that shows nothing may have some, too. Part of
/// the disk cache.
const std::vector<ShownSound>& emote_sounds(uint64_t clip);
/// The effects the program itself names, by its own numbers.
enum class FixedEffect : uint8_t { DustDirt = 1, DustMud = 4, DustSand = 5, DustSnow = 6, StepInWater = 7, StepWading = 10, HandSplash = 14 };
const std::vector<ShownEffect>& fixed_effect(FixedEffect which);

constexpr uint32_t CONTENT_TYPE_COLOR = 9;
constexpr uint32_t CONTENT_TYPE_PALETTE = 147;

/// The palette with uid `id` (+20; palettes carry no dataId), nullptr if
/// unknown. Part of the disk cache.
const Palette* palette(uint32_t id);

/// A content object, by type and dataId.
struct ContentRef {
    uint32_t type = 0;
    uint32_t id = 0;
};

/// Every content object that lists `file_id` among its assets (the reverse of
/// resolve_all()), by type then id: the items a texture is the icon of, the
/// skins a model is the appearance of, ... Empty if none or no map is loaded.
/// Built on first use from whatever is loaded (a build or the disk cache), under a
/// lock: readers on several threads may ask at once. Nothing here is safe against a
/// build, load or clear() running at the same time (the app's reader guard holds those off).
const std::vector<ContentRef>& users_of(uint32_t file_id);

/// Every object the map holds (anything that references at least one asset),
/// in no particular order.
std::vector<ContentRef> objects();

/// The items whose item_links() include the appearance (type, id) -- what
/// unlocks a skin, outfit or mount skin -- by item id. Same rules as users_of().
const std::vector<ContentRef>& granted_by(uint32_t content_type, uint32_t id);

/// The object's first asset fileId (item: icon; skin/outfit: model).
uint32_t resolve(uint32_t content_type, uint32_t id);
inline uint32_t resolve_item(uint32_t item_id) { return resolve(CONTENT_TYPE_ITEM, item_id); }

/// The baseId of the cntc pack the (content_type,id) object was found in, so a
/// caller can re-fetch and decompress just that one entry for a deeper, typed
/// decode (see castlemist::cschema in content_schema.h) than the flat fileId
/// list above carries. 0 if not found.
///
/// Only populated by an in-session build() -- unlike resolve_all()/resolve(),
/// it is NOT part of the on-disk cache (save()/load()), so it comes back 0
/// after a load() until build() actually runs again this session.
uint32_t content_base_id(uint32_t content_type, uint32_t id);

/// The codename slug of a content object that references `file_id` as an asset
/// (its icon, model, sound, ...), e.g. "vl8Av.4gynM" -- ArenaNet's internal
/// identifier, not a localized display name (see content_store.cpp's
/// ContentObject::name for the same field on a directly-previewed cntc entry).
/// When several objects list the file: one of the folder (the part before the dot) most of
/// them are in, a folder with a known name first. Ties go to the lowest code.
/// Empty when unknown. Part of the disk cache; a cache from before the names is refused.
const std::string& name_for_fileid(uint32_t file_id);
/// Every file with such a name, by fileId.
const std::unordered_map<uint32_t, std::string>& file_code_names();

/// The archive revision (db::ArchiveIdentity::revision, "cmrev1:...") the map was built
/// from; empty when unknown (never set, or loaded from a cache written before revisions
/// were recorded). clear() resets it. Review R20 #9: a map from one Gw2.dat must not
/// answer for another.
const std::string& revision();
void set_revision(const std::string& rev);

/// Simple binary cache (magic + records + a checksum + a revision trailer). Lets the map
/// survive across sessions. save() writes revision() as the trailer; it writes nothing and
/// returns false when the last build could not read the game's texts, so the next session
/// tries again instead of keeping a map without names. load() takes a cache
/// only when every record reads in full, the records end exactly where the checksum starts
/// and the checksum (over the records and the revision) matches; a damaged cache returns false and leaves the map untouched, so
/// the caller rebuilds it. load() with a non-empty
/// @p expected_revision refuses -- without touching the map -- a cache whose trailer
/// names another revision or that has none (written before revisions were recorded);
/// with an empty one it loads any cache and takes its revision (possibly empty).
bool save(const std::wstring& path);
bool load(const std::wstring& path, const std::string& expected_revision = {});
/// The file at @p path was written by a version of castlemist with another layout, or is no
/// content map: load() refuses it for every archive. False when there is no file. Quick: it
/// reads the first bytes only.
bool other_layout(const std::wstring& path);

} // namespace castlemist::cmap

#endif // CONTENT_MAP_H
