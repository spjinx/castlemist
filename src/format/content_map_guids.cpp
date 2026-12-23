/// @file
/// @brief Content map GUID -> map file (castlemist/format/content_map_guids.h).

#include "castlemist/format/content_map_guids.h"

#include "castlemist/format/content_schema.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <span>

namespace castlemist::format {
namespace {

constexpr size_t kHeadBytes = 512;      ///< kept per map object until the GUID offset is known

constexpr size_t kTypeOffset = 44, kNameTextOffset = 360;   // map_names.h says how both were checked

uint32_t u32_at(std::span<const uint8_t> b, size_t at, uint32_t absent) {
    uint32_t v = absent;
    if (b.size() >= at + 4) std::memcpy(&v, b.data() + at, 4);
    return v;
}

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string s(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

} // namespace

void ContentMapDirectory::add_pack(const std::vector<uint8_t>& bytes) {
    const auto pack = cschema::parse_content_pack(bytes);
    if (!pack) {
        ++skipped_;
        return;
    }
    ++packs_;
    if (!have_types_ && pack->metadata.type_infos && pack->metadata.type_infos->size() > cschema::CONTENT_TYPE_MAPS) {
        have_types_ = true;
        guid_offset_ = (*pack->metadata.type_infos)[cschema::CONTENT_TYPE_MAPS].guid_offset;
    }
    if (file_refs_.empty() && !pack->file_refs.empty()) file_refs_ = pack->file_refs;
    for (const cschema::ContentObject& o : cschema::get_objects_of_type(*pack, cschema::CONTENT_TYPE_MAPS)) {
        Pending p;
        p.head.assign(o.bytes.begin(), o.bytes.begin() + static_cast<ptrdiff_t>(std::min(o.bytes.size(), kHeadBytes)));
        const cschema::MapFields f = cschema::decode_map_fields(o, *pack);
        p.file_ref_index = f.map_data_file_ref_index;   // UINT32_MAX when the object is too short
        p.ref.uid = o.unique_id();
        p.ref.data_id = o.data_id();
        p.ref.codename = utf8(f.codename);
        p.ref.type = u32_at(o.bytes, kTypeOffset, 0xff);
        p.ref.name_text = u32_at(o.bytes, kNameTextOffset, 0);
        pending_.push_back(std::move(p));
    }
}

void ContentMapDirectory::finish() {
    maps_.clear();
    unreadable_ = 0;
    if (!have_types_) note_ = "no pack carries the content type table";
    else if (!guid_offset_) note_ = "the type table gives maps no GUID";
    for (Pending& p : pending_) {
        if (p.file_ref_index < file_refs_.size()) p.ref.map_file_id = file_refs_[p.file_ref_index];
        if (guid_offset_) {
            // The offset comes from the pack: compared against size - 16, so no sum can wrap.
            const size_t at = *guid_offset_;
            if (p.head.size() < 16 || at > p.head.size() - 16) {
                ++unreadable_;   // no GUID to key it by: find() could only match it wrongly
                continue;
            }
            std::memcpy(p.ref.guid.data(), p.head.data() + at, 16);
        }
        maps_.push_back(std::move(p.ref));
    }
    if (guid_offset_ && unreadable_ && maps_.empty()) note_ = "no map object is long enough for its GUID";
    pending_.clear();
    pending_.shrink_to_fit();
}

bool content_map_placeholder(const ContentMapRef& ref) {
    return ref.map_file_id == kContentPlaceholderMapFile || ref.codename == "Dummy";
}

bool content_map_spot_unavailable(const ContentMapRef& ref, const float pos[3]) {
    if (!content_map_placeholder(ref)) return false;
    const float h = kContentPlaceholderHalfSize;
    return !(pos[0] >= -h && pos[0] <= h && pos[1] >= -h && pos[1] <= h);   // NaN counts as outside
}

const ContentMapRef* ContentMapDirectory::find(const ContentGuid& guid) const {
    if (!guid_offset_) return nullptr;
    for (const ContentMapRef& m : maps_)
        if (m.guid == guid) return &m;
    return nullptr;
}

} // namespace castlemist::format
