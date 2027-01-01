#include "castlemist/format/content_map.h"

#include "castlemist/core/write_atomic.h"
#include "castlemist/format/content_names.h"
#include "castlemist/format/content_objects.h"
#include "castlemist/format/content_professions.h"
#include "castlemist/format/content_schema.h"
#include "castlemist/format/content_text_names.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <optional>
#include <fstream>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

#include "castlemist/native/cmp_decompress_method0.hpp"

namespace castlemist::cmap {
namespace {

// key = (contentType << 32) | numericId -> all in-object asset fileIds (capped).
std::unordered_map<uint64_t, std::vector<uint32_t>> g_map;
const std::vector<uint32_t> g_empty;
const std::string g_empty_name;

// Same key -> the baseId of the cntc pack the object was found in. Session-only
// (see content_map.h's content_base_id() docstring): not part of the disk cache.
std::unordered_map<uint64_t, uint32_t> g_base_id;

// fileId -> the codename slug of a content object that references it as an asset
// (see object_code_names() below). Lets a browser show a real name next to an
// otherwise-bare fileId. Part of the disk cache. When several objects share an asset
// (icons in particular are widely reused), one of the folder most of them are in: see
// publish_file_names().
std::unordered_map<uint32_t, std::string> g_fileid_name;

constexpr size_t kMaxRefsPerObject = 16;

// Reverse indexes behind users_of() / granted_by(), derived from g_map and
// g_item_links on first use and dropped whenever those change.
std::unordered_map<uint32_t, std::vector<ContentRef>> g_users;
std::unordered_map<uint64_t, std::vector<ContentRef>> g_granters;
// Readers on several threads may ask at once (a window gathers armor sets while a worker
// resolves a link): the index is filled under the lock, and the flag is set only after it.
std::mutex g_reverse_mutex;
std::atomic<bool> g_reverse_built{false};

void invalidate_reverse() {
    std::lock_guard<std::mutex> lock(g_reverse_mutex);
    g_users.clear();
    g_granters.clear();
    g_reverse_built = false;
}

// The datastore's one shared fileRefs table (array 2, decoded to fileIds). Every
// fileIndices slot in every pack holds an INDEX into this table, not a fileId --
// measured against a live Gw2.dat: through the table, item+64 / skin+88 are 100%
// textures and skin+48 100% MODLs; read literally they're a random mix. Only one
// pack carries it, and it may come after the packs that index it, so refs are
// collected raw and translated once every pack has been parsed (finalize()).
std::vector<uint32_t> g_file_refs;

// Objects parsed but not yet translated through g_file_refs.
struct PendingObject {
    uint64_t key;
    uint32_t base_id;
    std::vector<uint32_t> ref_indices;
    std::string name;
};
std::vector<PendingObject> g_pending;

// own_sound() before the translation: key(type, dataId), index into g_file_refs.
std::vector<std::pair<uint64_t, uint32_t>> g_pending_sounds;
constexpr uint32_t kCreatureSilent = 0xE8;   // bit 0: this creature has no sound script, not even its model's

// Where a record names its sound script; 0: its kind names none.
constexpr uint32_t own_sound_field(uint32_t type) {
    return type == CONTENT_TYPE_SKIN ? 0x48 : type == CONTENT_TYPE_CREATURE ? 0xE0 : type == CONTENT_TYPE_MOUNT_SKIN ? 0xB8 : 0;
}

// The names in the game's own text (content_text_names.h). The scan is there only while a
// build runs that was given the texts. The names are part of the disk cache.
std::unique_ptr<TextNameScan> g_text_scan;
bool g_texts_failed = false;  // TextNameScan::failed(): the map is not worth keeping on disk
std::shared_ptr<const ContentTextNames> g_text_names = std::make_shared<const ContentTextNames>();
// Professions (content_professions.h). The scan is there only while a build runs. Part of the disk cache.
std::unique_ptr<ProfessionScan> g_profession_scan;
std::shared_ptr<const ContentProfessions> g_professions = std::make_shared<const ContentProfessions>();
std::mutex g_text_names_mutex;  // for both: lists and searches ask from their own threads

void set_professions(ContentProfessions professions) {
    auto next = std::make_shared<const ContentProfessions>(std::move(professions));
    std::lock_guard<std::mutex> lock(g_text_names_mutex);
    g_professions = std::move(next);
}

void set_text_names(ContentTextNames names) {
    auto next = std::make_shared<const ContentTextNames>(std::move(names));
    std::lock_guard<std::mutex> lock(g_text_names_mutex);
    g_text_names = std::move(next);
}

// Folder name codes the shipped name table names in this archive, from the root pack's
// namespace table: publish_file_names() prefers these. Only while a build runs.
std::unordered_set<std::string> g_named_folders;

// The root pack's type and namespace tables: they say where each type keeps its name and
// which folder code an object's name must start with. Only while a build runs.
std::optional<cschema::ContentMetadata> g_root_tables;

// item dataId -> the appearance content it grants, in field order (see
// item_links()). Part of the disk cache.
std::unordered_map<uint32_t, std::vector<ContentLink>> g_item_links;
std::unordered_map<uint32_t, uint64_t> g_skin_tokens;  // skin dataId -> appearance token
std::unordered_map<uint32_t, SkinFacts> g_skin_facts;  // skin dataId -> what it is. Part of the disk cache.
std::unordered_map<uint64_t, uint32_t> g_own_sounds;  // key(type, dataId) -> its sound script. Part of the disk cache.
constexpr size_t kMaxLinksPerItem = 1024;  // the largest box of the live game grants 108 skins

// Armor skins (see ArmorSkinFacts), the type-317 lists and the achievements that lead to
// armor skins. All part of the disk cache. A skin's default dyes are pointers to colour
// objects and a list's entries pointers to skins, so both wait for finalize().
constexpr uint32_t CONTENT_TYPE_ACHIEVEMENT = 0;
constexpr uint32_t CONTENT_TYPE_SKIN_SIBLINGS = 378;  // the same piece in each weight (skin +120)
constexpr uint32_t CONTENT_TYPE_REF_LIST = 317;       // headerless: its type is only in the pack index
constexpr size_t kMinListSkins = 3;
constexpr unsigned kAchievementDepth = 4;
std::unordered_map<uint32_t, ArmorSkinFacts> g_armor;
std::vector<ArmorSkinFacts> g_armor_sorted;  // by skin id; rebuilt by sort_armor()
std::vector<SkinList> g_skin_lists;
std::vector<AchievementSkins> g_achievement_skins;
std::vector<uint32_t> g_outfit_skins;  // sorted armor skin ids that outfits point at

// Object graph behind item_links(). Items and containers point at other objects
// through localOffsets (the dword is an object offset in the same pack) or
// externalOffsets {reloc, targetFileIndex} (the dword is an object offset in the
// pack at targetFileIndex, counted in fileId order from the pack that carries
// fileRefs). Pointers always land on an object's first byte.
// Measured against a live Gw2.dat + the GW2 API:
//   Astralaria 76158         +176 external -> skin 6506
//   Claw of the Khan-Ur 87109 +176 local   -> skin 8051
//   Dark Monarch Skyscale Skin 93703 +264  -> mount skin 292
//   Holographic Dragon Helm 91359 +248     -> container -> items 91284/91357/91273
//                                             -> skins 8826/8817/8829
// Packs are identified by parse ordinal; edges resolve in finalize_links().
struct ObjRef {
    uint32_t type;
    uint32_t id;  // dataId (meaningless for containers)
};
struct Edge {
    uint32_t src_pack, src_off;
    bool external;
    uint32_t tfi;  // targetFileIndex (external only)
    uint32_t target_off;
};
std::unordered_map<uint64_t, ObjRef> g_obj_at;  // key(pack ordinal, offset)

// Colour palettes (type 147) and the colours (type 9) they list. A palette's
// entries are 24 bytes from the array its +48 field points at (an absolute
// content offset, count at +56), each starting with a pointer to a colour
// object -- in-pack (the u64 is the colour's offset) or through externalOffsets
// like item->skin links. A colour's material shifts sit the same way: array at
// +48, count at +56, entries of 5 floats then a u32 material index (24 bytes).
// The palette's base colour is BGR at +40 and its id the uid at +20. Measured against a live Gw2.dat:
// palette 70 = the sylvari skin colours (96), 7 = human/norn/asura hair (46);
// their shifts applied to the base reproduce the wiki's swatches exactly.
struct PaletteRef {
    bool external;
    uint32_t tfi;
    uint32_t target_off;
};
struct PendingPalette {
    uint32_t id, pack;
    std::array<uint8_t, 3> base;
    std::vector<PaletteRef> entries;
};
struct PendingDyes {  // a skin's pointers: its four default dyes and its sibling record
    uint32_t skin, pack;
    std::array<PaletteRef, 4> refs;
    std::array<bool, 4> set;
    PaletteRef sibling;
    bool has_sibling;
};
std::unordered_map<uint64_t, uint32_t> g_sibling_uid_at;  // key(pack ordinal, offset) of a type-378 object, until finalize
struct PendingList {
    std::array<uint8_t, 16> guid;
    uint32_t pack;
    std::vector<PaletteRef> entries;
};
std::vector<PendingDyes> g_pending_dyes;
std::vector<PendingList> g_pending_lists;
std::unordered_map<uint64_t, PaletteColor> g_colors_at;  // key(pack ordinal, offset), until finalize
std::vector<PendingPalette> g_pending_palettes;
// The same colours' u32 material indices, one per shift: colours store them in different orders.
std::unordered_map<uint64_t, std::vector<uint32_t>> g_color_materials;

// Back items (skin type +128 == 2): in the appearance block +136 points at, four pointers to colour objects follow
// the u64 token (0 = the channel takes no dye), then four u32 material indices. Measured 2026-12-21 over all 458 back
// skins of a live Gw2.dat: 164 have dyes. (Armor's block holds other things where the materials are.)
struct PendingBack {
    uint32_t id, pack;
    struct Dye { uint32_t slot, material; PaletteRef color; };
    std::vector<Dye> dyes;
};
std::vector<PendingBack> g_pending_backs;
std::unordered_map<uint32_t, std::vector<BackDye>> g_back_dyes;  // skin dataId -> its own dyes. Part of the disk cache.
// A back skin's model variants: a local pointer at +56 of the skin and a count at +64, to 32-byte entries of race,
// sex and a fileRefs index at +8. Measured 2026-12-22 (docs/research/gw2-armor-skins-and-dyes.md, "Back items").
constexpr uint32_t kMaxBackModels = 64;
struct PendingBackModels {
    uint32_t id;
    std::vector<BackModel> models;  // file = fileRefs index until finalize()
};
std::vector<PendingBackModels> g_pending_back_models;
std::unordered_map<uint32_t, std::vector<BackModel>> g_back_models;  // skin dataId -> models. Part of the disk cache.
// Outfits (type 51): +72 points at an array inside the record, +80 counts it; each entry is a pointer to an armor
// skin (type 66). Read 2026-12-22: all 139 records, 138 of them with skins. The skins' appearance block has the four
// dye pointers where a back item's has them; the material is the race's piece's (composite dyeFlags, 2 bits a channel).
struct PendingOutfit {
    uint32_t id, pack;
    std::vector<PaletteRef> skins;
};
struct PendingSkinDyes {
    uint32_t pack;
    std::array<std::optional<PaletteRef>, 4> colors;
};
constexpr uint32_t kMaxOutfitSkins = 16;
std::vector<PendingOutfit> g_pending_outfits;
std::unordered_map<uint32_t, PendingSkinDyes> g_pending_skin_dyes;       // armor skins, until finalize
std::unordered_map<uint32_t, std::vector<uint32_t>> g_outfits;           // outfit -> skins. Part of the disk cache.
std::unordered_map<uint32_t, std::vector<SkinDye>> g_outfit_dyes;        // skin -> its dyes. Part of the disk cache.
// What armor skins hang on their wearer: in the appearance block a pointer at +40 to one {effect, u32 when}, and one at
// +56 to a list of them, counted at +64. The effects (type 183) say at +40 what they are: 1 and 11 a group, 6 a model,
// 5 a change of the materials (docs/research/skin-infusions.md has the fields), 0 a sound. Measured 2026-12-30: 101
// skins, 64 with the one and 40 with a list.
constexpr uint32_t CONTENT_TYPE_EFFECT = 183;
constexpr uint32_t kMaxArmorEffects = 64;
constexpr uint32_t kGlowConstant = 0x3003D255;   // token32 "glow"
struct PendingEffect {
    uint32_t pack;
    uint32_t file_ref = UINT32_MAX;   // fileRefs index until finalize()
    ArmorEffect shows;
    std::vector<PaletteRef> parts;    // a group's
    bool stays = false;
    uint32_t pause_ms = 0;
    // Its sound (docs/research/gw2-emotes-finishers.md): of kind 0, which is nothing else, and of kind 6.
    bool only_sound = false;
    uint32_t sound_ref = UINT32_MAX;  // fileRefs index
    std::vector<PaletteRef> cues;
    uint32_t delay_ms = 0;
    bool sounds() const { return sound_ref != UINT32_MAX || !cues.empty(); }
};
struct PendingArmorEffects {
    uint32_t skin, pack;
    std::vector<std::pair<uint8_t, PaletteRef>> list;
};
std::unordered_map<uint64_t, PendingEffect> g_effects_at;   // key(pack ordinal, offset), until finalize
std::vector<PendingArmorEffects> g_pending_armor_effects;
std::unordered_map<uint32_t, std::vector<ArmorEffect>> g_armor_effects;  // skin dataId -> what it shows. Part of the disk cache.
// The other models a character shows (docs/research/gw2-engine-character-effects.md, part 3).
enum class ShownBy : uint8_t { Weapon = 1, WeaponStep = 2, Emote = 3, Fixed = 4 };
constexpr uint32_t kMaxShownEffects = 64;
constexpr uint32_t CONTENT_TYPE_EMOTE = 19;
struct PendingShown {
    ShownBy by;
    uint64_t key;                    // a skin, an emote's clip, or a FixedEffect
    uint32_t object, pack;
    std::vector<std::pair<ShownEffect, PaletteRef>> list;
};
std::vector<PendingShown> g_pending_shown;
/// What the flags of a weapon's effect ask for, 0x141138aa0; none: it never shows. Of each pair the character's state
/// must have its flag: 1 in combat or 4 out of it; 8 or 0x10 by the hour of the day, which is not known here; 0x800 or
/// 0x1000 and 0x2000 or 0x4000, two states nobody has named, taken as off; one flag for every race.
std::optional<ShownEffect> weapon_rule(uint32_t flags) {
    if (!(flags & 5) || !(flags & 0x18) || ((flags & 0x1800) == 0x800) || ((flags & 0x6000) == 0x2000)) return std::nullopt;
    ShownEffect s;
    if (!(flags & 4)) s.shows.when = ArmorEffect::kInCombat;
    if (!(flags & 1)) s.shows.when = ArmorEffect::kOutOfCombat;
    if (flags & 0x3e0) s.races = static_cast<uint8_t>((flags >> 5) & 0x1f);
    return s;
}
std::map<std::pair<ShownBy, uint64_t>, std::vector<ShownEffect>> g_shown;   // Part of the disk cache.
constexpr uint32_t CONTENT_TYPE_SOUND_CUE = 107;
std::unordered_map<uint64_t, std::pair<uint64_t, float>> g_cues_at;   // key(pack ordinal, offset): name and delay, until finalize
std::map<uint64_t, std::vector<ShownSound>> g_emote_sounds;           // by clip. Part of the disk cache.
/// The effects the program names itself, by the first 16 bytes of their object.
constexpr std::pair<FixedEffect, std::array<uint8_t, 16>> kFixedEffects[] = {
    {FixedEffect::DustDirt, {0x17, 0x9b, 0xa6, 0x7d, 0x07, 0x4d, 0xd1, 0x43, 0xa1, 0xa6, 0x6e, 0xc7, 0x01, 0xe8, 0xaf, 0xdc}},
    {FixedEffect::DustMud, {0x38, 0x79, 0xf3, 0x5d, 0xd4, 0x56, 0xf7, 0x4d, 0x93, 0x32, 0x88, 0x44, 0x4f, 0x88, 0x0d, 0x81}},
    {FixedEffect::DustSand, {0x28, 0xa1, 0x81, 0xfa, 0x08, 0xb5, 0xd3, 0x4b, 0xa1, 0x42, 0xf2, 0x0e, 0xb5, 0x10, 0x1f, 0x35}},
    {FixedEffect::DustSnow, {0xa1, 0xe4, 0x97, 0xf6, 0x14, 0xf9, 0xa3, 0x49, 0xab, 0x6a, 0x74, 0x9d, 0x52, 0x8d, 0x0b, 0x14}},
    {FixedEffect::StepInWater, {0xce, 0xe7, 0x12, 0x1f, 0x9a, 0x96, 0x70, 0x48, 0xa2, 0x61, 0x77, 0x82, 0x9c, 0x07, 0x85, 0x3a}},
    {FixedEffect::StepWading, {0xb9, 0xc1, 0x18, 0x55, 0x1f, 0x7b, 0xc9, 0x47, 0xbd, 0xd6, 0x7a, 0x8a, 0x8d, 0xff, 0x7e, 0x3f}},
    {FixedEffect::HandSplash, {0x3e, 0xf1, 0x5e, 0x77, 0x41, 0xb1, 0xb2, 0x45, 0xb8, 0xd5, 0xd3, 0x3a, 0x62, 0x96, 0x94, 0xfc}}};
std::unordered_map<uint32_t, Palette> g_palettes;  // palette dataId -> palette. Part of the disk cache.
std::string g_revision;  // the archive revision the map was built from (R20 #9); part of the disk cache.
std::vector<Edge> g_edges;
std::vector<uint32_t> g_pack_file_ids;     // by pack ordinal; 0 = unknown
uint32_t g_anchor_pack = UINT32_MAX;       // ordinal of the pack carrying fileRefs

bool is_appearance(uint32_t type) {
    return type == CONTENT_TYPE_SKIN || type == CONTENT_TYPE_MOUNT_SKIN || type == CONTENT_TYPE_OUTFIT;
}
bool is_graph_node(uint32_t type) {
    return type == CONTENT_TYPE_ITEM || type == CONTENT_TYPE_CONTAINER || is_appearance(type);
}

void sort_armor() {
    g_armor_sorted.clear();
    g_armor_sorted.reserve(g_armor.size());
    for (const auto& [id, f] : g_armor) g_armor_sorted.push_back(f);
    std::sort(g_armor_sorted.begin(), g_armor_sorted.end(),
              [](const ArmorSkinFacts& a, const ArmorSkinFacts& b) { return a.skin_id < b.skin_id; });
    std::sort(g_skin_lists.begin(), g_skin_lists.end(),
              [](const SkinList& a, const SkinList& b) { return a.guid < b.guid; });
    std::sort(g_achievement_skins.begin(), g_achievement_skins.end(),
              [](const AchievementSkins& a, const AchievementSkins& b) { return a.achievement < b.achievement; });
}

inline uint64_t key(uint32_t type, uint32_t id) { return (static_cast<uint64_t>(type) << 32) | id; }

// Decompress one MFT entry to its raw file bytes (mirrors decompress_by_index in
// entry_extractor.cpp). Own file handle inside read_entry_bytes -> thread-safe.
std::vector<uint8_t> decompress(const std::string& dat_path, const MftData& e) {
    std::vector<uint8_t> raw = read_entry_bytes(dat_path, e);
    if (e.compression_flag != 0 && raw.size() < 12) return {};
    return castlemist::cmp::decode_entry(raw, e.compression_flag != 0);
}

// Keep the root pack's tables for object_code_names(). True when @p d carries them.
bool adopt_root_tables(const std::vector<uint8_t>& d) {
    auto meta = cschema::parse_content_metadata(d);
    if (!meta || !meta->type_infos || !meta->namespaces || meta->type_infos->empty()) return false;
    g_root_tables = std::move(meta);
    return true;
}

// {object offset, code name} of every object of a pack that has a code name, by offset.
// One reader for all of the program (cschema::read_content_objects): the name is the one
// the object's own name field points at, which can lie after another object, so the
// object's byte range must not be searched for it. An object without a name is a part of
// another object and gets that one's (cschema::content_code_name). A pack read before the
// root pack's tables are known uses the reader's untyped rule, which finds the same names.
std::vector<std::pair<uint32_t, std::string>> object_code_names(const std::vector<uint8_t>& d) {
    std::vector<std::pair<uint32_t, std::string>> out;
    const auto rows = g_root_tables
        ? cschema::read_content_objects(d, *g_root_tables->type_infos, *g_root_tables->namespaces)
        : cschema::read_content_objects_untyped(d);
    if (!rows) return out;
    out.reserve(rows->size());
    for (size_t i = 0; i < rows->size(); ++i)
        if (auto name = cschema::content_code_name(*rows, i); !name.text.empty())
            out.emplace_back((*rows)[i].offset, std::move(name.text));
    std::stable_sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    return out;
}

// Parse one decompressed cntc packfile, queueing every (contentType,dataId) object
// with its raw fileRefs indices (see g_file_refs). Layout (validated): PF "cntc" ->
// chunk "Main"; base = mainPos+16; then 11 arrays {u32 count, i64 self-rel ptr} at
// base+4+i*12. Array 2 = fileRefs (8-byte self-rel ptr -> compressed fileId pair),
// array 3 = indexEntries (16 B each: object offset at +4), array 6 = fileIndices
// (u32 reloc into content, marking a dword that indexes fileRefs),
// array 7 = stringIndices (u32 reloc into content, marking a dword that is an
// index into array 9), array 9 = strings (codename UTF-16 string table, each
// entry an 8-byte self-relative pointer), array 10 = content bytes. Each object:
// contentType@+16, dataId@+40 -- the API / chat-link id (+20 is an internal uid
// that only coincidentally overlaps API ids; verified against the GW2 API for
// items, skins and outfits). Also records the object's
// code name (object_code_names()) against every asset fileId it references, so a
// browser can show a real name
// next to a bare fileId -- see g_fileid_name / name_for_fileid(). Array 5 =
// externalOffsets ({u32 reloc, u32 targetFileIndex}) supplies item->skin links.
void parse_cntc(const std::vector<uint8_t>& d, uint32_t base_id, uint32_t file_id) {
    const size_t n = d.size();
    if (n < 16 || d[0] != 'P' || d[1] != 'F' || std::memcmp(d.data() + 8, "cntc", 4) != 0) return;
    auto u16 = [&](size_t p) -> uint32_t { return (p + 2 <= n) ? (d[p] | (d[p + 1] << 8)) : 0; };
    auto u32 = [&](size_t p) -> uint32_t {
        return (p + 4 <= n) ? (d[p] | (d[p + 1] << 8) | (d[p + 2] << 16) | ((uint32_t)d[p + 3] << 24)) : 0;
    };
    auto i64 = [&](size_t p) -> int64_t { if (p + 8 > n) return 0; int64_t v; std::memcpy(&v, d.data() + p, 8); return v; };

    size_t pos = u16(6);
    while (pos + 8 <= n && std::memcmp(d.data() + pos, "Main", 4) != 0) {
        size_t next = pos + 8 + u32(pos + 4);
        if (next <= pos) return;
        pos = next;
    }
    if (pos + 16 > n) return;
    size_t base = pos + 16;
    if (file_id == cschema::CONTENT_ROOT_FILE_ID || u32(base + 4)) {
        if (const auto types = cschema::parse_content_type_infos(d)) {
            for (const auto& warning : cschema::content_type_warnings(*types)) {
                std::fprintf(stderr, "[content_map] cntc fileId %u, baseId %u: warning: %s\n",
                             file_id, base_id, warning.c_str());
            }
        } else {
            std::fprintf(stderr, "[content_map] cntc fileId %u, baseId %u: warning: invalid type table\n",
                         file_id, base_id);
        }
        if (const auto meta = cschema::parse_content_metadata(d); meta && meta->namespaces)
            for (const auto& [code, name] : cschema::known_namespace_names_by_code(*meta->namespaces)) {
                g_named_folders.insert(code);
                if (g_profession_scan) g_profession_scan->name_folder(code, name);
            }
        if (!g_root_tables) adopt_root_tables(d);
    }
    auto arr = [&](int i, size_t& off) -> uint32_t {
        size_t p = base + 4 + (size_t)i * 12;
        off = (size_t)((p + 4) + i64(p + 4));
        return u32(p);
    };
    size_t frOff, ieOff, loOff, eoOff, fiOff, cOff;
    uint32_t frCnt = arr(2, frOff);
    uint32_t ieCnt = arr(3, ieOff);
    uint32_t loCnt = arr(4, loOff);
    uint32_t eoCnt = arr(5, eoOff);
    uint32_t fiCnt = arr(6, fiOff);
    uint32_t cCnt = arr(10, cOff);
    // A count is trusted only as far as the pack's bytes go: a damaged one must not reserve
    // gigabytes. `size` is the bytes one entry takes.
    auto fit = [&](uint32_t& count, size_t off, size_t size) {
        const size_t room = off < n ? (n - off) / size : 0;
        if (count > room) {
            std::fprintf(stderr, "[content_map] cntc fileId %u, baseId %u: warning: an array of %u entries does not fit; reading %zu\n",
                         file_id, base_id, count, room);
            count = static_cast<uint32_t>(room);
        }
    };
    fit(frCnt, frOff, 8);
    fit(ieCnt, ieOff, 16);
    fit(loCnt, loOff, 4);
    fit(eoCnt, eoOff, 8);
    fit(fiCnt, fiOff, 4);
    fit(cCnt, cOff, 1);
    if (frCnt != 0 && g_file_refs.empty()) {
        g_file_refs.reserve(frCnt);
        for (uint32_t i = 0; i < frCnt; ++i) {
            size_t p = frOff + (size_t)i * 8;
            int64_t rel = i64(p);
            size_t q = (size_t)(p + rel);
            uint32_t lo = u16(q), hi = u16(q + 2);
            // Same biased two-u16 encoding as cschema::decode_fileref_pair().
            bool unset = rel == 0 || lo < 0x100 || hi < 0x100;
            g_file_refs.push_back(unset ? 0u : 0xff00u * (hi - 0x100u) + (lo - 0x100u) + 1u);
        }
    }
    const uint32_t pack = static_cast<uint32_t>(g_pack_file_ids.size());
    g_pack_file_ids.push_back(file_id);
    if (frCnt != 0 && g_anchor_pack == UINT32_MAX) g_anchor_pack = pack;
    if (ieCnt == 0 || cCnt == 0 || cOff >= n) return;

    // externalOffsets as {reloc, targetFileIndex}, sorted by reloc.
    std::vector<std::pair<uint32_t, uint32_t>> eo;
    eo.reserve(eoCnt);
    for (uint32_t i = 0; i < eoCnt; ++i) eo.emplace_back(u32(eoOff + (size_t)i * 8), u32(eoOff + (size_t)i * 8 + 4));
    std::sort(eo.begin(), eo.end());

    // localOffsets relocs (in-pack pointers), sorted for range queries.
    std::vector<uint32_t> lo;
    lo.reserve(loCnt);
    for (uint32_t i = 0; i < loCnt; ++i) lo.push_back(u32(loOff + (size_t)i * 4));
    std::sort(lo.begin(), lo.end());

    // Object offsets (sorted, unique) so we know each object's extent, each with the type
    // its index entry gives it. A few types (317 among them) have no object header, so the
    // dword at +16 is not their type; the index entry's is.
    std::vector<std::pair<uint32_t, uint32_t>> ie;  // {offset, index type}
    ie.reserve(ieCnt);
    for (uint32_t i = 0; i < ieCnt; ++i) ie.emplace_back(u32(ieOff + (size_t)i * 16 + 4), u32(ieOff + (size_t)i * 16));
    std::sort(ie.begin(), ie.end());
    ie.erase(std::unique(ie.begin(), ie.end(), [](const auto& a, const auto& b) { return a.first == b.first; }), ie.end());
    std::vector<uint32_t> offs;
    offs.reserve(ie.size());
    for (const auto& e : ie) offs.push_back(e.first);

    // fileIndices relocs, sorted for range queries.
    std::vector<uint32_t> fi;
    fi.reserve(fiCnt);
    for (uint32_t i = 0; i < fiCnt; ++i) fi.push_back(u32(fiOff + (size_t)i * 4));
    std::sort(fi.begin(), fi.end());

    const std::vector<std::pair<uint32_t, std::string>> names = object_code_names(d);

    for (size_t k = 0; k < offs.size(); ++k) {
        uint32_t o = offs[k];
        uint32_t nextOff = (k + 1 < offs.size()) ? offs[k + 1] : cCnt;
        if (cOff + o + cschema::CONTENT_DATA_ID_OFFSET + 4 > n) continue;
        uint32_t type = u32(cOff + o + 16);
        uint32_t id = u32(cOff + o + cschema::CONTENT_DATA_ID_OFFSET);
        const uint32_t index_type = ie[k].second;

        // The pointer at content offset `reloc`, in this pack or another; nullopt when the pack marks none there.
        auto pointer_at = [&](uint32_t reloc) -> std::optional<PaletteRef> {
            if (cOff + reloc + 4 > n) return std::nullopt;
            const auto e = std::lower_bound(eo.begin(), eo.end(), std::make_pair(reloc, 0u));
            const bool external = e != eo.end() && e->first == reloc;
            if (!external && !std::binary_search(lo.begin(), lo.end(), reloc)) return std::nullopt;
            return PaletteRef{external, external ? e->second : 0, u32(cOff + reloc)};
        };

        if (index_type == CONTENT_TYPE_REF_LIST) {
            // 16-byte GUID, then 64-byte entries; each names a content type (a dword) and,
            // 8 bytes on, points at the object. Only skin entries are kept.
            PendingList list{{}, pack, {}};
            if (cOff + o + 16 <= n) std::memcpy(list.guid.data(), d.data() + cOff + o, 16);
            auto entry = [&](uint32_t reloc) {
                if (reloc >= o + 24 && u32(cOff + reloc - 8) == CONTENT_TYPE_SKIN)
                    if (const auto r = pointer_at(reloc)) list.entries.push_back(*r);
            };
            std::vector<uint32_t> relocs;
            for (auto r = std::lower_bound(lo.begin(), lo.end(), o); r != lo.end() && *r < nextOff; ++r) relocs.push_back(*r);
            for (auto e = std::lower_bound(eo.begin(), eo.end(), std::make_pair(o, 0u)); e != eo.end() && e->first < nextOff; ++e)
                relocs.push_back(e->first);
            std::sort(relocs.begin(), relocs.end());
            for (uint32_t r : relocs) entry(r);
            if (list.entries.size() >= kMinListSkins) g_pending_lists.push_back(std::move(list));
            continue;  // no header: nothing below applies
        }
        const bool achievement = type == CONTENT_TYPE_ACHIEVEMENT && index_type == CONTENT_TYPE_ACHIEVEMENT;

        if (is_graph_node(type) || achievement) g_obj_at[key(pack, o)] = {type, id};
        if (type == CONTENT_TYPE_ITEM || type == CONTENT_TYPE_CONTAINER || type == CONTENT_TYPE_OUTFIT || achievement) {
            // Every pointer out of this object, local and external, in field order.
            std::vector<std::pair<uint32_t, Edge>> out;  // {reloc, edge}
            for (auto r = std::lower_bound(lo.begin(), lo.end(), o); r != lo.end() && *r < nextOff; ++r)
                out.push_back({*r, {pack, o, false, 0, u32(cOff + *r)}});
            for (auto e = std::lower_bound(eo.begin(), eo.end(), std::make_pair(o, 0u));
                 e != eo.end() && e->first < nextOff; ++e)
                out.push_back({e->first, {pack, o, true, e->second, u32(cOff + e->first)}});
            std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            for (const auto& [reloc, edge] : out) g_edges.push_back(edge);
        }

        auto u64_at = [&](size_t q) { return u32(q) | (static_cast<uint64_t>(u32(q + 4)) << 32); };
        if (type == CONTENT_TYPE_OUTFIT && uint64_t{o} + 88 <= nextOff && cOff + o + 88 <= n &&
            std::binary_search(lo.begin(), lo.end(), o + 72)) {
            PendingOutfit outfit{id, pack, {}};
            const uint64_t at = u64_at(cOff + o + 72);
            const uint32_t cnt = u32(cOff + o + 80);
            if (cnt <= kMaxOutfitSkins && at >= o && at <= nextOff && at + 8ull * cnt <= nextOff && cOff + at + 8ull * cnt <= n)
                for (uint32_t i = 0; i < cnt; ++i)
                    if (const auto p = pointer_at(static_cast<uint32_t>(at + 8 * i))) outfit.skins.push_back(*p);
            if (!outfit.skins.empty()) g_pending_outfits.push_back(std::move(outfit));
        }
        if (type == CONTENT_TYPE_COLOR && o + 64 <= nextOff) {
            PaletteColor c;
            c.id = id;
            std::vector<uint32_t>& mats = g_color_materials[key(pack, o)];
            const uint64_t at = u64_at(cOff + o + 48);
            const uint32_t cnt = u32(cOff + o + 56);
            for (uint32_t i = 0; i < cnt && i < 8 && at >= o && at + 24 * (i + 1) <= nextOff && cOff + at + 24 * (i + 1) <= n;
                 ++i) {
                float f[5];
                std::memcpy(f, d.data() + cOff + at + 24 * i, sizeof f);
                c.materials.push_back({f[0] - 128.0f, f[1] / 128.0f, f[2], f[3] / 128.0f, f[4] / 128.0f});
                mats.push_back(u32(cOff + at + 24 * i + 20));
            }
            g_colors_at[key(pack, o)] = std::move(c);
        }
        if (type == CONTENT_TYPE_PALETTE && o + 64 <= nextOff) {
            // Keyed by its uid (+20): +40, a dataId elsewhere, holds the base colour here.
            PendingPalette pal{u32(cOff + o + cschema::CONTENT_UID_OFFSET), pack,
                               {d[cOff + o + 42], d[cOff + o + 41], d[cOff + o + 40]}, {}};
            const uint64_t at = u64_at(cOff + o + 48);
            const uint32_t cnt = u32(cOff + o + 56);
            for (uint32_t i = 0; i < cnt && at >= o && at + 24 * (i + 1) <= nextOff && cOff + at + 24 * (i + 1) <= n; ++i) {
                const uint32_t reloc = static_cast<uint32_t>(at + 24 * i);
                auto e = std::lower_bound(eo.begin(), eo.end(), std::make_pair(reloc, 0u));
                const bool external = e != eo.end() && e->first == reloc;
                pal.entries.push_back({external, external ? e->second : 0, u32(cOff + reloc)});
            }
            g_pending_palettes.push_back(std::move(pal));
        }

        if (type == CONTENT_TYPE_EFFECT && index_type == type && uint64_t{o} + 168 <= cCnt) {
            const auto f32 = [&](uint32_t at) {
                const uint32_t bits = u32(cOff + at);
                float v;
                std::memcpy(&v, &bits, 4);
                return std::isfinite(v) && v > 0 && v < 1000 ? v : 1.0f;
            };
            const auto follow = [&](uint64_t at) -> uint32_t {   // a pointer in this pack; 0 = none
                return at + 8 <= cCnt && std::binary_search(lo.begin(), lo.end(), static_cast<uint32_t>(at)) ? u32(cOff + at) : 0;
            };
            for (const auto& [which, guid] : kFixedEffects)
                if (std::memcmp(d.data() + cOff + o, guid.data(), guid.size()) == 0)
                    g_pending_shown.push_back({ShownBy::Fixed, static_cast<uint64_t>(which), 0, pack, {{ShownEffect{}, PaletteRef{false, 0, o}}}});
            PendingEffect e{pack, UINT32_MAX, {}, {}, (u32(cOff + o + 56) & 2) != 0, u32(cOff + o + 84)};
            bool keep = false;
            if (id == 6 && std::binary_search(fi.begin(), fi.end(), o + 120)) {
                e.file_ref = u32(cOff + o + 120);
                e.shows.at = u64_at(cOff + o + 96);
                e.shows.clip = u64_at(cOff + o + 136);
                e.shows.scale = f32(o + 152);   // the larger one, at +156, is the same in every effect of armor
                e.shows.speed = f32(o + 164);
                if (std::binary_search(fi.begin(), fi.end(), o + 104) && !(uint64_t{o} + 196 <= cCnt && u32(cOff + o + 192) & 1)) e.sound_ref = u32(cOff + o + 104);
                if (uint64_t{o} + 172 <= cCnt) e.delay_ms = u32(cOff + o + 168);
                keep = true;
            } else if (id == 0) {
                if (std::binary_search(fi.begin(), fi.end(), o + 112)) e.sound_ref = u32(cOff + o + 112);
                const uint32_t count = u32(cOff + o + 128);
                if (const auto list = pointer_at(o + 120); list && count <= kMaxShownEffects) {
                    for (uint32_t i = 0; !list->external && i < count; ++i)
                        if (const auto cue = pointer_at(list->target_off + 8 * i)) e.cues.push_back(*cue);
                    if (e.cues.empty() && count == 1) e.cues.push_back(*list);   // the one cue itself
                }
                e.only_sound = true;
                keep = e.sounds();
            } else if (id == 1 || id == 11) {
                for (auto r = std::lower_bound(lo.begin(), lo.end(), o); r != lo.end() && *r < nextOff; ++r) e.parts.push_back({false, 0, u32(cOff + *r)});
                for (auto x = std::lower_bound(eo.begin(), eo.end(), std::make_pair(o, 0u)); x != eo.end() && x->first < nextOff; ++x)
                    e.parts.push_back({true, x->second, u32(cOff + x->first)});
                keep = !e.parts.empty();
            } else if (const uint32_t swaps = id == 5 ? follow(o + 168) : 0) {
                // Only the change armor makes: no other shader, just the glow of the piece's own.
                const uint32_t constants = u32(cOff + o + 176) == 1 ? follow(uint64_t{swaps} + 64) : 0;
                const uint32_t curve = constants && u32(cOff + swaps + 72) == 1 && u32(cOff + constants) == kGlowConstant &&
                                               !std::binary_search(fi.begin(), fi.end(), swaps + 40)
                                           ? follow(uint64_t{constants} + 8) : 0;
                const uint32_t keys = curve ? follow(curve) : 0, count = keys ? u32(cOff + curve + 8) : 0;
                if (count && count <= 64)
                    if (const uint32_t color = follow(uint64_t{keys} + 24ull * (count - 1) + 16); color && uint64_t{color} + 4 <= cCnt) {
                        e.shows.glow = u32(cOff + color);
                        keep = true;
                    }
            }
            if (keep) g_effects_at[key(pack, o)] = std::move(e);
        }

        if (type == CONTENT_TYPE_SOUND_CUE && index_type == type && uint64_t{o} + 52 <= cCnt && cOff + o + 52 <= n) {
            float delay;
            const uint32_t bits = u32(cOff + o + 48);
            std::memcpy(&delay, &bits, 4);
            g_cues_at[key(pack, o)] = {u64_at(cOff + o + 40), std::isfinite(delay) && delay > 0 && delay < 600 ? delay : 0.0f};
        }

        if (type == CONTENT_TYPE_EMOTE && index_type == type && uint64_t{o} + 80 <= nextOff && cOff + o + 80 <= n) {
            // The clip's name at +56, and at +64 its effects, 48 bytes each, counted at +72.
            PendingShown emote{ShownBy::Emote, u64_at(cOff + o + 56), id, pack, {}};
            const uint32_t count = u32(cOff + o + 72);
            if (const auto list = pointer_at(o + 64); list && !list->external && count <= kMaxShownEffects)
                for (uint32_t i = 0; i < count; ++i) {
                    const uint64_t e = uint64_t{list->target_off} + 48ull * i;
                    if (e + 48 > cCnt) break;
                    const auto effect = pointer_at(static_cast<uint32_t>(e));
                    if (!effect) continue;
                    ShownEffect s;
                    s.length_ms = u32(cOff + e + 8);
                    const uint32_t rule = u32(cOff + e + 16), race = u32(cOff + e + 36), sex = u32(cOff + e + 40);
                    s.shows.when = rule & 1 ? 0 : ArmorEffect::kOnce;
                    s.fades = (rule & 2) != 0;   // whether it stays where it began is the effect's own word (each_effect)
                    for (uint32_t k = 0; k < 3; ++k) {
                        const uint32_t bits = u32(cOff + e + 20 + 4 * k);
                        std::memcpy(&s.offset[k], &bits, 4);
                        if (!std::isfinite(s.offset[k]) || std::fabs(s.offset[k]) > 10000) s.offset[k] = 0;
                    }
                    s.races = race < 5 ? static_cast<uint8_t>(1u << race) : uint8_t{0x1f};
                    s.sexes = sex < 2 ? static_cast<uint8_t>(1u << sex) : uint8_t{3};
                    emote.list.emplace_back(s, *effect);
                }
            if (emote.key) g_pending_shown.push_back(std::move(emote));
        }

        if (type == CONTENT_TYPE_SKIN_SIBLINGS && index_type == type && cOff + o + 24 <= n)
            g_sibling_uid_at[key(pack, o)] = u32(cOff + o + cschema::CONTENT_UID_OFFSET);

        if (type == CONTENT_TYPE_SKIN && uint64_t{o} + 144 <= nextOff && cOff + o + 144 <= n) {
            // The local pointer at +136 addresses the appearance block in array 10,
            // past any inline race variants. Its first u64 moved from +208 to +216
            // by December 2026. Follow the relocation even when the layout shifts.
            // Without it, retain the legacy layout (32 bytes per variant at +56).
            uint64_t at = uint64_t{o} + 208;
            if (std::binary_search(lo.begin(), lo.end(), o + 136))
                at = u64_at(cOff + o + 136);
            else if (std::binary_search(lo.begin(), lo.end(), o + 56))
                at += 32ull * u32(cOff + o + 64);
            uint64_t token = 0;
            const bool block = at >= uint64_t{o} + 208 && at <= nextOff - 8 && cOff + at + 8 <= n;
            if (block) {
                token = u64_at(cOff + at);
                // Variant-only looks can have a placeholder (0, 1 or 2).
                if (token > 0xffff) g_skin_tokens[id] = token;
                else token = 0;
            }
            if (u32(cOff + o + 128) == 0) {  // skin type: 0 = armor
                ArmorSkinFacts f;
                f.skin_id = id;
                f.token = token;
                f.races = static_cast<uint8_t>(u32(cOff + o + 84) & 0x7C);
                PendingDyes refs{id, pack, {}, {}, {}, false};
                const auto take = [&](uint32_t reloc, PaletteRef& into) {
                    const auto p = pointer_at(reloc);
                    if (p) into = *p;
                    return p.has_value();
                };
                bool any = refs.has_sibling = take(o + 120, refs.sibling);  // in this pack or another
                if (block && at + 56 <= nextOff && cOff + at + 56 <= n) {
                    const uint32_t slot = u32(cOff + at + 48), weight = u32(cOff + at + 52);
                    if (slot <= 6) f.slot = static_cast<uint8_t>(slot);
                    if (weight <= 3) f.weight = static_cast<uint8_t>(weight);
                    for (uint32_t c = 0; c < 4; ++c)
                        any |= refs.set[c] = take(static_cast<uint32_t>(at) + 8 + 8 * c, refs.refs[c]);
                }
                if (any) g_pending_dyes.push_back(refs);
                // The same skin can be in two packs; keep what either one says.
                if (auto old = g_armor.find(id); old != g_armor.end()) {
                    if (!f.token) f.token = old->second.token;
                    if (!f.sibling) f.sibling = old->second.sibling;
                    if (!f.races) f.races = old->second.races;
                    if (f.slot == ArmorSkinFacts::kUnknown) f.slot = old->second.slot;
                    if (f.weight == ArmorSkinFacts::kUnknown) f.weight = old->second.weight;
                }
                g_armor[id] = f;
            }
            const auto small = [](uint32_t v) { return v < SkinFacts::kUnknown ? static_cast<uint8_t>(v) : SkinFacts::kUnknown; };
            SkinFacts facts{small(u32(cOff + o + 128))};
            if (std::binary_search(lo.begin(), lo.end(), o + 136) && at >= uint64_t{o} + 144) {
                const auto field = [&](uint32_t off) {
                    return at + off + 4 <= nextOff && cOff + at + off + 4 <= n ? small(u32(cOff + at + off)) : SkinFacts::kUnknown;
                };
                if (facts.type == SkinFacts::kArmor) facts.part = field(48), facts.weight = field(52);
                if (facts.type == SkinFacts::kWeapon) {
                    facts.part = field(72);
                    if (o + 0xB8 + 4 <= nextOff) facts.place = static_cast<uint8_t>(std::min(u32(cOff + o + 0xB8), 0xFFu));
                }
                // The first byte (docs/research/gw2-engine-body-and-gear.md, section 5): 84 of the 458 have value 2.
                if (facts.type == SkinFacts::kBack && at < nextOff && cOff + at < n) facts.part = static_cast<uint8_t>(d[cOff + at]);
            }
            g_skin_facts[id] = facts;
            if (facts.type == SkinFacts::kArmor && std::binary_search(lo.begin(), lo.end(), o + 136) && at >= o &&
                at <= nextOff && at + 40 <= nextOff && cOff + at + 40 <= n) {
                PendingSkinDyes dyes{pack, {}};
                for (uint32_t i = 0; i < 4; ++i) dyes.colors[i] = pointer_at(static_cast<uint32_t>(at + 8 + 8 * i));
                g_pending_skin_dyes[id] = dyes;
            }
            if (facts.type == SkinFacts::kArmor && std::binary_search(lo.begin(), lo.end(), o + 136) && at >= o && at + 72 <= nextOff &&
                cOff + at + 72 <= n) {
                PendingArmorEffects effects{id, pack, {}};
                const auto add = [&](uint32_t reloc) {
                    if (const auto effect = pointer_at(reloc); effect && uint64_t{reloc} + 12 <= cCnt)
                        effects.list.emplace_back(static_cast<uint8_t>(u32(cOff + reloc + 8) & 7), *effect);
                };
                if (const auto one = pointer_at(static_cast<uint32_t>(at + 40)); one && !one->external) add(one->target_off);
                const uint32_t count = u32(cOff + at + 64);
                if (const auto list = pointer_at(static_cast<uint32_t>(at + 56)); list && !list->external && count <= kMaxArmorEffects)
                    for (uint32_t i = 0; i < count; ++i) add(list->target_off + 16 * i);
                if (!effects.list.empty()) g_pending_armor_effects.push_back(std::move(effects));
            }
            if (facts.type == SkinFacts::kWeapon && std::binary_search(lo.begin(), lo.end(), o + 136) && at >= o && at + 68 <= nextOff &&
                cOff + at + 68 <= n) {
                if (const auto step = pointer_at(static_cast<uint32_t>(at + 32)))
                    g_pending_shown.push_back({ShownBy::WeaponStep, id, id, pack, {{ShownEffect{}, *step}}});
                PendingShown glow{ShownBy::Weapon, id, id, pack, {}};
                const uint32_t count = u32(cOff + at + 64);
                if (const auto list = pointer_at(static_cast<uint32_t>(at + 56)); list && !list->external && count <= kMaxShownEffects)
                    for (uint32_t i = 0; i < count; ++i) {
                        const uint64_t e = uint64_t{list->target_off} + 24ull * i;
                        if (e + 24 > cCnt) break;
                        const std::optional<ShownEffect> rule = weapon_rule(u32(cOff + e + 16));
                        if (!rule) continue;
                        for (const uint32_t hand : {0u, 8u})
                            if (const auto effect = pointer_at(static_cast<uint32_t>(e + hand))) {
                                glow.list.emplace_back(*rule, *effect);
                                glow.list.back().first.off_hand = hand != 0;
                            }
                    }
                if (!glow.list.empty()) g_pending_shown.push_back(std::move(glow));
            }
            if (facts.type == SkinFacts::kBack) {
                PendingBack b{id, pack, {}};
                if (std::binary_search(lo.begin(), lo.end(), o + 136) && at >= o && nextOff >= 56 && at <= nextOff - 56)
                    for (uint32_t i = 0; i < 4; ++i) {
                        const uint32_t reloc = static_cast<uint32_t>(at + 8 + 8 * i);
                        if (const auto color = pointer_at(reloc)) b.dyes.push_back({i, u32(cOff + at + 40 + 4 * i), *color});
                    }
                if (!b.dyes.empty()) g_pending_backs.push_back(std::move(b));
                if (std::binary_search(lo.begin(), lo.end(), o + 56)) {
                    PendingBackModels pm{id, {}};
                    const uint64_t first = u64_at(cOff + o + 56);
                    const uint32_t count = std::min(u32(cOff + o + 64), kMaxBackModels);
                    for (uint32_t i = 0; i < count; ++i) {
                        const uint64_t v = first + 32ull * i;
                        if (first < o || v + 32 > nextOff || cOff + v + 32 > n) break;
                        if (!std::binary_search(fi.begin(), fi.end(), static_cast<uint32_t>(v + 8))) continue;
                        pm.models.push_back({u32(cOff + v), u32(cOff + v + 4), u32(cOff + v + 8)});
                    }
                    if (!pm.models.empty()) g_pending_back_models.push_back(std::move(pm));
                }
            }
        }

        // Its own sound script: the file field at a place of its kind. A creature can say that it has none.
        if (const uint32_t field = own_sound_field(type); field && index_type == type) {
            const auto f = std::lower_bound(fi.begin(), fi.end(), o + field);
            const bool silent = type == CONTENT_TYPE_CREATURE && uint64_t{o} + kCreatureSilent + 4 <= nextOff &&
                                cOff + o + kCreatureSilent + 4 <= n && (u32(cOff + o + kCreatureSilent) & 1);
            if (f != fi.end() && *f == o + field && *f < nextOff && !silent) g_pending_sounds.emplace_back(key(type, id), u32(cOff + *f));
        }

        // Collect every fileIndices reloc inside this object [o, nextOff), in
        // object order: item +64 = icon; skin +48 = model, +88 = icon, then
        // variants. These are fileRefs indices (0 is a valid one).
        std::vector<uint32_t> refs;
        for (auto f = std::lower_bound(fi.begin(), fi.end(), o);
             f != fi.end() && *f < nextOff && refs.size() < kMaxRefsPerObject; ++f) {
            refs.push_back(u32(cOff + *f));
        }

        if (g_text_scan && nextOff > o) g_text_scan->add(index_type, {d.data() + cOff + o, std::min<size_t>(nextOff - o, n - cOff - o)}, refs);

        std::string name;
        const bool professional = g_profession_scan && type == index_type && ProfessionScan::wants(type);
        if (!refs.empty() || professional) {
            const auto it = std::lower_bound(names.begin(), names.end(), o,
                                             [](const auto& entry, uint32_t at) { return entry.first < at; });
            if (it != names.end() && it->first == o) name = it->second;
        }
        if (professional) {
            std::vector<ProfessionScan::Pointer> pointers;
            std::vector<std::pair<uint32_t, uint32_t>> files;
            if (ProfessionScan::wants_pointers(type)) {
                for (auto r = std::lower_bound(lo.begin(), lo.end(), o); r != lo.end() && *r < nextOff; ++r)
                    pointers.push_back({false, 0, u32(cOff + *r)});
                for (auto e = std::lower_bound(eo.begin(), eo.end(), std::make_pair(o, 0u)); e != eo.end() && e->first < nextOff; ++e)
                    pointers.push_back({true, e->second, u32(cOff + e->first)});
                for (auto f = std::lower_bound(fi.begin(), fi.end(), o); f != fi.end() && *f < nextOff; ++f)
                    files.emplace_back(*f - o, u32(cOff + *f));
            }
            g_profession_scan->add(pack, o, type, id, std::string_view(name).substr(0, name.find('.')), pointers, files);
        }
        if (!refs.empty()) g_pending.push_back({key(type, id), base_id, std::move(refs), std::move(name)});
    }
}

// Pack ordinals in fileId order, for external targets: externalOffsets count
// from the pack carrying fileRefs. Needs the anchor's fileId; without fileIds
// only in-pack pointers resolve.
struct PackOrder {
    std::vector<std::pair<uint32_t, uint32_t>> by_fid;  // {fileId, ordinal}
    size_t anchor_rank = SIZE_MAX;

    uint32_t target(uint32_t tfi) const {  // UINT32_MAX = unknown
        if (anchor_rank == SIZE_MAX || anchor_rank + tfi >= by_fid.size()) return UINT32_MAX;
        return by_fid[anchor_rank + tfi].second;
    }
};

PackOrder pack_order() {
    PackOrder o;
    for (uint32_t p = 0; p < g_pack_file_ids.size(); ++p)
        if (g_pack_file_ids[p]) o.by_fid.push_back({g_pack_file_ids[p], p});
    std::sort(o.by_fid.begin(), o.by_fid.end());
    if (g_anchor_pack != UINT32_MAX && g_pack_file_ids[g_anchor_pack])
        o.anchor_rank = std::lower_bound(o.by_fid.begin(), o.by_fid.end(),
                                         std::make_pair(g_pack_file_ids[g_anchor_pack], 0u)) - o.by_fid.begin();
    return o;
}

// Resolve every queued pointer, then derive each item's links: appearance
// objects it points at directly, then (one level) those of the items inside any
// container it points at.
void finalize_links() {
    if (g_edges.empty()) return;

    const PackOrder order = pack_order();
    std::unordered_map<uint64_t, std::vector<uint64_t>> adj;  // source object -> targets, field order
    for (const Edge& e : g_edges) {
        uint32_t tpack = e.src_pack;
        if (e.external && (tpack = order.target(e.tfi)) == UINT32_MAX) continue;
        uint64_t t = key(tpack, e.target_off);
        if (g_obj_at.count(t)) adj[key(e.src_pack, e.src_off)].push_back(t);
    }
    g_edges.clear();

    auto add = [](std::vector<ContentLink>& out, const ObjRef& r, uint32_t via) {
        for (const ContentLink& l : out)
            if (l.type == r.type && l.id == r.id) return;
        if (out.size() < kMaxLinksPerItem) out.push_back({r.type, r.id, via});
    };
    for (const auto& [src, targets] : adj) {
        const ObjRef& s = g_obj_at[src];
        if (s.type != CONTENT_TYPE_ITEM) continue;
        std::vector<ContentLink> links;
        for (uint64_t t : targets) {
            const ObjRef& r = g_obj_at[t];
            if (is_appearance(r.type)) add(links, r, 0);
            if (r.type != CONTENT_TYPE_CONTAINER) continue;
            auto c = adj.find(t);
            if (c == adj.end()) continue;
            for (uint64_t ci : c->second) {
                const ObjRef& item = g_obj_at[ci];
                if (item.type != CONTENT_TYPE_ITEM) continue;
                auto it = adj.find(ci);
                if (it == adj.end()) continue;
                for (uint64_t a : it->second)
                    if (is_appearance(g_obj_at[a].type)) add(links, g_obj_at[a], item.id);
            }
        }
        if (!links.empty()) g_item_links[s.id] = std::move(links);
    }

    // Outfits: the armor skins they point at are the outfit's own pieces.
    for (const auto& [src, targets] : adj) {
        if (g_obj_at[src].type != CONTENT_TYPE_OUTFIT) continue;
        for (uint64_t t : targets)
            if (const ObjRef& r = g_obj_at[t]; r.type == CONTENT_TYPE_SKIN && g_armor.count(r.id))
                g_outfit_skins.push_back(r.id);
    }
    std::sort(g_outfit_skins.begin(), g_outfit_skins.end());
    g_outfit_skins.erase(std::unique(g_outfit_skins.begin(), g_outfit_skins.end()), g_outfit_skins.end());

    // Achievements: the armor skins their reward items lead to, through items and
    // containers only (the type-349 wardrobe lists are not graph nodes, so the walk
    // never crosses them).
    for (const auto& [src, targets] : adj) {
        const ObjRef& s = g_obj_at[src];
        if (s.type != CONTENT_TYPE_ACHIEVEMENT) continue;
        std::vector<uint64_t> frontier{src}, seen{src};
        std::vector<uint32_t> skins;
        bool hub = false;
        for (unsigned depth = 0; depth < kAchievementDepth && !frontier.empty(); ++depth) {
            std::vector<uint64_t> next;
            for (uint64_t node : frontier) {
                auto it = adj.find(node);
                if (it == adj.end()) continue;
                for (uint64_t t : it->second) {
                    if (std::find(seen.begin(), seen.end(), t) != seen.end()) continue;
                    seen.push_back(t);
                    const ObjRef& r = g_obj_at[t];
                    if (r.type == CONTENT_TYPE_SKIN) {
                        if (g_armor.count(r.id)) skins.push_back(r.id);
                    } else if (!is_appearance(r.type)) {
                        next.push_back(t);
                    }
                }
            }
            if (seen.size() > 4096) {  // a hub, not a reward: dropped, not kept half walked
                hub = true;
                break;
            }
            frontier = std::move(next);
        }
        if (hub) continue;
        std::sort(skins.begin(), skins.end());
        skins.erase(std::unique(skins.begin(), skins.end()), skins.end());
        if (skins.size() < kMinListSkins || skins.size() > kMaxAchievementSkins) continue;
        auto old = std::find_if(g_achievement_skins.begin(), g_achievement_skins.end(),
                                [&](const AchievementSkins& a) { return a.achievement == s.id; });
        if (old != g_achievement_skins.end()) old->skins = std::move(skins);
        else g_achievement_skins.push_back({s.id, std::move(skins)});
    }
}

// Default dyes and type-317 lists: resolve their pointers to colour and skin ids.
void finalize_armor() {
    const PackOrder order = pack_order();
    auto target = [&](uint32_t pack, const PaletteRef& r) -> uint64_t {
        const uint32_t tpack = r.external ? order.target(r.tfi) : pack;
        return tpack == UINT32_MAX ? UINT64_MAX : key(tpack, r.target_off);
    };
    for (const PendingDyes& p : g_pending_dyes) {
        auto f = g_armor.find(p.skin);
        if (f == g_armor.end()) continue;
        for (size_t c = 0; c < 4; ++c) {
            if (!p.set[c]) continue;
            auto it = g_colors_at.find(target(p.pack, p.refs[c]));
            if (it != g_colors_at.end()) f->second.default_dyes[c] = it->second.id;
        }
        if (p.has_sibling)
            if (auto it = g_sibling_uid_at.find(target(p.pack, p.sibling)); it != g_sibling_uid_at.end())
                f->second.sibling = it->second;
    }
    g_pending_dyes.clear();
    g_sibling_uid_at.clear();
    for (PendingList& l : g_pending_lists) {
        SkinList out{l.guid, {}};
        for (const PaletteRef& r : l.entries) {
            auto it = g_obj_at.find(target(l.pack, r));
            if (it == g_obj_at.end() || it->second.type != CONTENT_TYPE_SKIN || !g_armor.count(it->second.id)) continue;
            if (std::find(out.skins.begin(), out.skins.end(), it->second.id) == out.skins.end())
                out.skins.push_back(it->second.id);
        }
        if (out.skins.size() < kMinListSkins) continue;
        auto old = std::find_if(g_skin_lists.begin(), g_skin_lists.end(),
                                [&](const SkinList& s) { return s.guid == out.guid; });
        if (old != g_skin_lists.end()) *old = std::move(out);
        else g_skin_lists.push_back(std::move(out));
    }
    g_pending_lists.clear();
    sort_armor();
}

// Resolve every queued back item's own dyes to their colours. Before finalize_palettes(), which lets the colours go.
void finalize_back_dyes() {
    const PackOrder order = pack_order();
    for (const PendingBack& b : g_pending_backs) {
        std::vector<BackDye> dyes;
        for (const PendingBack::Dye& d : b.dyes) {
            const uint32_t tpack = d.color.external ? order.target(d.color.tfi) : b.pack;
            if (tpack == UINT32_MAX) continue;
            const auto it = g_colors_at.find(key(tpack, d.color.target_off));
            if (it == g_colors_at.end() || it->second.materials.empty()) continue;
            const std::vector<uint32_t>& mats = g_color_materials[it->first];
            auto m = std::find(mats.begin(), mats.end(), d.material ? d.material : 1u);
            if (m == mats.end()) m = mats.begin();
            dyes.push_back(
                {d.slot, it->second.id, d.material, it->second.materials[static_cast<size_t>(m - mats.begin())]});
        }
        if (!dyes.empty()) g_back_dyes[b.id] = std::move(dyes);
    }
    g_pending_backs.clear();
}

// Resolve every queued outfit to its skins, and those skins' own dyes. As finalize_back_dyes(), before the colours go.
void finalize_outfits() {
    const PackOrder order = pack_order();
    const auto target = [&](const PaletteRef& r, uint32_t pack) {
        const uint32_t tpack = r.external ? order.target(r.tfi) : pack;
        return tpack == UINT32_MAX ? std::optional<uint64_t>() : std::optional<uint64_t>(key(tpack, r.target_off));
    };
    for (const PendingOutfit& p : g_pending_outfits) {
        std::vector<uint32_t> skins;
        for (const PaletteRef& r : p.skins) {
            const auto at = target(r, p.pack);
            const auto it = at ? g_obj_at.find(*at) : g_obj_at.end();
            if (it != g_obj_at.end() && it->second.type == CONTENT_TYPE_SKIN) skins.push_back(it->second.id);
        }
        for (uint32_t skin : skins) {
            const auto pending = g_pending_skin_dyes.find(skin);
            if (pending == g_pending_skin_dyes.end() || g_outfit_dyes.count(skin)) continue;
            std::vector<SkinDye> dyes;
            for (uint32_t i = 0; i < 4; ++i) {
                const std::optional<PaletteRef>& color = pending->second.colors[i];
                const auto at = color ? target(*color, pending->second.pack) : std::nullopt;
                const auto it = at ? g_colors_at.find(*at) : g_colors_at.end();
                if (it == g_colors_at.end() || it->second.materials.empty()) continue;
                SkinDye d{i, it->second.id, {}};
                const std::vector<uint32_t>& mats = g_color_materials[it->first];
                for (uint32_t m = 0; m < 4; ++m) {
                    const auto stored = std::find(mats.begin(), mats.end(), m + 1);
                    d.shifts[m] = it->second.materials[stored == mats.end() ? 0 : static_cast<size_t>(stored - mats.begin())];
                }
                dyes.push_back(d);
            }
            if (!dyes.empty()) g_outfit_dyes[skin] = std::move(dyes);
        }
        if (!skins.empty()) g_outfits[p.id] = std::move(skins);
    }
    g_pending_outfits.clear();
    g_pending_skin_dyes.clear();
}

// Every effect @p from comes down to: itself, or what a group and its groups are made of. The files are fileRefs indices
// still: only finalize() calls these three, once those are known.
// @p only_sounds: those that are nothing else come, too.
void each_effect(const PackOrder& order, uint32_t from_pack, const PaletteRef& from,
                 const std::function<void(const PendingEffect&, const ArmorEffect&)>& take, bool only_sounds = false) {
    std::unordered_set<uint64_t> seen;   // a group can name itself
    const std::function<void(uint32_t, const PaletteRef&, int)> walk = [&](uint32_t pack, const PaletteRef& r, int depth) {
        const uint32_t tpack = r.external ? order.target(r.tfi) : pack;
        if (tpack == UINT32_MAX || depth > 6 || !seen.insert(key(tpack, r.target_off)).second) return;
        const auto it = g_effects_at.find(key(tpack, r.target_off));
        if (it == g_effects_at.end()) return;
        const PendingEffect& e = it->second;
        for (const PaletteRef& part : e.parts) walk(e.pack, part, depth + 1);
        if (!e.parts.empty() || (e.only_sound && !only_sounds)) return;
        ArmorEffect shows = e.shows;
        if (e.file_ref != UINT32_MAX) {
            shows.file = e.file_ref < g_file_refs.size() ? g_file_refs[e.file_ref] : 0;
            if (!shows.file) return;
        }
        take(e, shows);
    };
    walk(from_pack, from, 0);
}

// Follow every queued skin's effects down to their models.
void finalize_armor_effects(const PackOrder& order) {
    for (const PendingArmorEffects& p : g_pending_armor_effects) {
        std::vector<ArmorEffect> out;
        for (const auto& [when, effect] : p.list)
            each_effect(order, p.pack, effect, [&, when = when](const PendingEffect&, ArmorEffect shows) {
                shows.when = when;
                if (out.size() < kMaxArmorEffects) out.push_back(shows);
            });
        if (!out.empty()) g_armor_effects[p.skin] = std::move(out);
    }
    g_pending_armor_effects.clear();
}

// The same for what else a character shows.
void finalize_shown(const PackOrder& order) {
    std::map<uint64_t, std::map<uint32_t, std::vector<ShownEffect>>> emotes;   // clip -> emote -> what it shows
    std::map<uint64_t, std::map<uint32_t, std::vector<ShownSound>>> heard;     // the same for its sounds
    const auto sounds_of = [&](const PendingShown& p) {
        std::vector<ShownSound> out;
        for (const auto& [rule, effect] : p.list)
            each_effect(order, p.pack, effect, [&, &rule = rule](const PendingEffect& e, const ArmorEffect& shows) {
                if (!e.sounds() || out.size() >= kMaxShownEffects) return;
                ShownSound s;
                s.by = rule;
                s.by.shows = shows;
                s.by.shows.when = rule.shows.when;
                s.by.pause_ms = e.pause_ms;
                s.delay_ms = e.delay_ms;
                if (e.sound_ref < g_file_refs.size()) s.script = g_file_refs[e.sound_ref];
                for (const PaletteRef& c : e.cues) {
                    const uint32_t pack = c.external ? order.target(c.tfi) : e.pack;
                    if (const auto it = pack == UINT32_MAX ? g_cues_at.end() : g_cues_at.find(key(pack, c.target_off)); it != g_cues_at.end()) s.cues.push_back(it->second);
                }
                if (s.script || !s.cues.empty()) out.push_back(std::move(s));
            }, true);
        return out;
    };
    for (const PendingShown& p : g_pending_shown) {
        std::vector<ShownEffect> out;
        for (const auto& [rule, effect] : p.list)
            each_effect(order, p.pack, effect, [&, &rule = rule](const PendingEffect& e, const ArmorEffect& shows) {
                if (!shows.file || out.size() >= kMaxShownEffects) return;
                ShownEffect s = rule;
                s.shows = shows;
                s.shows.when = rule.shows.when;
                s.stays |= e.stays;
                s.pause_ms = e.pause_ms;
                out.push_back(s);
            });
        if (p.by == ShownBy::Emote) emotes[p.key][p.object] = std::move(out), heard[p.key][p.object] = sounds_of(p);   // the same one can be in two packs
        else if (!out.empty()) g_shown[{p.by, p.key}] = std::move(out);
    }
    g_pending_shown.clear();
    g_cues_at.clear();
    // The emote whose list most have, when half of them or more have one.
    const auto common = [](const auto& all) {
        auto best = all.end();
        size_t some = 0, most = 0;
        for (auto it = all.begin(); it != all.end(); ++it) {
            if (it->second.empty()) continue;
            ++some;
            const size_t same = static_cast<size_t>(std::count_if(all.begin(), all.end(), [&](const auto& o) { return o.second == it->second; }));
            if (best == all.end() || same > most || (same == most && it->second.size() > best->second.size())) best = it, most = same;
        }
        return some * 2 >= all.size() ? best : all.end();
    };
    for (auto& [clip, all] : emotes) {
        const auto best = common(all);
        auto& sounds = heard[clip];
        const auto own = best != all.end() ? sounds.find(best->first) : common(sounds);   // of the emote that shows
        if (own != sounds.end() && !own->second.empty()) g_emote_sounds[clip] = own->second;
        if (best != all.end()) g_shown[{ShownBy::Emote, clip}] = best->second;
    }
}

const std::vector<ShownEffect>& shown(ShownBy by, uint64_t id) {
    static const std::vector<ShownEffect> none;
    const auto it = g_shown.find({by, id});
    return it == g_shown.end() ? none : it->second;
}

// Resolve every queued palette's entries to their colours. An entry whose
// colour can't be found is left out.
void finalize_palettes() {
    if (g_pending_palettes.empty()) return;
    const PackOrder order = pack_order();
    for (const PendingPalette& p : g_pending_palettes) {
        Palette pal{p.id, p.base, {}};
        for (const PaletteRef& r : p.entries) {
            const uint32_t tpack = r.external ? order.target(r.tfi) : p.pack;
            if (tpack == UINT32_MAX) continue;
            auto it = g_colors_at.find(key(tpack, r.target_off));
            if (it != g_colors_at.end()) pal.colors.push_back(it->second);
        }
        g_palettes[p.id] = std::move(pal);
    }
    g_pending_palettes.clear();
    g_colors_at.clear();
    g_color_materials.clear();
}

// The code name of an object ("vl8Av.4gynM") starts with its folder's code.
std::string_view folder_code(std::string_view code_name) { return code_name.substr(0, code_name.find('.')); }

// One code name per file, from every named object that uses it: the folder with the most
// users, one the shipped table can name before any it cannot. Folders with as many users
// as each other go by their code, and the objects of the chosen folder by theirs (the
// lowest in byte order), so the pick never hangs on the order the packs were read in.
void publish_file_names(std::vector<std::pair<uint32_t, const std::string*>>& uses) {
    std::sort(uses.begin(), uses.end(), [](const auto& a, const auto& b) {
        if (a.first != b.first) return a.first < b.first;
        const std::string_view fa = folder_code(*a.second), fb = folder_code(*b.second);
        return fa != fb ? fa < fb : *a.second < *b.second;
    });
    for (size_t i = 0; i < uses.size();) {
        const uint32_t file_id = uses[i].first;
        const std::string* best = nullptr;
        bool best_named = false;
        size_t best_users = 0;
        while (i < uses.size() && uses[i].first == file_id) {
            const std::string_view folder = folder_code(*uses[i].second);
            const size_t first = i;
            while (i < uses.size() && uses[i].first == file_id && folder_code(*uses[i].second) == folder) ++i;
            const bool named = g_named_folders.count(std::string(folder)) != 0;
            const size_t users = i - first;
            if (!best || (named != best_named ? named : users > best_users)) {
                best = uses[first].second;
                best_named = named;
                best_users = users;
            }
        }
        g_fileid_name[file_id] = *best;
    }
}

// Translate every queued object's fileRefs indices to fileIds and publish them.
// Objects stay queued if the fileRefs pack hasn't been seen yet.
void finalize() {
    invalidate_reverse();
    finalize_links();
    finalize_back_dyes();  // all that names a colour goes before the palettes: they drop the colour objects' offsets
    finalize_armor();
    finalize_outfits();
    finalize_palettes();
    if (g_file_refs.empty()) return;
    if (g_profession_scan) {
        const PackOrder order = pack_order();
        set_professions(g_profession_scan->finish([&](uint32_t tfi) -> std::optional<uint32_t> {
            const uint32_t p = order.target(tfi);
            return p == UINT32_MAX ? std::nullopt : std::optional<uint32_t>(p);
        }, g_file_refs));
        g_profession_scan.reset();
    }
    for (PendingBackModels& p : g_pending_back_models) {
        std::vector<BackModel> models;
        for (BackModel m : p.models) {
            if (m.file >= g_file_refs.size() || !g_file_refs[m.file]) continue;
            m.file = g_file_refs[m.file];
            models.push_back(m);
        }
        if (!models.empty()) g_back_models[p.id] = std::move(models);
    }
    g_pending_back_models.clear();
    {
        const PackOrder order = pack_order();
        finalize_armor_effects(order);
        finalize_shown(order);
        g_effects_at.clear();
    }
    for (const auto& [object, index] : g_pending_sounds)
        if (index < g_file_refs.size() && g_file_refs[index]) g_own_sounds[object] = g_file_refs[index];
    g_pending_sounds.clear();
    std::vector<std::pair<uint32_t, const std::string*>> uses;  // {fileId, code name}, one per object
    for (PendingObject& p : g_pending) {
        std::vector<uint32_t> fids;
        for (uint32_t idx : p.ref_indices)
            if (idx < g_file_refs.size() && g_file_refs[idx]) fids.push_back(g_file_refs[idx]);
        if (fids.empty()) continue;
        if (!p.name.empty())
            for (size_t i = 0; i < fids.size(); ++i)
                if (std::find(fids.begin(), fids.begin() + i, fids[i]) == fids.begin() + i)
                    uses.emplace_back(fids[i], &p.name);
        g_map[p.key] = std::move(fids);
        g_base_id[p.key] = p.base_id;
    }
    publish_file_names(uses);
    g_pending.clear();
    g_named_folders.clear();
    g_root_tables.reset();
}

void build_reverse() {
    if (g_reverse_built.load(std::memory_order_acquire)) return;
    std::lock_guard<std::mutex> lock(g_reverse_mutex);
    if (g_reverse_built.load(std::memory_order_relaxed)) return;
    auto by_type_then_id = [](const ContentRef& a, const ContentRef& b) {
        return a.type != b.type ? a.type < b.type : a.id < b.id;
    };
    for (const auto& [k, fids] : g_map) {
        const ContentRef r{static_cast<uint32_t>(k >> 32), static_cast<uint32_t>(k)};
        for (uint32_t f : fids) {
            std::vector<ContentRef>& v = g_users[f];
            if (v.empty() || v.back().type != r.type || v.back().id != r.id) v.push_back(r);
        }
    }
    for (auto& [f, v] : g_users) std::sort(v.begin(), v.end(), by_type_then_id);
    for (const auto& [item, links] : g_item_links)
        for (const ContentLink& l : links) g_granters[key(l.type, l.id)].push_back({CONTENT_TYPE_ITEM, item});
    for (auto& [k, v] : g_granters) std::sort(v.begin(), v.end(), by_type_then_id);
    g_reverse_built.store(true, std::memory_order_release);
}

} // namespace

const ContentKind* content_kind(uint32_t content_type) {
    // The dataId (+40) is the API id for these; verified against the API for
    // items, skins, outfits and mount skins, and by name for the rest.
    static const ContentKind kAchievement{"Achievement", "achievements", 0x0E};
    static const ContentKind kItem{"Item", "items", 0x02};
    static const ContentKind kMap{"Map", "maps", 0};
    static const ContentKind kOutfit{"Outfit", "outfits", 0x0B};
    static const ContentKind kSkill{"Skill", "skills", 0x06};
    static const ContentKind kSkin{"Skin", "skins", 0x0A};
    static const ContentKind kMountSkin{"Mount skin", "mounts/skins", 0};
    static const ContentKind kPet{"Pet", "pets", 0};
    static const ContentKind kMini{"Mini", "minis", 0};
    static const ContentKind kFinisher{"Finisher", "finishers", 0};
    static const ContentKind kGlider{"Glider", "gliders", 0};
    static const ContentKind kNovelty{"Novelty", "novelties", 0};
    switch (content_type) {
    case 0: return &kAchievement;
    case 10: return &kPet;
    case 23: return &kGlider;
    case CONTENT_TYPE_ITEM: return &kItem;
    case 45: return &kMap;
    case 48: return &kMini;
    case CONTENT_TYPE_OUTFIT: return &kOutfit;
    case 55: return &kFinisher;
    case 64: return &kSkill;
    case CONTENT_TYPE_SKIN: return &kSkin;
    case CONTENT_TYPE_MOUNT_SKIN: return &kMountSkin;
    case 410: return &kNovelty;
    default: return nullptr;
    }
}

const std::vector<ContentRef>& users_of(uint32_t file_id) {
    static const std::vector<ContentRef> none;
    build_reverse();
    auto it = g_users.find(file_id);
    return it == g_users.end() ? none : it->second;
}

std::vector<ContentRef> objects() {
    std::vector<ContentRef> out;
    out.reserve(g_map.size());
    for (const auto& [k, fids] : g_map) out.push_back({static_cast<uint32_t>(k >> 32), static_cast<uint32_t>(k)});
    return out;
}

const std::vector<ContentRef>& granted_by(uint32_t content_type, uint32_t id) {
    static const std::vector<ContentRef> none;
    build_reverse();
    auto it = g_granters.find(key(content_type, id));
    return it == g_granters.end() ? none : it->second;
}

bool built() { return !g_map.empty(); }
size_t size() { return g_map.size(); }
void clear() {
    invalidate_reverse();
    g_map.clear();
    g_base_id.clear();
    g_fileid_name.clear();
    g_file_refs.clear();
    g_text_scan.reset();
    set_text_names({});
    g_texts_failed = false;
    g_profession_scan.reset();
    set_professions({});
    g_pending.clear();
    g_named_folders.clear();
    g_root_tables.reset();
    g_item_links.clear();
    g_skin_tokens.clear();
    g_armor.clear();
    g_armor_sorted.clear();
    g_skin_lists.clear();
    g_achievement_skins.clear();
    g_outfit_skins.clear();
    g_pending_dyes.clear();
    g_pending_lists.clear();
    g_sibling_uid_at.clear();
    g_skin_facts.clear();
    g_own_sounds.clear();
    g_pending_sounds.clear();
    g_obj_at.clear();
    g_edges.clear();
    g_pack_file_ids.clear();
    g_anchor_pack = UINT32_MAX;
    g_colors_at.clear();
    g_color_materials.clear();
    g_pending_backs.clear();
    g_back_dyes.clear();
    g_pending_back_models.clear();
    g_back_models.clear();
    g_pending_outfits.clear();
    g_pending_skin_dyes.clear();
    g_outfits.clear();
    g_outfit_dyes.clear();
    g_effects_at.clear();
    g_pending_armor_effects.clear();
    g_armor_effects.clear();
    g_pending_shown.clear();
    g_shown.clear();
    g_cues_at.clear();
    g_emote_sounds.clear();
    g_pending_palettes.clear();
    g_palettes.clear();
    g_revision.clear();
}

std::shared_ptr<const ContentTextNames> text_names() {
    std::lock_guard<std::mutex> lock(g_text_names_mutex);
    return g_text_names;
}

std::shared_ptr<const ContentProfessions> professions() {
    std::lock_guard<std::mutex> lock(g_text_names_mutex);
    return g_professions;
}

namespace {

// Lets go of what only reading the packs needs, about 80 MB for the live game. After a whole
// archive only: packs handed over in parts still look each other up. A second build() without
// a clear() reads every pack again, so it misses nothing.
void release_build_state() {
    const auto drop = [](auto&... held) { (std::decay_t<decltype(held)>().swap(held), ...); };
    drop(g_obj_at, g_file_refs, g_pack_file_ids, g_pending, g_edges, g_named_folders, g_pending_dyes, g_pending_lists,
         g_sibling_uid_at, g_colors_at, g_color_materials, g_pending_backs, g_pending_back_models, g_pending_outfits,
         g_pending_skin_dyes, g_pending_palettes, g_pending_sounds);
    g_profession_scan.reset();
    g_anchor_pack = UINT32_MAX;
}

} // namespace

const std::string& revision() { return g_revision; }
void set_revision(const std::string& rev) { g_revision = rev; }

size_t build(const std::string& dat_path, const std::vector<MftData>& cntc_entries,
             const std::vector<uint32_t>& file_ids, const std::function<void(size_t, size_t)>& progress,
             const TextSource* texts) {
    if (texts) g_text_scan = std::make_unique<TextNameScan>();
    if (!g_profession_scan) g_profession_scan = std::make_unique<ProfessionScan>();
    size_t total = cntc_entries.size();
    // The root pack's tables say where the names are: read them before any pack.
    size_t root = SIZE_MAX;
    std::vector<uint8_t> root_bytes;
    for (size_t i = 0; i < total && i < file_ids.size() && root == SIZE_MAX; ++i) {
        if (file_ids[i] != cschema::CONTENT_ROOT_FILE_ID) continue;
        root = i;
        root_bytes = decompress(dat_path, cntc_entries[i]);
        adopt_root_tables(root_bytes);
    }
    for (size_t i = 0; i < total; ++i) {
        std::vector<uint8_t> bytes = i == root ? std::move(root_bytes) : decompress(dat_path, cntc_entries[i]);
        // baseId == mft_index + 1 (the convention this whole codebase uses --
        // see e.g. entry_extractor.h's extract_entry_indexed()).
        uint32_t base_id = static_cast<uint32_t>(cntc_entries[i].original_index) + 1;
        uint32_t file_id = i < file_ids.size() ? file_ids[i] : 0;
        if (!bytes.empty()) parse_cntc(bytes, base_id, file_id);
        if (progress) progress(i + 1, total);
    }
    finalize();
    g_root_tables.reset();  // also when finalize() waits for the file table
    if (texts) {
        std::vector<uint32_t> moved;
        set_text_names(g_text_scan->finish(*texts, g_file_refs, &moved));
        g_texts_failed = g_text_scan->failed();
        g_text_scan.reset();
        for (uint32_t type : moved)
            std::fprintf(stderr, "[content_map] warning: type %u: the game moved its name field, so it has no names\n", type);
    }
    release_build_state();  // after the names: finish() needs g_file_refs
    return g_map.size();
}

size_t build_from_packs(const std::vector<PackBytes>& packs) {
    if (!g_profession_scan) g_profession_scan = std::make_unique<ProfessionScan>();
    for (const PackBytes& p : packs)
        if (p.file_id == cschema::CONTENT_ROOT_FILE_ID && adopt_root_tables(p.bytes)) break;
    for (const PackBytes& p : packs)
        if (!p.bytes.empty()) parse_cntc(p.bytes, p.base_id, p.file_id);
    finalize();
    g_root_tables.reset();  // also when finalize() waits for the file table
    return g_map.size();
}

uint32_t content_type_for_header(uint8_t header) {
    switch (header) {
    case 0x02: return CONTENT_TYPE_ITEM;    // item link
    case 0x0A: return CONTENT_TYPE_SKIN;    // wardrobe skin link
    case 0x0B: return CONTENT_TYPE_OUTFIT;  // outfit link
    default: return 0;
    }
}

const std::vector<uint32_t>& resolve_all(uint32_t content_type, uint32_t id) {
    auto it = g_map.find(key(content_type, id));
    return it == g_map.end() ? g_empty : it->second;
}

uint32_t resolve(uint32_t content_type, uint32_t id) {
    const std::vector<uint32_t>& v = resolve_all(content_type, id);
    return v.empty() ? 0 : v.front();
}

uint32_t content_base_id(uint32_t content_type, uint32_t id) {
    auto it = g_base_id.find(key(content_type, id));
    return it == g_base_id.end() ? 0 : it->second;
}

uint64_t skin_token(uint32_t skin_id) {
    auto it = g_skin_tokens.find(skin_id);
    return it == g_skin_tokens.end() ? 0 : it->second;
}

const std::unordered_map<uint32_t, SkinFacts>& skin_facts() { return g_skin_facts; }

uint32_t own_sound(uint32_t content_type, uint32_t id) {
    const auto it = g_own_sounds.find(key(content_type, id));
    return it == g_own_sounds.end() ? 0 : it->second;
}

ModelSound sound_of_model(uint32_t file) {
    ModelSound best;
    if (!file) return best;
    std::vector<std::pair<ModelSound, size_t>> named;   // in users_of()'s order: by type, then id
    for (const ContentRef& r : users_of(file)) {
        const uint32_t script = own_sound(r.type, r.id);
        if (!script) continue;
        const auto it = std::find_if(named.begin(), named.end(), [&](const auto& n) { return n.first.script == script; });
        if (it == named.end()) named.push_back({{script, r.type}, 1});
        else ++it->second;
    }
    size_t most = 0;
    for (const auto& [sound, count] : named)
        if (count > most) most = count, best = sound;
    return best;
}

const std::vector<BackDye>& back_dyes(uint32_t skin_id) {
    static const std::vector<BackDye> none;
    auto it = g_back_dyes.find(skin_id);
    return it == g_back_dyes.end() ? none : it->second;
}

const std::vector<ArmorSkinFacts>& armor_skins() { return g_armor_sorted; }

const ArmorSkinFacts* armor_skin(uint32_t skin_id) {
    auto it = g_armor.find(skin_id);
    return it == g_armor.end() ? nullptr : &it->second;
}

const std::vector<SkinList>& skin_lists() { return g_skin_lists; }
const std::vector<AchievementSkins>& achievement_skins() { return g_achievement_skins; }
const std::vector<uint32_t>& outfit_skins() { return g_outfit_skins; }

const std::unordered_map<uint32_t, std::vector<uint32_t>>& outfits() { return g_outfits; }

const std::vector<uint32_t>& outfit_skins(uint32_t outfit_id) {
    const auto it = g_outfits.find(outfit_id);
    return it == g_outfits.end() ? g_empty : it->second;
}

const std::vector<SkinDye>& outfit_dyes(uint32_t skin_id) {
    static const std::vector<SkinDye> none;
    const auto it = g_outfit_dyes.find(skin_id);
    return it == g_outfit_dyes.end() ? none : it->second;
}

const std::vector<ArmorEffect>& armor_effects(uint32_t skin_id) {
    static const std::vector<ArmorEffect> none;
    const auto it = g_armor_effects.find(skin_id);
    return it == g_armor_effects.end() ? none : it->second;
}

const std::vector<ShownEffect>& weapon_effects(uint32_t skin_id) { return shown(ShownBy::Weapon, skin_id); }
const std::vector<ShownEffect>& weapon_steps(uint32_t skin_id) { return shown(ShownBy::WeaponStep, skin_id); }
const std::vector<ShownEffect>& emote_effects(uint64_t clip) { return shown(ShownBy::Emote, clip); }
const std::vector<ShownSound>& emote_sounds(uint64_t clip) {
    static const std::vector<ShownSound> none;
    const auto it = g_emote_sounds.find(clip);
    return it == g_emote_sounds.end() ? none : it->second;
}
const std::vector<ShownEffect>& fixed_effect(FixedEffect which) { return shown(ShownBy::Fixed, static_cast<uint64_t>(which)); }

const std::vector<ArmorEffect>& armor_effects_of(uint64_t token) {
    static const std::vector<ArmorEffect> none;
    const std::vector<ArmorEffect>* all = nullptr;
    if (!token || std::none_of(g_armor_effects.begin(), g_armor_effects.end(), [&](const auto& e) { return skin_token(e.first) == token; }))
        return none;
    for (const auto& [skin, facts] : g_armor) {
        if (facts.token != token) continue;
        const std::vector<ArmorEffect>& one = armor_effects(skin);
        if (all && *all != one) return none;
        all = &one;
    }
    return all ? *all : none;
}

const Palette* palette(uint32_t id) {
    auto it = g_palettes.find(id);
    return it == g_palettes.end() ? nullptr : &it->second;
}

const std::vector<ContentLink>& item_links(uint32_t item_id) {
    static const std::vector<ContentLink> none;
    auto it = g_item_links.find(item_id);
    return it == g_item_links.end() ? none : it->second;
}

const std::string& name_for_fileid(uint32_t file_id) {
    auto it = g_fileid_name.find(file_id);
    return it == g_fileid_name.end() ? g_empty_name : it->second;
}

const std::unordered_map<uint32_t, std::string>& file_code_names() { return g_fileid_name; }

const std::vector<BackModel>& back_models(uint32_t skin_id) {
    static const std::vector<BackModel> none;
    auto it = g_back_models.find(skin_id);
    return it == g_back_models.end() ? none : it->second;
}

uint32_t pick_back_model(const std::vector<BackModel>& models, std::string_view race_key) {
    static constexpr std::string_view kRaces[] = {"Asura", "Charr", "Human", "Norn", "Sylvari"};
    uint32_t race = 0;
    while (race < 5 && race_key.substr(0, kRaces[race].size()) != kRaces[race]) ++race;
    if (race == 5) return 0;
    const std::string_view rest = race_key.substr(kRaces[race].size());
    if (rest != "Male" && rest != "Female") return 0;
    const uint32_t sex = rest == "Female" ? 1 : 0;
    uint32_t either = 0, other = 0;
    for (const BackModel& m : models) {
        if (m.race != race || !m.file) continue;
        if (m.sex == sex) return m.file;
        if (m.sex == 3 && !either) either = m.file;
        if (m.sex == 1 - sex && !other) other = m.file;
    }
    return either ? either : other;
}

uint32_t back_model(uint32_t skin_id, std::string_view race_key) {
    return pick_back_model(back_models(skin_id), race_key);
}

// What `says` makes of the facts of skin `skin_id`, or, for 0, of every skin with model `file`: nothing when they differ.
template <class Says>
auto said_by_skins(uint32_t skin_id, uint32_t file, Says&& says) -> decltype(says(SkinFacts{})) {
    if (skin_id) {
        const auto it = g_skin_facts.find(skin_id);
        return it == g_skin_facts.end() ? std::nullopt : says(it->second);
    }
    decltype(says(SkinFacts{})) all;
    if (!file) return all;
    for (const auto& [id, facts] : g_skin_facts) {
        const auto one = says(facts);
        if (!one) continue;
        const std::vector<BackModel>& models = back_models(id);
        if (resolve(CONTENT_TYPE_SKIN, id) != file && std::none_of(models.begin(), models.end(), [&](const BackModel& m) { return m.file == file; }))
            continue;
        if (all && *all != *one) return std::nullopt;
        all = one;
    }
    return all;
}

std::optional<bool> back_on_body(uint32_t skin_id, uint32_t file) {
    return said_by_skins(skin_id, file, [](const SkinFacts& f) {
        return f.type == SkinFacts::kBack && f.part != SkinFacts::kUnknown ? std::optional((f.part & SkinFacts::kOnBodyBones) != 0) : std::nullopt;
    });
}

std::optional<SkinFacts> weapon_facts(uint32_t skin_id, uint32_t file) {
    return said_by_skins(skin_id, file, [](const SkinFacts& f) {
        return f.type == SkinFacts::kWeapon && f.part != SkinFacts::kUnknown ? std::optional(f) : std::nullopt;
    });
}

// ---- binary cache ----
// "GCKN", then these sections in this order, each a u32 count and that many records:
//   1 objects            {u64 key, u8 n, n * u32 fileId}
//   2 item links         {u32 item dataId, u16 n, n * {u32 type, u32 id, u32 via}}
//   3 skin tokens        {u32 skin, u64 token}
//   4 palettes           {u32 id, u8 base[3], u32 n, n * {u32 colour id, u8 m, m * 5 floats}}
//   5 armor skins        {u32 skin, u64 token, u8 slot, u8 weight, u8 races, 4 * u32 dye colour, u32 sibling}
//   6 skin lists         {u8 guid[16], u32 n, n * u32 skin}
//   7 achievements       {u32 achievement, u32 n, n * u32 skin}
//   8 outfit skins       {u32 skin}
//   9 back items' dyes   {u32 skin, u8 d, d * {u32 slot, u32 colour id, u32 material, 5 floats}}
//  10 back items' models {u32 skin, u8 n, n * {u32 race, u32 sex, u32 fileId}}
//  11 skin facts         {u32 skin, u8 type, u8 part, u8 weight, u8 place}
//  12 outfits            {u32 outfit, u8 n, n * u32 skin}: at most kMaxOutfitSkins
//  13 outfit dyes        {u32 skin, u8 d, d * {u32 slot, u32 colour id, 4 * 5 floats}}
//  14 file names         {u32 fileId, u8 n, n chars}: the code names (name_for_fileid), for the
//                        Name column's content folder
//  15 text names         ContentTextNames::save(): the names in the game's own text
//  16 professions        ContentProfessions::save()
//  17 armor effects      {u32 skin, u8 n, n * {u8 when, u32 fileId, u64 bone, u64 clip, 2 floats, u32 glow}}:
//                        at most kMaxArmorEffects
//  18 own sound scripts  {u64 key, u32 fileId}: own_sound()
//  19 shown effects      {u8 by whom, u64 id, u8 n, n * {the fields of 17 but for the glow, u8 races, u8 sexes, u8 bits,
//                        u32 pause, u32 length, 3 floats}}: weapons, their steps, emotes and the program's own
//  20 emotes' sounds     {u64 clip, u8 n, n * {an effect as in 19, u32 script, u32 delay, u8 c, c * {u64 cue, float}}}
// then the end: u64 FNV-1a of every byte before it and then of the revision text (so a cache
// cannot be relabelled for another archive), the revision's bytes, u32 length, u32 kRevisionTag.
// The loader takes a cache only when every record reads in full, the records end exactly at the
// checksum and the checksum matches; it reads all of it before it changes anything.
//
// To add one: write it in save() after the last section, read it in load() at the same place
// into a local, hand the local over below the check at the end of load(), and move its line up into
// the list. The magic stays GCKN until a release has it: a cache with fewer or more sections does
// not end at its checksum and is refused. After that release every change of the layout needs a new
// magic. The map names are a list of their own and need no section.
//
// Older magics, all refused: GC2N (keyed by uid@+20, raw fileRefs indices), GC3N / GC4N (partial
// item->skin links), GC7N / GC8N (a wrong token for skins with an inline array), GC9N (no armor tokens
// after a patch), GCAN (sections 1 to 4), GCBN to GCEN (each written by two branches in different
// layouts), GCFN (outfits without the rest), GCGN (0.6.2: sections 1 to 14), GCHN
// (never released: without the names of eleven kinds), GCIN (0.6.3: no word on how a back item is worn, nor on a weapon's own place),
// GCJN (never released: an emote's cups stay behind the hand that holds them).
namespace {

constexpr uint32_t kCacheMagic = 0x4E4B4347;  // 'GCKN'
constexpr uint32_t kRevisionTag = 0x31564552;  // 'REV1'
constexpr size_t kMaxFileNameLength = 32;

uint64_t fnv1a(const char* p, size_t n, uint64_t h = 0xcbf29ce484222325ull) {
    for (size_t i = 0; i < n; ++i) h = (h ^ static_cast<uint8_t>(p[i])) * 0x100000001b3ull;
    return h;
}

/// A strict reader over the cache's bytes: any read past `end` fails and stays failed.
struct CacheReader {
    const char* p;
    size_t at, end;
    bool ok = true;

    bool get(void* out, size_t size, size_t count = 1) {
        if (!ok || count > (end - at) / size) return ok = false;
        std::memcpy(out, p + at, size * count);
        at += size * count;
        return true;
    }
    template <class T> T one() {
        T v{};
        get(&v, sizeof v);
        return v;
    }
    /// A record count: each record takes at least `min_size` bytes, so a count the rest of
    /// the file cannot hold is damage (and must not reserve gigabytes).
    uint32_t count(size_t min_size) {
        const uint32_t n = one<uint32_t>();
        if (ok && n > (end - at) / min_size) ok = false;
        return ok ? n : 0;
    }
    bool ids(std::vector<uint32_t>& out) {
        const uint32_t n = count(4);
        out.resize(n);
        return n == 0 ? ok : get(out.data(), 4, n);
    }
};

}  // namespace

bool save(const std::wstring& path) {
    if (g_texts_failed) {
        std::fprintf(stderr, "[content_map] not saved: the game's texts could not all be read, so names are missing\n");
        return false;
    }
    // Built in memory and published through the shared atomic writer
    // (core/write_atomic.h, T09b-F05): a crash or a full disk leaves the previous cache whole.
    std::string f;
    auto put = [&f](const void* p, size_t size, size_t count) { f.append(static_cast<const char*>(p), size * count); };
    uint32_t magic = kCacheMagic;
    uint32_t count = static_cast<uint32_t>(g_map.size());
    put(&magic, 4, 1);
    put(&count, 4, 1);
    for (const auto& [k, v] : g_map) {
        uint8_t n = static_cast<uint8_t>(std::min<size_t>(v.size(), 255));
        put(&k, 8, 1);
        put(&n, 1, 1);
        put(v.data(), 4, n);
    }
    uint32_t count2 = static_cast<uint32_t>(g_item_links.size());
    put(&count2, 4, 1);
    for (const auto& [item, links] : g_item_links) {
        uint16_t n = static_cast<uint16_t>(std::min<size_t>(links.size(), kMaxLinksPerItem));
        put(&item, 4, 1);
        put(&n, 2, 1);
        for (size_t i = 0; i < n; ++i) {
            uint32_t rec[3] = {links[i].type, links[i].id, links[i].via_item};
            put(rec, 4, 3);
        }
    }
    uint32_t count3 = static_cast<uint32_t>(g_skin_tokens.size());
    put(&count3, 4, 1);
    for (const auto& [skin, token] : g_skin_tokens) {
        put(&skin, 4, 1);
        put(&token, 8, 1);
    }
    uint32_t count4 = static_cast<uint32_t>(g_palettes.size());
    put(&count4, 4, 1);
    for (const auto& [id, pal] : g_palettes) {
        put(&id, 4, 1);
        put(pal.base.data(), 1, 3);
        uint32_t nc = static_cast<uint32_t>(pal.colors.size());
        put(&nc, 4, 1);
        for (const PaletteColor& c : pal.colors) {
            uint8_t m = static_cast<uint8_t>(std::min<size_t>(c.materials.size(), 255));
            put(&c.id, 4, 1);
            put(&m, 1, 1);
            for (size_t i = 0; i < m; ++i) {
                const ColorShift& s = c.materials[i];
                const float v[5] = {s.brightness, s.contrast, s.hue, s.saturation, s.lightness};
                put(v, 4, 5);
            }
        }
    }
    uint32_t count5 = static_cast<uint32_t>(g_armor_sorted.size());
    put(&count5, 4, 1);
    for (const ArmorSkinFacts& a : g_armor_sorted) {
        put(&a.skin_id, 4, 1);
        put(&a.token, 8, 1);
        put(&a.slot, 1, 1);
        put(&a.weight, 1, 1);
        put(&a.races, 1, 1);
        put(a.default_dyes.data(), 4, 4);
        put(&a.sibling, 4, 1);
    }
    uint32_t count6 = static_cast<uint32_t>(g_skin_lists.size());
    put(&count6, 4, 1);
    for (const SkinList& l : g_skin_lists) {
        const uint32_t ns = static_cast<uint32_t>(l.skins.size());
        put(l.guid.data(), 1, 16);
        put(&ns, 4, 1);
        put(l.skins.data(), 4, ns);
    }
    uint32_t count7 = static_cast<uint32_t>(g_achievement_skins.size());
    put(&count7, 4, 1);
    for (const AchievementSkins& l : g_achievement_skins) {
        const uint32_t ns = static_cast<uint32_t>(l.skins.size());
        put(&l.achievement, 4, 1);
        put(&ns, 4, 1);
        put(l.skins.data(), 4, ns);
    }
    uint32_t count8 = static_cast<uint32_t>(g_outfit_skins.size());
    put(&count8, 4, 1);
    put(g_outfit_skins.data(), 4, count8);
    uint32_t count9 = static_cast<uint32_t>(g_back_dyes.size());
    put(&count9, 4, 1);
    for (const auto& [skin, dyes] : g_back_dyes) {
        const uint8_t nd = static_cast<uint8_t>(dyes.size());   // 1-4
        put(&skin, 4, 1);
        put(&nd, 1, 1);
        for (const BackDye& d : dyes) {
            const uint32_t rec[3] = {d.slot, d.color_id, d.material};
            const float v[5] = {d.shift.brightness, d.shift.contrast, d.shift.hue, d.shift.saturation, d.shift.lightness};
            put(rec, 4, 3);
            put(v, 4, 5);
        }
    }
    uint32_t count10 = static_cast<uint32_t>(g_back_models.size());
    put(&count10, 4, 1);
    for (const auto& [skin, models] : g_back_models) {
        const uint8_t nm = static_cast<uint8_t>(std::min<size_t>(models.size(), kMaxBackModels));
        put(&skin, 4, 1);
        put(&nm, 1, 1);
        for (uint8_t k = 0; k < nm; ++k) {
            const uint32_t rec[3] = {models[k].race, models[k].sex, models[k].file};
            put(rec, 4, 3);
        }
    }
    uint32_t count11 = static_cast<uint32_t>(g_skin_facts.size());
    put(&count11, 4, 1);
    for (const auto& [skin, facts] : g_skin_facts) {
        const uint8_t v[4] = {facts.type, facts.part, facts.weight, facts.place};
        put(&skin, 4, 1);
        put(v, 1, 4);
    }
    const uint32_t count12 = static_cast<uint32_t>(g_outfits.size());
    put(&count12, 4, 1);
    for (const auto& [outfit, skins] : g_outfits) {
        const uint8_t n = static_cast<uint8_t>(skins.size());   // kMaxOutfitSkins at most
        put(&outfit, 4, 1);
        put(&n, 1, 1);
        put(skins.data(), 4, n);
    }
    const uint32_t count13 = static_cast<uint32_t>(g_outfit_dyes.size());
    put(&count13, 4, 1);
    for (const auto& [skin, dyes] : g_outfit_dyes) {
        const uint8_t nd = static_cast<uint8_t>(dyes.size());   // 1-4
        put(&skin, 4, 1);
        put(&nd, 1, 1);
        for (const SkinDye& d : dyes) {
            const uint32_t rec[2] = {d.slot, d.color_id};
            put(rec, 4, 2);
            for (const ColorShift& s : d.shifts) {
                const float v[5] = {s.brightness, s.contrast, s.hue, s.saturation, s.lightness};
                put(v, 4, 5);
            }
        }
    }
    const uint32_t count14 = static_cast<uint32_t>(g_fileid_name.size());
    put(&count14, 4, 1);
    for (const auto& [file_id, name] : g_fileid_name) {
        const uint8_t n = static_cast<uint8_t>(std::min(name.size(), kMaxFileNameLength));
        put(&file_id, 4, 1);
        put(&n, 1, 1);
        put(name.data(), 1, n);
    }
    text_names()->save(f);
    professions()->save(f);
    const uint32_t count17 = static_cast<uint32_t>(g_armor_effects.size());
    put(&count17, 4, 1);
    for (const auto& [skin, effects] : g_armor_effects) {
        const uint8_t ne = static_cast<uint8_t>(effects.size());   // kMaxArmorEffects at most
        put(&skin, 4, 1);
        put(&ne, 1, 1);
        for (const ArmorEffect& e : effects) {
            const uint64_t bones[2] = {e.at, e.clip};
            const float v[2] = {e.scale, e.speed};
            put(&e.when, 1, 1);
            put(&e.file, 4, 1);
            put(bones, 8, 2);
            put(v, 4, 2);
            put(&e.glow, 4, 1);
        }
    }
    const uint32_t count18 = static_cast<uint32_t>(g_own_sounds.size());
    put(&count18, 4, 1);
    for (const auto& [object, file] : g_own_sounds) {
        put(&object, 8, 1);
        put(&file, 4, 1);
    }
    const auto put_shown = [&](const ShownEffect& e) {
        const uint64_t bones[2] = {e.shows.at, e.shows.clip};
        const float v[5] = {e.shows.scale, e.shows.speed, e.offset[0], e.offset[1], e.offset[2]};
        const uint8_t bits[4] = {e.shows.when, e.races, e.sexes, static_cast<uint8_t>((e.off_hand ? 1 : 0) | (e.stays ? 2 : 0) | (e.fades ? 4 : 0))};
        const uint32_t n32[3] = {e.shows.file, e.pause_ms, e.length_ms};
        put(bits, 1, 4);
        put(n32, 4, 3);
        put(bones, 8, 2);
        put(v, 4, 5);
    };
    const uint32_t count19 = static_cast<uint32_t>(g_shown.size());
    put(&count19, 4, 1);
    for (const auto& [of, effects] : g_shown) {
        const uint8_t by = static_cast<uint8_t>(of.first), ne = static_cast<uint8_t>(effects.size());   // kMaxShownEffects at most
        put(&by, 1, 1);
        put(&of.second, 8, 1);
        put(&ne, 1, 1);
        for (const ShownEffect& e : effects) put_shown(e);
    }
    const uint32_t count20 = static_cast<uint32_t>(g_emote_sounds.size());
    put(&count20, 4, 1);
    for (const auto& [clip, sounds] : g_emote_sounds) {
        const uint8_t ns = static_cast<uint8_t>(sounds.size());   // kMaxShownEffects at most
        put(&clip, 8, 1);
        put(&ns, 1, 1);
        for (const ShownSound& s : sounds) {
            const uint8_t nc = static_cast<uint8_t>(s.cues.size());   // the same
            put_shown(s.by);
            put(&s.script, 4, 1);
            put(&s.delay_ms, 4, 1);
            put(&nc, 1, 1);
            for (const auto& [name, delay] : s.cues) put(&name, 8, 1), put(&delay, 4, 1);
        }
    }
    // The next section goes here.
    const uint32_t rev_len = static_cast<uint32_t>(std::min<size_t>(g_revision.size(), 4096));
    const uint64_t sum = fnv1a(g_revision.data(), rev_len, fnv1a(f.data(), f.size()));  // the records, then the revision
    put(&sum, 8, 1);
    put(g_revision.data(), 1, rev_len);
    put(&rev_len, 4, 1);
    put(&kRevisionTag, 4, 1);
    std::string why;
    return core::write_atomic(std::filesystem::path(path), f, why);
}

bool other_layout(const std::wstring& path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    if (!in) return false;
    uint32_t magic = 0;
    in.read(reinterpret_cast<char*>(&magic), sizeof(magic));
    return !in || magic != kCacheMagic;
}

bool load(const std::wstring& path, const std::string& expected_revision) {
    if (other_layout(path)) return false;   // before all of it is read
    std::string bytes;
    {
        std::ifstream in(std::filesystem::path(path), std::ios::binary);
        if (!in) return false;
        bytes.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    // The revision trailer, when the file has one.
    std::string rev;
    size_t end = bytes.size();
    if (end >= 8) {
        uint32_t tail[2];  // length, tag
        std::memcpy(tail, bytes.data() + end - 8, 8);
        if (tail[1] == kRevisionTag && tail[0] <= 4096 && tail[0] <= end - 8) {
            end -= 8 + tail[0];
            rev.assign(bytes, end, tail[0]);
        }
    }
    if (!expected_revision.empty() && rev != expected_revision) return false;
    if (end < 16) return false;
    end -= 8;  // the checksum
    uint64_t sum = 0;
    std::memcpy(&sum, bytes.data() + end, 8);
    if (sum != fnv1a(rev.data(), rev.size(), fnv1a(bytes.data(), end))) return false;

    // Everything is read into locals first: a damaged cache changes nothing.
    CacheReader r{bytes.data(), 0, end};
    if (r.one<uint32_t>() != kCacheMagic) return false;
    std::vector<std::pair<uint64_t, std::vector<uint32_t>>> map;
    for (uint32_t i = 0, n = r.count(9); i < n && r.ok; ++i) {
        const uint64_t k = r.one<uint64_t>();
        std::vector<uint32_t> v(r.one<uint8_t>());
        if (!v.empty()) r.get(v.data(), 4, v.size());
        map.emplace_back(k, std::move(v));
    }
    std::vector<std::pair<uint32_t, std::vector<ContentLink>>> item_links;
    for (uint32_t i = 0, n = r.count(6); i < n && r.ok; ++i) {
        const uint32_t item = r.one<uint32_t>();
        const uint16_t nl = r.one<uint16_t>();
        if (nl > kMaxLinksPerItem || nl > (r.end - r.at) / 12) r.ok = false;
        std::vector<ContentLink> links(r.ok ? nl : 0);
        for (ContentLink& l : links) {
            uint32_t rec[3] = {0, 0, 0};
            r.get(rec, 4, 3);
            l = {rec[0], rec[1], rec[2]};
        }
        item_links.emplace_back(item, std::move(links));
    }
    std::vector<std::pair<uint32_t, uint64_t>> tokens;
    for (uint32_t i = 0, n = r.count(12); i < n && r.ok; ++i) {
        const uint32_t skin = r.one<uint32_t>();
        tokens.emplace_back(skin, r.one<uint64_t>());
    }
    std::vector<Palette> palettes;
    for (uint32_t i = 0, n = r.count(11); i < n && r.ok; ++i) {
        Palette pal;
        pal.id = r.one<uint32_t>();
        r.get(pal.base.data(), 1, 3);
        for (uint32_t k = 0, nc = r.count(5); k < nc && r.ok; ++k) {
            PaletteColor c;
            c.id = r.one<uint32_t>();
            for (uint8_t j = 0, m = r.one<uint8_t>(); j < m && r.ok; ++j) {
                float v[5] = {0, 0, 0, 0, 0};
                r.get(v, 4, 5);
                c.materials.push_back({v[0], v[1], v[2], v[3], v[4]});
            }
            pal.colors.push_back(std::move(c));
        }
        palettes.push_back(std::move(pal));
    }
    std::vector<ArmorSkinFacts> armor;
    for (uint32_t i = 0, n = r.count(35); i < n && r.ok; ++i) {
        ArmorSkinFacts a;
        a.skin_id = r.one<uint32_t>();
        a.token = r.one<uint64_t>();
        a.slot = r.one<uint8_t>();
        a.weight = r.one<uint8_t>();
        a.races = r.one<uint8_t>();
        r.get(a.default_dyes.data(), 4, 4);
        a.sibling = r.one<uint32_t>();
        armor.push_back(a);
    }
    std::vector<SkinList> lists;
    for (uint32_t i = 0, n = r.count(20); i < n && r.ok; ++i) {
        SkinList l;
        r.get(l.guid.data(), 1, 16);
        r.ids(l.skins);
        lists.push_back(std::move(l));
    }
    std::vector<AchievementSkins> achievements;
    for (uint32_t i = 0, n = r.count(8); i < n && r.ok; ++i) {
        AchievementSkins l;
        l.achievement = r.one<uint32_t>();
        r.ids(l.skins);
        achievements.push_back(std::move(l));
    }
    std::vector<uint32_t> outfit_skins;
    r.ids(outfit_skins);
    std::vector<std::pair<uint32_t, std::vector<BackDye>>> back_dyes;
    for (uint32_t i = 0, n = r.count(5); i < n && r.ok; ++i) {
        const uint32_t skin = r.one<uint32_t>();
        std::vector<BackDye> dyes;
        for (uint8_t k = 0, nd = r.one<uint8_t>(); k < nd && r.ok; ++k) {
            uint32_t rec[3] = {0, 0, 0};
            float v[5] = {0, 0, 0, 0, 0};
            r.get(rec, 4, 3);
            r.get(v, 4, 5);
            dyes.push_back({rec[0], rec[1], rec[2], {v[0], v[1], v[2], v[3], v[4]}});
        }
        back_dyes.emplace_back(skin, std::move(dyes));
    }
    std::vector<std::pair<uint32_t, std::vector<BackModel>>> back_models;
    for (uint32_t i = 0, n = r.count(5); i < n && r.ok; ++i) {
        const uint32_t skin = r.one<uint32_t>();
        std::vector<BackModel> models;
        for (uint8_t k = 0, nm = r.one<uint8_t>(); k < nm && r.ok; ++k) {
            uint32_t rec[3] = {0, 0, 0};
            r.get(rec, 4, 3);
            models.push_back({rec[0], rec[1], rec[2]});
        }
        back_models.emplace_back(skin, std::move(models));
    }
    std::vector<std::pair<uint32_t, SkinFacts>> skin_facts;
    for (uint32_t i = 0, n = r.count(8); i < n && r.ok; ++i) {
        const uint32_t skin = r.one<uint32_t>();
        uint8_t v[4] = {0, 0, 0, 0};
        r.get(v, 1, 4);
        skin_facts.emplace_back(skin, SkinFacts{v[0], v[1], v[2], v[3]});
    }
    std::vector<std::pair<uint32_t, std::vector<uint32_t>>> outfits;
    for (uint32_t i = 0, n = r.count(5); i < n && r.ok; ++i) {
        const uint32_t outfit = r.one<uint32_t>();
        const uint8_t ns = r.one<uint8_t>();
        if (ns > kMaxOutfitSkins) r.ok = false;
        std::vector<uint32_t> skins(r.ok ? ns : 0);
        if (!skins.empty()) r.get(skins.data(), 4, skins.size());
        outfits.emplace_back(outfit, std::move(skins));
    }
    std::vector<std::pair<uint32_t, std::vector<SkinDye>>> outfit_dyes;
    for (uint32_t i = 0, n = r.count(5); i < n && r.ok; ++i) {
        const uint32_t skin = r.one<uint32_t>();
        std::vector<SkinDye> dyes;
        for (uint8_t k = 0, nd = r.one<uint8_t>(); k < nd && r.ok; ++k) {
            uint32_t rec[2] = {0, 0};
            float v[20] = {};
            r.get(rec, 4, 2);
            r.get(v, 4, 20);
            SkinDye d{rec[0], rec[1], {}};
            for (size_t m = 0; m < 4; ++m) d.shifts[m] = {v[5 * m], v[5 * m + 1], v[5 * m + 2], v[5 * m + 3], v[5 * m + 4]};
            dyes.push_back(d);
        }
        outfit_dyes.emplace_back(skin, std::move(dyes));
    }
    std::vector<std::pair<uint32_t, std::string>> file_names;
    for (uint32_t i = 0, n = r.count(5); i < n && r.ok; ++i) {
        const uint32_t file = r.one<uint32_t>();
        const uint8_t len = r.one<uint8_t>();
        if (len > kMaxFileNameLength) r.ok = false;
        std::string name(r.ok ? len : 0, '\0');
        if (!name.empty()) r.get(name.data(), 1, name.size());
        file_names.emplace_back(file, std::move(name));
    }
    ContentTextNames names;
    std::span<const char> rest(bytes.data() + r.at, r.ok ? r.end - r.at : 0);
    ContentProfessions professions_read;
    r.ok = r.ok && names.load(rest) && professions_read.load(rest);
    r.at = r.end - rest.size();
    std::vector<std::pair<uint32_t, std::vector<ArmorEffect>>> armor_effects_read;
    for (uint32_t i = 0, n = r.count(5); i < n && r.ok; ++i) {
        const uint32_t skin = r.one<uint32_t>();
        const uint8_t ne = r.one<uint8_t>();
        if (ne > kMaxArmorEffects) r.ok = false;
        std::vector<ArmorEffect> effects(r.ok ? ne : 0);
        for (ArmorEffect& e : effects) {
            uint64_t bones[2] = {0, 0};
            float v[2] = {1, 1};
            e.when = r.one<uint8_t>();
            e.file = r.one<uint32_t>();
            r.get(bones, 8, 2);
            r.get(v, 4, 2);
            e.glow = r.one<uint32_t>();
            e.at = bones[0], e.clip = bones[1], e.scale = v[0], e.speed = v[1];
        }
        armor_effects_read.emplace_back(skin, std::move(effects));
    }
    std::vector<std::pair<uint64_t, uint32_t>> own_sounds;
    for (uint32_t i = 0, n = r.count(12); i < n && r.ok; ++i) {
        const uint64_t object = r.one<uint64_t>();
        own_sounds.emplace_back(object, r.one<uint32_t>());
    }
    const auto get_shown = [&](ShownEffect& e) {
        uint8_t bits[4] = {};
        uint32_t n32[3] = {};
        uint64_t bones[2] = {};
        float v[5] = {};
        r.get(bits, 1, 4);
        r.get(n32, 4, 3);
        r.get(bones, 8, 2);
        r.get(v, 4, 5);
        e.shows.when = bits[0], e.races = bits[1], e.sexes = bits[2];
        e.off_hand = bits[3] & 1, e.stays = bits[3] & 2, e.fades = bits[3] & 4;
        e.shows.file = n32[0], e.pause_ms = n32[1], e.length_ms = n32[2];
        e.shows.at = bones[0], e.shows.clip = bones[1], e.shows.scale = v[0], e.shows.speed = v[1];
        e.offset = {v[2], v[3], v[4]};
    };
    std::map<std::pair<ShownBy, uint64_t>, std::vector<ShownEffect>> shown_read;
    const uint32_t count19 = r.one<uint32_t>();
    for (uint32_t i = 0; r.ok && i < count19; ++i) {
        const uint8_t by = r.one<uint8_t>();
        const uint64_t id = r.one<uint64_t>();
        const uint8_t ne = r.one<uint8_t>();
        if (ne > kMaxShownEffects || by < 1 || by > static_cast<uint8_t>(ShownBy::Fixed)) r.ok = false;
        std::vector<ShownEffect> effects(r.ok ? ne : 0);
        for (ShownEffect& e : effects) get_shown(e);
        if (r.ok) shown_read[{static_cast<ShownBy>(by), id}] = std::move(effects);
    }
    std::map<uint64_t, std::vector<ShownSound>> emote_sounds_read;
    for (uint32_t i = 0, n = r.count(9); i < n && r.ok; ++i) {
        const uint64_t clip = r.one<uint64_t>();
        const uint8_t ns = r.one<uint8_t>();
        if (ns > kMaxShownEffects) r.ok = false;
        std::vector<ShownSound> sounds(r.ok ? ns : 0);
        for (ShownSound& s : sounds) {
            get_shown(s.by);
            s.script = r.one<uint32_t>();
            s.delay_ms = r.one<uint32_t>();
            for (uint8_t c = r.one<uint8_t>(); c && r.ok; --c) {
                const uint64_t name = r.one<uint64_t>();
                s.cues.emplace_back(name, r.one<float>());
            }
        }
        if (r.ok) emote_sounds_read[clip] = std::move(sounds);
    }
    // The next section goes here.
    if (!r.ok || r.at != r.end) return false;  // a short record, or bytes nothing accounts for

    invalidate_reverse();
    g_map.reserve(g_map.size() + map.size());
    for (auto& [k, v] : map) g_map[k] = std::move(v);
    for (auto& [item, links] : item_links) g_item_links[item] = std::move(links);
    for (const auto& [skin, token] : tokens) g_skin_tokens[skin] = token;
    for (Palette& pal : palettes) {
        const uint32_t id = pal.id;
        g_palettes[id] = std::move(pal);
    }
    for (const ArmorSkinFacts& a : armor) g_armor[a.skin_id] = a;
    for (SkinList& l : lists) g_skin_lists.push_back(std::move(l));
    for (AchievementSkins& l : achievements) g_achievement_skins.push_back(std::move(l));
    g_outfit_skins.insert(g_outfit_skins.end(), outfit_skins.begin(), outfit_skins.end());
    std::sort(g_outfit_skins.begin(), g_outfit_skins.end());
    g_outfit_skins.erase(std::unique(g_outfit_skins.begin(), g_outfit_skins.end()), g_outfit_skins.end());
    for (auto& [skin, dyes] : back_dyes) g_back_dyes[skin] = std::move(dyes);
    for (auto& [skin, models] : back_models) g_back_models[skin] = std::move(models);
    for (const auto& [skin, facts] : skin_facts) g_skin_facts[skin] = facts;
    for (const auto& [object, file] : own_sounds) g_own_sounds[object] = file;
    for (auto& [outfit, skins] : outfits) g_outfits[outfit] = std::move(skins);
    for (auto& [skin, dyes] : outfit_dyes) g_outfit_dyes[skin] = std::move(dyes);
    for (auto& [skin, effects] : armor_effects_read) g_armor_effects[skin] = std::move(effects);
    for (auto& [of, effects] : shown_read) g_shown[of] = std::move(effects);
    for (auto& [clip, sounds] : emote_sounds_read) g_emote_sounds[clip] = std::move(sounds);
    sort_armor();
    for (auto& [file, name] : file_names) g_fileid_name[file] = std::move(name);
    set_text_names(std::move(names));
    g_texts_failed = false;
    set_professions(std::move(professions_read));
    g_revision = rev;
    return !g_map.empty() || !g_palettes.empty() || !g_armor.empty();
}

} // namespace castlemist::cmap
