/// @file
/// @brief Skins of things that are not collectibles.h's: jade bots, mail carriers, the homestead's magic
///        door, fishing rods, gathering tools and finishers. Each with its icon, its models, its own
///        dyes and the item that gives it.
///
/// docs/research/gw2-more-skins.md says where each field was found and how it was checked.
/// Reads no window and no archive: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/collectibles.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::collect {

enum class MoreKind : uint8_t { JadeBot, MailCarrier, Door, FishingRod, Tool, Finisher };
inline constexpr size_t kMoreKinds = 6;
/// The content type of a kind's objects. Rods and tools are skins (66), as armor is.
uint32_t content_type(MoreKind kind);

/// What a MoreKind::Tool is for, as the game stores it.
enum class ToolUse : uint8_t { Sickle, Axe, Pick, Rod, Bait, Lure };
const char* tool_word(ToolUse use);   ///< "Sickle"

struct MoreSkin {
    MoreKind kind = MoreKind::JadeBot;
    ToolUse use = ToolUse::Sickle;     ///< rods and tools
    uint32_t id = 0;                   ///< the web API's id too
    cschema::ContentObjectId place;    ///< the object
    uint32_t name_text = 0;            ///< text numbers; 0: none
    uint32_t about_text = 0;
    uint32_t item = 0;                 ///< the item that gives it; 0: none
    uint32_t item_text = 0;            ///< that item's name
    uint32_t icon = 0;                 ///< file
    std::vector<uint32_t> models;      ///< files, the main one first
    std::vector<uint64_t> clips;       ///< by model: the clip its effect plays, as a name token; 0: none
    std::vector<uint32_t> sounds;      ///< by model: the sound script that it, or its effect, names; 0: none
    std::array<Dye, 4> dyes{};         ///< what it wears by itself: doors only
};

/// How an effect holds its model on a character.
struct HeldModel {
    uint64_t bone = 0;                 ///< the character's bone, as a name token
    uint64_t clip = 0;                 ///< the model's clip it plays, as a name token; 0: none
    uint32_t sound = 0;                ///< its sound script; 0: none
};

struct MoreSkins {
    std::vector<MoreSkin> list;        ///< by kind, then by id
    std::unordered_map<uint32_t, HeldModel> gliders;   ///< by a glider's model file
    std::string error;                 ///< why the list is empty
    bool stopped = false;
};

/// Reads them all, as load_collectibles() does.
MoreSkins load_more_skins(const cschema::ReadContentPack& read_pack, const std::function<void(size_t)>& progress = {},
                          const std::function<bool()>& stop = {});

} // namespace castlemist::collect
