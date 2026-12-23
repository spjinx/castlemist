/// @file
/// @brief What one decompressed archive payload is, in the browser's own words: the one
///        function the command-line tools ask.
/// @ingroup extract
///
/// identify_payload() runs, in order, the code the index builder and the browser run:
///   1. the index's sniffer (db/sniff.h sniff_payload(), payload_magic()): type,
///      container and magic, as `entries` stores them;
///   2. the index's clue reader (read_index_clues(), for the entries is_clue_entry()
///      names): the fact `entry_facts` stores, a text file's kind or a model's parts;
///   3. the catalogue's classification (db/entry_kind.h classify(), type_label(),
///      file_extension()): the category, the Type column's label, and the extension.
/// Nothing here decides a type on its own, so `gw2dat_cli sniff` and the browser cannot
/// disagree about bytes they both read. What the browser knows from other entries (a
/// string table's language, a font's glyph pages, a rig an animation set uses) is not
/// in one payload: EntryContext carries it when the caller has it.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "castlemist/db/entry_kind.h"

namespace castlemist::extract {

/// What other entries say of one entry (the index's entry_links). All unknown by default.
struct EntryContext {
    bool glyphs = false;                 ///< a bitmap font table lists it as a glyph page
    int language = -1;                   ///< a string table's GameLanguage; -1 unknown
    uint32_t rig_file_id = 0;            ///< informational: classify() takes the flag below
    bool rig_has_animation_set = false;  ///< its rig is one an animation set uses
};

/// @brief One payload as the index and the catalogue describe it.
struct EntryIdentity {
    /// type, container, magic, geom, size, fact, width and height as the index would
    /// store them (base_id is the caller's to set).
    db::CatalogInput input;
    db::Kind kind = db::Kind::Unknown;  ///< classify(input)
    std::string category;               ///< kind_path(kind): "Texts / Text / JavaScript"
    std::string label;                  ///< type_label(input, kind): the browser's Type column
    std::string extension;              ///< file_extension(input): ".js"; names the bytes as stored
    /// The entry is one the clue reader reads (is_clue_entry()) and it did. False with
    /// @ref facts_wanted true: the template is missing or lacks the layout, or the bytes
    /// are invalid; the kind is then the parent category, as in an index without facts.
    bool facts_read = false;
    bool facts_wanted = false;          ///< is_clue_entry(type, container)
    /// The sound the browser's preview plays from a payload the index calls "binary", or
    /// from an "mp3" that is an ID3 tag and then a packed sound
    /// (audio::isAudio() and audio::extract(), as extract_entry() runs them): the first
    /// decodable clip's extension without the dot, "mp3" / "ogg" / ...; empty when there
    /// is none, and for every other type (their sound is named by container or fact).
    std::string preview_audio;
};

/// @brief Identify one decompressed payload.
/// @param bytes The entry's decompressed bytes.
/// @param tpl   The struct template (gw2_packfile.json), or null: a model's parts and
///              a manifest need it; text, images and sounds do not.
/// @param ctx   What other entries say of this one, when known.
/// Never throws: a payload a reader cannot take just has no fact.
EntryIdentity identify_payload(const std::vector<uint8_t>& bytes, const nlohmann::json* tpl = nullptr,
                               const EntryContext& ctx = {});

} // namespace castlemist::extract
