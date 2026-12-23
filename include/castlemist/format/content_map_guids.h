/// @file
/// @brief Which map file a content map GUID names: the map objects (content type 45)
///        of the cntc content database, keyed by their GUID.
/// @ingroup format
///
/// The Game Content Portal (portal_manifest.h) names its maps by the content's GUID,
/// not by file. The content database holds one object per map: its GUID sits at the
/// offset the root pack's type table gives for type 45 (ContentTypeInfo::guid_offset),
/// its map file is the shared fileRefs entry at +104, its codename the pack string at
/// +176 (content_schema.h decode_map_fields). The fileRefs table is carried by one
/// pack, the first that declares one (content_map.cpp does the same).
///
/// The packs are given one at a time, in file id order, so the 32 packs (some 300 MB
/// decompressed) never sit in memory together.

#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "castlemist/format/portal_manifest.h"

namespace castlemist::format {

struct ContentMapRef {
    ContentGuid guid{};
    uint32_t uid = 0;           ///< +20
    uint32_t data_id = 0;       ///< +40: the API map id
    uint32_t map_file_id = 0;   ///< 0 when the reference did not resolve
    std::string codename;       ///< UTF-8; "" when none
    uint32_t type = 0xff;       ///< +44: the map type, as the mMet list has it; 0xff when absent
    uint32_t name_text = 0;     ///< +360: the text id of the map's name (map_names.h); 0 when none
};

/// The map file of 2026-12 that stands in for maps without one of their own: a
/// 6,144-unit square (parm rect -3072..3072 on X and Y) named "Dummy". 146 portal
/// start points name map objects that point at it; 130 of them lie outside that
/// square, so the placeholder has no spot to show for them
/// (tests/test_format_portal_manifest_dat.cpp checks the rect against the map file).
inline constexpr uint32_t kContentPlaceholderMapFile = 184799;
inline constexpr float kContentPlaceholderHalfSize = 3072.0f;
/// Whether @p ref names that placeholder: its map file, or the codename "Dummy".
bool content_map_placeholder(const ContentMapRef& ref);
/// Whether map-space point @p pos cannot be shown on the map @p ref names: it is the
/// placeholder and the point lies outside its square.
bool content_map_spot_unavailable(const ContentMapRef& ref, const float pos[3]);

class ContentMapDirectory {
public:
    /// Reads the map objects of one decompressed cntc pack. Packs that are not cntc or
    /// do not parse are counted and skipped.
    void add_pack(const std::vector<uint8_t>& bytes);
    /// Resolves what needs every pack (the GUID offset, the shared fileRefs). Call once,
    /// after the last add_pack().
    void finish();

    const std::vector<ContentMapRef>& maps() const { return maps_; }
    /// The map object with @p guid, or null.
    const ContentMapRef* find(const ContentGuid& guid) const;

    size_t packs_read() const { return packs_; }
    size_t packs_skipped() const { return skipped_; }
    /// Map objects left out because their GUID lies past their end (or the offset is
    /// out of reach): not in maps(), so find() cannot match them.
    size_t unreadable() const { return unreadable_; }
    /// Why GUIDs are not known ("" when they are): no type table, or no GUID offset for
    /// the map type.
    const std::string& note() const { return note_; }

private:
    struct Pending {
        std::vector<uint8_t> head;   ///< the object's first bytes, enough for the GUID
        uint32_t file_ref_index = 0;
        ContentMapRef ref;
    };
    std::vector<Pending> pending_;
    std::vector<ContentMapRef> maps_;
    std::vector<uint32_t> file_refs_;
    std::optional<uint32_t> guid_offset_;
    bool have_types_ = false;
    size_t packs_ = 0, skipped_ = 0, unreadable_ = 0;
    std::string note_;
};

} // namespace castlemist::format
