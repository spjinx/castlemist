/// @file
/// @brief What the Character Creation editor puts in a slot: a pasted or typed
///        source (model file, skin id, item id or chat link) resolved to the
///        model files that can fill the slot.
/// @ingroup ui
///
/// Pure: the archive, the content map and the Composite file come in as
/// Lookups, so the rules are tested data-free (test_ui_char_editor.cpp) and the
/// controller (char_editor.cpp) wires them to cmap and composite. Nothing here
/// decodes a chat link itself: format/chat_link does; this only refuses what it
/// would accept for diagnosis but is not one exact link (see parse_pasted).
///
/// Paste rules after upstream castlemist 5028893's characterLookup (Ridwan
/// Hidayatullah, MIT), widened to item and outfit links and re-checked against
/// our decoder; see docs/research/character-editor.md.

#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "castlemist/render/character_rig.h"

namespace castlemist::ui::char_editor {

using Slot = castlemist::render::character::Slot;

/// Where a slot's text comes from (the editor's Source chooser).
enum class SourceKind : int { ModelFile, Skin, Item, ChatLink, Outfit, Count };
const char* source_label(SourceKind kind);

/// One pasted or typed value, checked strictly.
struct Pasted {
    enum class Kind { None, Number, SkinLink, ItemLink, OutfitLink };
    Kind kind = Kind::None;
    uint32_t id = 0;         ///< the number, or the link's skin / item / outfit id; 0 when rejected
    uint32_t item_skin = 0;  ///< an item link's skin override (flag 0x80), 0 if none
    std::string error;       ///< why it was rejected, when kind is None
    bool ok() const { return kind != Kind::None; }
};

/// Trims ASCII white space and no-break spaces (U+00A0, as UTF-8), then takes
/// either a positive decimal number that fits 32 bits, or exactly one chat link
/// -- "[&...]", "&..." or the bare base64 -- that is canonical base64 (no stray
/// characters, padding only at the end, re-encodes to itself) and one of:
///  - a skin link (0x0A) or outfit link (0x0B): 5 bytes, reserved byte 0, id > 0;
///  - an item link (0x02): quantity >= 1, item id > 0, no unknown flag bits, and
///    exactly the bytes its flags announce, each skin / upgrade id > 0 with its
///    reserved byte 0.
/// Anything else is rejected with a reason.
Pasted parse_pasted(std::string_view utf8);

/// The archive and content map, as the resolver needs them.
struct Lookups {
    /// cmap::resolve_all: the asset fileIds of a content object.
    std::function<std::vector<uint32_t>(uint32_t content_type, uint32_t id)> assets;
    /// cmap::item_links: the (content type, id) appearances an item grants.
    std::function<std::vector<std::pair<uint32_t, uint32_t>>(uint32_t item_id)> item_appearances;
    /// cmap::skin_token: a skin's Composite appearance token, 0 if none.
    std::function<uint64_t(uint32_t skin_id)> skin_token;
    /// The current race's Composite models for an appearance token in a slot:
    /// the piece's base mesh, then its overlap mesh. Empty when the race has none.
    std::function<std::vector<uint32_t>(uint64_t token, Slot slot)> race_models;
    /// The current race's models for an outfit's pieces, the coat first. Empty when it has none.
    std::function<std::vector<uint32_t>(uint32_t outfit_id)> outfit_models;
    /// Whether a fileId is a model (MODL) in the archive.
    std::function<bool(uint32_t file_id)> is_model;
};

/// A slot's source, resolved.
struct Resolution {
    std::vector<uint32_t> models;  ///< candidate model fileIds, best first, no repeats
    uint32_t appearance = 0;       ///< the skin / outfit id it went through, 0 for a model file
    bool outfit = false;           ///< an outfit: models are all worn, and appearance is its id
    std::string note;              ///< how it resolved, or why it did not
    bool ok() const { return !models.empty(); }
};

/// Resolves @p text, read as @p kind, for @p slot. A chat link is accepted
/// whatever the kind (it says what it is); ChatLink accepts only a link. A skin
/// in a Composite slot goes through its token to the current race's piece; a
/// skin with no token, or in a socket slot, through its own model assets. An
/// item tries a link's own skin override first, then every appearance it
/// grants, and keeps the first that resolves. An outfit goes in Slot::Outfit only.
Resolution resolve_source(Slot slot, SourceKind kind, std::string_view text, const Lookups& lookups);

/// Steps @p current through @p candidates by @p step (+1 / -1), wrapping. A
/// current value not in the list starts from the first (step +1) or last
/// (step -1) candidate. 0 when the list is empty.
uint32_t step_candidate(const std::vector<uint32_t>& candidates, uint32_t current, int step);

} // namespace castlemist::ui::char_editor
