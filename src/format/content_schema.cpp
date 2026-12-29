#include "castlemist/format/content_schema.h"

#include "castlemist/core/bytes.h"
#include "castlemist/format/content_map.h"

#include <algorithm>
#include <array>
#include <utility>

namespace castlemist::cschema {
namespace {

using core::Bytes;

constexpr size_t kDescriptorBytes = 4 + 11 * 12;  // flags + 11 array descriptors
constexpr uint32_t kAbsent = UINT32_MAX;
constexpr size_t kMaxNamespaceName = 300;  // Same UTF-16 limit as the cntc string reader.
// Allow growth beyond the observed root tables while bounding heap use per
// optional table, including copies of names that point to the same bytes.
constexpr size_t kMaxMetadataTableBytes = 8 * 1024 * 1024;

uint32_t read_u32(std::span<const uint8_t> bytes, size_t offset) {
    return Bytes(bytes.data(), bytes.size()).u32(offset);
}

Bytes content_main(std::span<const uint8_t> bytes) {
    const Bytes pf(bytes.data(), bytes.size());
    if (!pf.match(0, "PF", 2) || !pf.match(8, "cntc", 4) || !(pf.u16(2) & 4)) return {};
    size_t pos = pf.u16(6);
    if (pos < 12) return {};
    while (pf.has(pos, 16)) {
        const size_t size = pf.u32(pos + 4);
        if (size < 8 || !pf.has(pos + 8, size)) return {};
        if (pf.match(pos, "Main", 4)) {
            if (size - 8 < kDescriptorBytes) return {};
            return Bytes(pf.data() + pos + 16, size - 8);
        }
        pos += 8 + size;
    }
    return {};
}

// Resolve a signed delta without overflowing on INT64_MIN or INT64_MAX.
std::optional<size_t> relative_target(const Bytes& main, size_t field, int64_t rel) {
    if (!main.has(field, 8)) return std::nullopt;
    if (rel < 0) {
        const uint64_t back = uint64_t{0} - static_cast<uint64_t>(rel);
        if (back > field) return std::nullopt;
        return field - static_cast<size_t>(back);
    }
    if (rel == 0 || static_cast<uint64_t>(rel) > main.size() - field) return std::nullopt;
    return field + static_cast<size_t>(rel);
}

struct Array {
    size_t offset = 0;
    uint32_t count = 0;
};

std::optional<Array> array(const Bytes& main, size_t index, size_t stride) {
    const size_t desc = 4 + index * 12;
    const uint32_t count = main.u32(desc);
    if (count == 0) return Array{};
    const auto target = relative_target(main, desc + 4, main.i64(desc + 4));
    if (!target || *target < kDescriptorBytes || count > (main.size() - *target) / stride) {
        return std::nullopt;
    }
    return Array{*target, count};
}

std::optional<uint32_t> present(uint32_t value) {
    if (value == kAbsent) return std::nullopt;
    return value;
}

std::optional<std::vector<ContentTypeInfo>> read_type_infos(const Bytes& main) {
    constexpr size_t kTypeStride = 17;
    const auto types = array(main, 0, kTypeStride);
    if (!types || types->count > kMaxMetadataTableBytes / sizeof(ContentTypeInfo)) {
        return std::nullopt;
    }

    std::vector<ContentTypeInfo> out;
    out.reserve(types->count);
    for (uint32_t i = 0; i < types->count; ++i) {
        const size_t p = types->offset + i * kTypeStride;
        out.push_back({
            present(main.u32(p)), present(main.u32(p + 4)), present(main.u32(p + 8)),
            present(main.u32(p + 12)), main.u8(p + 16) != 0,
        });
    }
    return out;
}

std::optional<std::vector<ContentNamespace>> read_namespaces(const Bytes& main) {
    constexpr size_t kNamespaceStride = 16;
    const auto namespaces = array(main, 1, kNamespaceStride);
    if (!namespaces || namespaces->count > kMaxMetadataTableBytes / sizeof(ContentNamespace)) {
        return std::nullopt;
    }

    size_t remaining = kMaxMetadataTableBytes - namespaces->count * sizeof(ContentNamespace);
    std::vector<ContentNamespace> out;
    out.reserve(namespaces->count);
    for (uint32_t i = 0; i < namespaces->count; ++i) {
        const size_t p = namespaces->offset + i * kNamespaceStride;
        ContentNamespace ns;
        ns.domain = main.u32(p + 8);
        ns.parent_index = present(main.u32(p + 12));
        if (ns.parent_index && *ns.parent_index >= namespaces->count) return std::nullopt;
        const int64_t rel = main.i64(p);
        if (rel != 0) {
            const auto target = relative_target(main, p, rel);
            if (!target || *target < kDescriptorBytes) return std::nullopt;
            std::array<char16_t, kMaxNamespaceName> code;
            size_t length = 0;
            size_t q = *target;
            for (; length < code.size() && main.has(q, 2); ++length, q += 2) {
                const uint16_t unit = main.u16(q);
                if (unit == 0) break;
                code[length] = static_cast<char16_t>(unit);
            }
            if (!main.has(q, 2) || main.u16(q) != 0) return std::nullopt;
            if (length != 0) {
                const size_t bytes = (length + 1) * sizeof(char16_t);
                if (bytes > remaining) return std::nullopt;
                remaining -= bytes;
                ns.name_code.assign(code.data(), length);
            }
        }
        out.push_back(std::move(ns));
    }
    return out;
}

std::vector<std::wstring> read_strings(const Bytes& main, const Array& strings,
                                       size_t max_count, size_t max_length) {
    const size_t count = std::min<size_t>(strings.count, max_count);
    std::vector<std::wstring> out;
    out.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const size_t p = strings.offset + i * 8;
        const auto target = relative_target(main, p, main.i64(p));
        std::wstring s;
        if (target) {
            for (size_t q = *target; s.size() < max_length && main.has(q, 2); q += 2) {
                const uint16_t ch = main.u16(q);
                if (ch == 0) break;
                s.push_back(static_cast<wchar_t>(ch));
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

constexpr uint32_t kItemSkinFixupHint = 176;  // t3d's ITEM_SKIN_FIXUP_HINT
constexpr uint32_t kPackSearchSpan = 64;      // t3d's PACK_SEARCH_SPAN

} // namespace

uint32_t ContentObject::unique_id() const { return read_u32(bytes, CONTENT_UID_OFFSET); }
uint32_t ContentObject::data_id() const { return read_u32(bytes, CONTENT_DATA_ID_OFFSET); }

uint32_t decode_fileref_pair(std::span<const uint8_t> data, size_t at) {
    const Bytes bytes(data.data(), data.size());
    if (!bytes.has(at, 4)) return 0;
    return core::decode_fileref(bytes.u16(at), bytes.u16(at + 2));
}

std::optional<ContentMetadata> parse_content_metadata(std::span<const uint8_t> d) {
    const Bytes main = content_main(d);
    if (main.empty()) return std::nullopt;
    return ContentMetadata{read_type_infos(main), read_namespaces(main)};
}

std::optional<std::vector<ContentTypeInfo>> parse_content_type_infos(std::span<const uint8_t> d) {
    const Bytes main = content_main(d);
    return main.empty() ? std::nullopt : read_type_infos(main);
}

namespace {

std::vector<uint32_t> read_file_refs(const Bytes& main, const Array& refs) {
    const std::span<const uint8_t> bytes(main.data(), main.size());
    std::vector<uint32_t> out;
    out.reserve(refs.count);
    for (uint32_t i = 0; i < refs.count; ++i) {
        const size_t p = refs.offset + static_cast<size_t>(i) * 8;
        const auto target = relative_target(main, p, main.i64(p));
        out.push_back(target ? decode_fileref_pair(bytes, *target) : 0u);
    }
    return out;
}

} // namespace

std::optional<std::vector<uint32_t>> parse_content_file_refs(std::span<const uint8_t> d) {
    const Bytes main = content_main(d);
    if (main.empty()) return std::nullopt;
    const auto refs = array(main, 2, 8);
    if (!refs) return std::nullopt;
    return read_file_refs(main, *refs);
}

std::optional<std::vector<std::wstring>> parse_content_strings(std::span<const uint8_t> d,
                                                               size_t max_count, size_t max_length) {
    const Bytes main = content_main(d);
    if (main.empty()) return std::nullopt;
    const auto strings = array(main, 9, 8);
    if (!strings) return std::nullopt;
    return read_strings(main, *strings, max_count, max_length);
}

std::vector<std::string> content_type_warnings(std::span<const ContentTypeInfo> type_infos) {
    static_assert(CONTENT_TYPE_ITEMS == cmap::CONTENT_TYPE_ITEM);
    static_assert(CONTENT_TYPE_SKINS == cmap::CONTENT_TYPE_SKIN);
    constexpr struct {
        uint32_t type;
        const char* name;
        std::optional<uint32_t> data_id_offset;
    } expected[] = {
        {cmap::CONTENT_TYPE_COLOR, "Color", CONTENT_DATA_ID_OFFSET},
        {cmap::CONTENT_TYPE_ITEM, "Item", CONTENT_DATA_ID_OFFSET},
        {CONTENT_TYPE_MAPS, "Map", CONTENT_DATA_ID_OFFSET},
        {cmap::CONTENT_TYPE_OUTFIT, "Outfit", CONTENT_DATA_ID_OFFSET},
        {cmap::CONTENT_TYPE_SKIN, "Skin", CONTENT_DATA_ID_OFFSET},
        {cmap::CONTENT_TYPE_PALETTE, "Palette", std::nullopt},
        {cmap::CONTENT_TYPE_CONTAINER, "Container", std::nullopt},
        {cmap::CONTENT_TYPE_MOUNT_SKIN, "Mount Skin", CONTENT_DATA_ID_OFFSET},
    };

    const auto describe = [](std::optional<uint32_t> offset) -> std::string {
        return offset ? "+" + std::to_string(*offset) : "absent";
    };
    std::vector<std::string> warnings;
    for (const auto& e : expected) {
        const auto label = [&] {
            return std::string(e.name) + " (type " + std::to_string(e.type) + ")";
        };
        if (e.type >= type_infos.size()) {
            warnings.push_back(label() + " is missing from the type list");
            continue;
        }
        const ContentTypeInfo& actual = type_infos[e.type];
        const auto compare = [&](const char* field, std::optional<uint32_t> game,
                                 std::optional<uint32_t> known) {
            if (game != known) {
                warnings.push_back(label() + " " + field + ": game declares " + describe(game) +
                                   ", Castlemist expects " + describe(known));
            }
        };
        compare("uid", actual.uid_offset, CONTENT_UID_OFFSET);
        compare("dataId", actual.data_id_offset, e.data_id_offset);
    }
    return warnings;
}

std::optional<ContentPack> parse_content_pack(std::span<const uint8_t> d) {
    const Bytes main = content_main(d);
    if (main.empty()) return std::nullopt;
    const auto refs = array(main, 2, 8);
    const auto entries = array(main, 3, 16);
    const auto external = array(main, 5, 8);
    const auto indices = array(main, 6, 4);
    const auto strings = array(main, 9, 8);
    const auto content = array(main, 10, 1);
    if (!refs || !entries || !external || !indices || !strings || !content ||
        entries->count == 0 || content->count == 0) return std::nullopt;

    ContentPack pack;
    const std::span<const uint8_t> bytes(main.data(), main.size());

    pack.file_refs = read_file_refs(main, *refs);

    pack.index_entries.reserve(entries->count);
    for (uint32_t i = 0; i < entries->count; ++i) {
        const size_t p = entries->offset + static_cast<size_t>(i) * 16;
        pack.index_entries.push_back({main.u32(p), main.u32(p + 4), main.u32(p + 8), main.u32(p + 12)});
    }

    pack.external_offsets.reserve(external->count);
    for (uint32_t i = 0; i < external->count; ++i) {
        const size_t p = external->offset + static_cast<size_t>(i) * 8;
        pack.external_offsets.push_back({main.u32(p), main.u32(p + 4)});
    }

    pack.file_indices.reserve(indices->count);
    for (uint32_t i = 0; i < indices->count; ++i) {
        pack.file_indices.push_back({main.u32(indices->offset + static_cast<size_t>(i) * 4)});
    }

    pack.strings = read_strings(main, *strings, strings->count, SIZE_MAX);

    const auto data = bytes.subspan(content->offset, content->count);
    pack.content.assign(data.begin(), data.end());
    pack.metadata = {read_type_infos(main), read_namespaces(main)};
    return pack;
}

std::vector<ContentObject> get_objects(const ContentPack& pack) {
    // Only in-range offsets can delimit a slice. Keep one entry per offset.
    std::vector<IndexEntry> entries;
    entries.reserve(pack.index_entries.size());
    for (const auto& entry : pack.index_entries) {
        if (entry.offset < pack.content.size()) entries.push_back(entry);
    }
    std::sort(entries.begin(), entries.end(), [](const IndexEntry& a, const IndexEntry& b) {
        return a.offset < b.offset;
    });
    entries.erase(std::unique(entries.begin(), entries.end(),
                              [](const IndexEntry& a, const IndexEntry& b) { return a.offset == b.offset; }),
                  entries.end());

    std::vector<ContentObject> out;
    out.reserve(entries.size());
    for (size_t k = 0; k < entries.size(); ++k) {
        const uint32_t begin = entries[k].offset;
        const uint32_t end = k + 1 < entries.size() ? entries[k + 1].offset
                                                    : static_cast<uint32_t>(pack.content.size());
        if (end < begin || end - begin < CONTENT_UID_OFFSET + 4) continue;
        std::span<const uint8_t> bytes(pack.content.data() + begin, end - begin);
        out.push_back({entries[k].type, begin, end, bytes});
    }
    return out;
}

std::vector<ContentObject> get_objects_of_type(const ContentPack& pack, uint32_t type) {
    std::vector<ContentObject> out;
    for (auto& o : get_objects(pack)) {
        if (o.type == type) out.push_back(o);
    }
    return out;
}

std::optional<uint32_t> resolve_asset_ref(const ContentPack& pack, const ContentObject& object, size_t field_offset) {
    uint32_t idx = read_u32(object.bytes, field_offset);
    // idx == 0 is a valid fileRefs[0] index, not an "unset" sentinel -- only
    // an out-of-range index or a fileRefs slot that itself decoded to 0
    // (decode_fileref_pair's terminator case) means "no reference here".
    if (idx >= pack.file_refs.size()) return std::nullopt;
    uint32_t fid = pack.file_refs[idx];
    return fid == 0 ? std::optional<uint32_t>() : std::optional<uint32_t>(fid);
}

namespace {

/// Where a type keeps its icon and its main model, 0 = it has none that is known. Checked on the
/// Gw2.dat of 2026-12-29: all 181,175 icons are textures, all 67,878 models are models.
struct MainFiles {
    uint32_t type, icon, model;
};
constexpr MainFiles kMainFiles[] = {
    {0, 48, 0},     {1, 48, 0},     {10, 48, 0},   {14, 72, 0},    {23, 56, 0},   {27, 64, 264}, {30, 152, 64},
    {35, 64, 0},    {38, 120, 0},   {42, 56, 64},  {44, 80, 0},    {48, 64, 0},   {51, 48, 0},   {54, 72, 0},
    {55, 56, 0},    {56, 88, 0},    {64, 80, 0},   {66, 88, 48},   {67, 0, 240},  {77, 80, 0},   {81, 48, 0},
    {146, 0, 40},   {183, 0, 120},  {199, 0, 120}, {256, 0, 48},   {302, 56, 64}, {386, 136, 0}, {410, 56, 0},
};

} // namespace

const char* asset_ref_label(uint32_t content_type, uint32_t offset) {
    for (const MainFiles& f : kMainFiles) {
        if (f.type != content_type || !offset) continue;
        if (offset == f.icon) return "icon";
        if (offset == f.model) return "model";
    }
    switch (content_type) {
    case CONTENT_TYPE_SKINS:
        if (offset >= kSkinVariantFileOffset && (offset - kSkinVariantFileOffset) % 32 == 0) return "model variant";
        break;
    case CONTENT_TYPE_MAPS:
        if (offset == 104) return "map data";
        if (offset == 96) return "portal";
        if (offset == 88 || offset == 120) return "image";
        if (offset == 56 || offset == 64 || offset == 72 || offset == 80) return "audio";
        break;
    default:
        break;
    }
    return "file ref";
}

const char* to_string(ItemType value) {
    switch (value) {
    case ItemType::Armor: return "Armor";
    case ItemType::Back: return "Back";
    case ItemType::Bag: return "Bag";
    case ItemType::Consumable: return "Consumable";
    case ItemType::Container: return "Container";
    case ItemType::CraftingMaterial: return "CraftingMaterial";
    case ItemType::Gathering: return "Gathering";
    case ItemType::Gizmo: return "Gizmo";
    case ItemType::JadeTechModule: return "JadeTechModule";
    case ItemType::MiniPet: return "MiniPet";
    case ItemType::PowerCore: return "PowerCore";
    case ItemType::Relic: return "Relic";
    case ItemType::Tool: return "Tool";
    case ItemType::Trinket: return "Trinket";
    case ItemType::Trophy: return "Trophy";
    case ItemType::UpgradeComponent: return "UpgradeComponent";
    case ItemType::Weapon: return "Weapon";
    default: return nullptr;
    }
}

const char* to_string(ItemRarity value) {
    switch (value) {
    case ItemRarity::Junk: return "Junk";
    case ItemRarity::Basic: return "Basic";
    case ItemRarity::Fine: return "Fine";
    case ItemRarity::Masterwork: return "Masterwork";
    case ItemRarity::Rare: return "Rare";
    case ItemRarity::Exotic: return "Exotic";
    case ItemRarity::Ascended: return "Ascended";
    case ItemRarity::Legendary: return "Legendary";
    default: return nullptr;
    }
}

const char* to_string(ArmorSlot value) {
    switch (value) {
    case ArmorSlot::Coat: return "Coat";
    case ArmorSlot::Leggings: return "Leggings";
    case ArmorSlot::Gloves: return "Gloves";
    case ArmorSlot::Helm: return "Helm";
    case ArmorSlot::HelmAquatic: return "HelmAquatic";
    case ArmorSlot::Boots: return "Boots";
    case ArmorSlot::Shoulders: return "Shoulders";
    default: return nullptr;
    }
}

const char* to_string(ArmorWeightClass value) {
    switch (value) {
    case ArmorWeightClass::Light: return "Light";
    case ArmorWeightClass::Medium: return "Medium";
    case ArmorWeightClass::Heavy: return "Heavy";
    default: return nullptr;
    }
}

ItemFields decode_item_fields(const ContentObject& item) {
    ItemFields f;
    f.item_type_raw = read_u32(item.bytes, 44);
    f.rarity_raw = read_u32(item.bytes, 96);
    f.level = read_u32(item.bytes, 116);
    if (f.item_type_raw == static_cast<uint32_t>(ItemType::Armor)) {
        f.armor_slot_raw = read_u32(item.bytes, 184);
        f.armor_weight_class_raw = read_u32(item.bytes, 280);
    }
    return f;
}

MapFields decode_map_fields(const ContentObject& map, const ContentPack& owning_pack) {
    MapFields f;
    // A field past the object's end is absent, not index 0 (read_u32 reads 0 there,
    // which would name the first fileRef or string).
    const auto field = [&](size_t at) { return map.bytes.size() >= at + 4 ? read_u32(map.bytes, at) : kAbsent; };
    f.map_data_file_ref_index = field(104);
    const uint32_t codename_idx = field(176);
    const uint32_t region_idx = field(272);
    if (codename_idx < owning_pack.strings.size()) f.codename = owning_pack.strings[codename_idx];
    if (region_idx < owning_pack.strings.size()) f.region = owning_pack.strings[region_idx];
    return f;
}

std::optional<SkinResolution> resolve_item_skin(
    uint32_t item_base_id, const ContentPack& item_pack, const ContentObject& item,
    const std::function<std::optional<std::vector<uint8_t>>(uint32_t)>& load_pack_bytes) {
    // Candidate externalOffsets fixups inside this item's byte range, closest
    // to +176 first.
    std::vector<ExternalOffsetFixup> candidates;
    for (const auto& fx : item_pack.external_offsets) {
        if (fx.reloc_offset >= item.begin && fx.reloc_offset < item.end) candidates.push_back(fx);
    }
    uint64_t hint = static_cast<uint64_t>(item.begin) + kItemSkinFixupHint;
    auto dist = [&](uint32_t reloc) -> uint64_t { return reloc > hint ? reloc - hint : hint - reloc; };
    std::sort(candidates.begin(), candidates.end(),
              [&](const auto& a, const auto& b) { return dist(a.reloc_offset) < dist(b.reloc_offset); });
    if (candidates.empty()) return std::nullopt;

    // The anchor pack that owns `targetFileIndex`: the nearest baseId at or
    // below item_base_id whose own cntc pack actually declares file_refs.
    uint32_t floor_id = item_base_id > kPackSearchSpan ? item_base_id - kPackSearchSpan : 0;
    std::optional<uint32_t> anchor_base_id;
    for (uint32_t candidate = item_base_id;; --candidate) {
        auto bytes = load_pack_bytes(candidate);
        if (bytes) {
            auto pack = parse_content_pack(*bytes);
            if (pack && !pack->file_refs.empty()) {
                anchor_base_id = candidate;
                break;
            }
        }
        if (candidate == floor_id) break;
    }
    if (!anchor_base_id) return std::nullopt;

    for (const auto& fx : candidates) {
        uint32_t target_offset = read_u32(item_pack.content, fx.reloc_offset);
        uint32_t target_base_id = *anchor_base_id + fx.target_file_index;
        auto bytes = load_pack_bytes(target_base_id);
        if (!bytes) continue;
        auto target_pack = parse_content_pack(*bytes);
        if (!target_pack) continue;
        for (const auto& obj : get_objects(*target_pack)) {
            if (target_offset >= obj.begin && target_offset < obj.end) {
                return SkinResolution{target_base_id, obj.unique_id()};
            }
        }
    }
    return std::nullopt;
}

} // namespace castlemist::cschema
