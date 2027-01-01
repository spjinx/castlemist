/// @file
/// @brief Homestead and guild hall decorations out of the content packs: the model each one is
///        placed as, the clip it plays by itself, its sound, and the colours a homestead door wears.
///
/// A decoration is a gadget (castlemist/format/gadgets.h) with an entry in one of two lists: type 30
/// for homesteads, type 27 for guild halls. docs/research/gw2-engine-gadgets.md says how the fields
/// were found. No I/O here: the packs come through a callback, on several threads.
#pragma once

#include "castlemist/format/content_object_store.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::cschema {

inline constexpr uint32_t kHomesteadDecorationType = 30;
inline constexpr uint32_t kGuildDecorationType = 27;
inline constexpr uint32_t kDoorSkinType = 42;

/// @brief One decoration, with what its gadget says. A file of 0: none.
struct Decoration {
    uint32_t id = 0;
    uint32_t model = 0;       ///< the gadget's: what stands in the world
    uint32_t own_model = 0;   ///< the entry's own, for the preview in the list; not the same on ten
    uint32_t kind = 0;        ///< the gadget's kind (gadget_kind_word)
    uint32_t sound = 0;       ///< the gadget's sound script (AMSP)
    uint64_t clip = 0;        ///< the clip it plays by itself, by name; 0: none. Homesteads only
};

/// @brief A look of the homestead's door: its model and the colours it wears until others are picked.
struct DoorSkin {
    uint32_t id = 0;
    uint32_t model = 0;
    std::array<uint32_t, 4> dyes{};       ///< dye ids, by channel; 0: none
    std::array<uint32_t, 4> materials{};  ///< by channel: which of a dye's shifts (0 cloth, 1 leather, 2 metal)
};

/// @brief The two lists of an archive, by the number a layout file names (they overlap), and the doors.
struct DecorationTable {
    std::unordered_map<uint32_t, Decoration> homestead, guild;
    std::vector<DoorSkin> doors;   ///< by id
    std::string error;             ///< why it is empty
    bool stopped = false;

    bool empty() const { return homestead.empty() && guild.empty(); }
    const Decoration* find(bool guild_hall, uint32_t id) const {
        const auto& list = guild_hall ? guild : homestead;
        const auto it = list.find(id);
        return it == list.end() ? nullptr : &it->second;
    }
    /// The door skin that uses @p model; null for any other model.
    const DoorSkin* door(uint32_t model) const {
        for (const DoorSkin& d : doors)
            if (model && d.model == model) return &d;
        return nullptr;
    }
};

/// @brief Reads them all. @p read_pack is called on up to eight threads at once; @p stop is asked
///        before each pack.
DecorationTable read_decorations(const ReadContentPack& read_pack, const std::function<bool()>& stop = {});

} // namespace castlemist::cschema
