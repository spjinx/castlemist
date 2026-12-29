/// @file
/// @brief identify_payload() (castlemist/extract/entry_identity.h): the index's sniffer,
///        its clue reader and the catalogue's classification, run on one payload.

#include "castlemist/extract/entry_identity.h"

#include <nlohmann/json.hpp>

#include "castlemist/db/catalog_facts.h"
#include "castlemist/db/index_builder.h"
#include "castlemist/db/sniff.h"
#include "castlemist/extract/name_guess.h"
#include "castlemist/native/gw2_audio.hpp"

namespace castlemist::extract {

EntryIdentity identify_payload(const std::vector<uint8_t>& bytes, const nlohmann::json* tpl, const EntryContext& ctx) {
    namespace db = castlemist::db;
    EntryIdentity id;
    db::CatalogInput& e = id.input;

    // 1. The index's sniffer: entries.type, entries.container, entries.magic.
    db::Sniff s = db::sniff_payload(bytes);
    e.type = std::move(s.type);
    e.container = std::move(s.container);
    e.magic = db::payload_magic(bytes);
    e.size = bytes.size();
    if (e.type == "packfile" && e.container == "MODL") {
        // The index's own chunk walk: the catalogue asks it for a GEOM row.
        for (const db::PayloadChunk& c : db::payload_chunks(bytes)) e.geom = e.geom || c.fourcc == "GEOM";
    }

    // 2. The index's clue reader: entry_facts.kind and the header's image size.
    id.facts_wanted = db::is_clue_entry(e.type, e.container);
    if (id.facts_wanted) {
        static const nlohmann::json no_template = nlohmann::json::object();
        db::EntryClues clues;
        try {
            read_index_clues(e.type, e.container, bytes, tpl ? *tpl : no_template, clues);
        } catch (const std::exception&) {
            clues = {};  // as the index builder counts it: Failed, no rows
        }
        if (clues.status == db::ClueRead::Ok) {
            id.facts_read = true;
            e.fact = clues.kind.substr(0, clues.kind.find(' '));  // without a model's words
            e.width = clues.width;
            e.height = clues.height;
            for (const db::ClueLink& l : clues.links)
                if (l.tag == db::kModelRigLinkTag && e.container == "MODL") e.rig_file_id = l.file_id;
        }
    }
    // What other entries say of this one (entry_links, in an index).
    e.glyphs = ctx.glyphs;
    if (ctx.rig_file_id) e.rig_file_id = ctx.rig_file_id;
    if (e.type == "strs" && ctx.language >= 0) e.fact = db::language_code(ctx.language);

    // 3. The catalogue: category, label, extension.
    id.kind = db::classify(e, ctx.rig_has_animation_set);
    id.category = db::kind_path(id.kind);
    id.label = db::type_label(e, id.kind);
    id.extension = db::file_extension(e);

    // A payload the index has no name for can still hold a sound the preview plays
    // (extract_entry(): isAudio(), then the embedded clips). So does an "mp3" that is an
    // ID3 tag in front of a packed sound (db/sniff.cpp is_mp3): its bytes are no MP3 file.
    const size_t tag = e.type == "mp3" ? castlemist::audio::detail::id3Size(bytes.data(), bytes.size()) : 0;
    const bool tagged_pack = tag && bytes.size() - tag >= 2 && bytes[tag] == 'P' && bytes[tag + 1] == 'F';
    if ((e.type == "binary" || tagged_pack) && castlemist::audio::isAudio(bytes.data(), bytes.size())) {
        for (const castlemist::audio::Clip& c : castlemist::audio::extract(bytes.data(), bytes.size())) {
            if (c.data.empty() || c.codec == castlemist::audio::CODEC_UNKNOWN) continue;
            id.preview_audio = castlemist::audio::fileExtension(c.codec) + 1;  // ".mp3" -> "mp3"
            break;
        }
    }
    return id;
}

} // namespace castlemist::extract
