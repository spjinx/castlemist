/// @file
/// @brief Which models are gadgets: things a player can use or break (chests, doors, siege weapons).
///        A gadget is a content object of type 199; it names its model and its kind.
///
/// docs/research/gw2-engine-model-parts.md, chapter 6, says how the fields were found. No I/O here:
/// the packs come through a callback, so this runs on any thread.
#pragma once

#include "castlemist/format/content_object_store.h"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace castlemist::cschema {

inline constexpr uint32_t kGadgetType = 199;

/// @brief The gadgets of an archive, by their model.
struct GadgetTable {
    /// Model file id -> the kinds of the gadgets that use it, each once, ascending. A chest's model
    /// can be a container in one place and a resource in another.
    std::unordered_map<uint32_t, std::vector<uint32_t>> kinds;
    /// Model file id -> the picture of the ring on its ground, for the capture points that name one. The
    /// server can send another.
    std::unordered_map<uint32_t, uint32_t> rings;
    size_t gadgets = 0;   ///< objects read
    size_t lost = 0;      ///< objects without a model where one is expected (a game patch moved the field)

    /// The kinds of @p model's gadgets; null when it is no gadget.
    const std::vector<uint32_t>* find(uint32_t model) const {
        const auto it = kinds.find(model);
        return it == kinds.end() ? nullptr : &it->second;
    }
};

/// @brief Reads the gadgets of every content pack, from the root pack on. Empty when there is no root
///        pack. @p stop is asked before each pack; true ends it with an empty table.
GadgetTable read_gadgets(const ReadContentPack& read_pack, const std::function<bool()>& stop = {});

/// @brief The word for a gadget's kind: "container", "door", "turret", ... "" for a kind whose
///        meaning is not known.
const char* gadget_kind_word(uint32_t kind);

/// @brief "Gadget: container, resource"; just "Gadget" when no kind is known.
std::string gadget_label(const std::vector<uint32_t>& kinds);

} // namespace castlemist::cschema
