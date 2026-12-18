#include "castlemist/format/collision_manifest.h"

#include "castlemist/core/packfile.h"

#include <nlohmann/json.hpp>
#include <windows.h>

#include <utility>

namespace castlemist::format {
namespace {

using nlohmann::json;
using core::Bytes;
using Status = CollisionManifestRead;

const json& member(const json& object, const std::string& key) {
    static const json missing;
    const auto it = object.find(key);
    return it == object.end() ? missing : *it;
}

const json& fields(const json& tpl, const json& type) {
    static const json missing;
    return type.is_string() ? member(member(member(tpl, "types"), type.get_ref<const std::string&>()),
                                    "fields") : missing;
}

bool field_is(const json& field, const char* name, const char* kind) {
    return member(field, "name") == name && member(field, "kind") == kind;
}

bool supports_layout(const json& tpl) {
    const auto& files = member(tpl, "fileTypes");
    // The current template registers cmaC's chunk under "main". A template
    // that uses the real container key can also describe the same layout.
    const auto& direct = member(member(member(files, "cmaC"), "main"), "1");
    const auto& root = fields(tpl, direct.is_null() ? member(member(member(files, "main"), "main"), "1")
                                                    : direct);
    if (!root.is_array() || root.size() != 1 || !field_is(root[0], "files", "array_ptr"))
        return false;
    const auto& row = fields(tpl, member(member(root[0], "element"), "struct"));
    return row.is_array() && row.size() == 4 &&
           field_is(row[0], "modelFileStr", "wchar_ptr") &&
           field_is(row[1], "modelFile", "fileref") &&
           field_is(row[2], "collisionFile", "fileref") &&
           field_is(row[3], "scales", "array_ptr") && member(row[3], "element") == "float";
}

struct Malformed {};

class ManifestReader {
public:
    ManifestReader(Bytes data, size_t pointer_size) : data_(data), pointer_size_(pointer_size) {}

    std::vector<CollisionManifestEntry> read() {
        const size_t stride = 4 + 4 * pointer_size_;
        const auto [base, count] = array(0, stride, kMaxCollisionManifestEntries);
        std::vector<CollisionManifestEntry> rows;
        rows.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            const size_t row = base + i * stride;
            CollisionManifestEntry entry;
            entry.asset_path = path(row);
            if (entry.asset_path.size() > kMaxCollisionManifestPathBytes - path_bytes_)
                throw Malformed{};
            path_bytes_ += entry.asset_path.size();
            entry.model_file_id = file_id(row + pointer_size_);
            entry.collision_file_id = file_id(row + 2 * pointer_size_);

            constexpr size_t kMaxScaleValues = 1u << 20;
            const auto [scales, n] = array(row + 3 * pointer_size_, 4, kMaxScaleValues - scales_read_);
            scales_read_ += n;
            entry.scales.reserve(n);
            for (size_t j = 0; j < n; ++j) entry.scales.push_back(data_.f32(scales + j * 4));
            rows.push_back(std::move(entry));
        }
        return rows;
    }

    size_t dropped_paths() const { return dropped_paths_; }

private:
    // Returns data_.size() for null so a negative delta can still point to offset 0.
    size_t follow(size_t field) const {
        if (!data_.has(field, pointer_size_)) throw Malformed{};
        const int64_t delta = pointer_size_ == 8 ? data_.i64(field) : data_.i32(field);
        if (delta == 0) return data_.size();
        if (delta < -static_cast<int64_t>(field) || delta >= static_cast<int64_t>(data_.size() - field))
            throw Malformed{};
        return static_cast<size_t>(static_cast<int64_t>(field) + delta);
    }

    std::pair<size_t, size_t> array(size_t field, size_t stride, size_t max_count) const {
        if (!data_.has(field, 4 + pointer_size_)) throw Malformed{};
        const size_t count = data_.u32(field);
        if (count == 0) return {};
        const size_t base = follow(field + 4);
        if (count > max_count || count > (data_.size() - base) / stride) throw Malformed{};
        return {base, count};
    }

    uint32_t file_id(size_t field) const {
        const size_t target = follow(field);
        if (target == data_.size()) return 0;
        if (!data_.has(target, 4)) throw Malformed{};
        return core::decode_fileref(data_.u16(target), data_.u16(target + 2));
    }

    // A path that is not valid UTF-16, or is longer than kMaxPathUnits, is dropped from
    // its row alone: the row keeps its references. A bad pointer, or a path that reaches
    // the end of the chunk before its terminator or that limit, still makes the whole
    // manifest malformed.
    std::string path(size_t field) {
        size_t target = follow(field);
        if (target == data_.size()) return {};
        constexpr size_t kMaxPathUnits = 1024;
        std::wstring wide;
        for (; data_.has(target, 2); target += 2) {
            const uint16_t unit = data_.u16(target);
            if (unit == 0) {
                if (wide.empty()) return {};
                const int count = static_cast<int>(wide.size());
                const int bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count,
                                                       nullptr, 0, nullptr, nullptr);
                if (bytes <= 0) return dropped_path();
                std::string utf8(static_cast<size_t>(bytes), '\0');
                if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, utf8.data(),
                                        bytes, nullptr, nullptr) != bytes)
                    return dropped_path();
                return utf8;
            }
            if (wide.size() == kMaxPathUnits) return dropped_path();
            wide.push_back(static_cast<wchar_t>(unit));
        }
        throw Malformed{};  // no UTF-16 terminator in the chunk
    }

    std::string dropped_path() {
        ++dropped_paths_;
        return {};
    }

    Bytes data_;
    size_t pointer_size_;
    size_t path_bytes_ = 0;
    size_t scales_read_ = 0;
    size_t dropped_paths_ = 0;
};

} // namespace

CollisionManifestRead read_collision_manifest(const std::vector<uint8_t>& bytes, const json& tpl,
                                              std::vector<CollisionManifestEntry>& out,
                                              size_t* dropped_paths) {
    out.clear();
    if (dropped_paths) *dropped_paths = 0;
    if (!core::is_packfile(bytes, "cmaC")) return Status::NotManifest;
    core::PackfileHeader header;
    core::read_header(bytes, header);
    const Bytes file(bytes);
    if (header.header_size < 12 || !file.has(header.header_size, 16)) return Status::Malformed;
    constexpr size_t kMaxChunks = 64;
    const auto chunks = core::chunks(bytes, kMaxChunks);
    const core::PackfileChunk* main = nullptr;
    size_t end = header.header_size;
    for (const auto& chunk : chunks) {
        if (chunk.size < 8 || !file.has(chunk.offset + 8, chunk.size)) return Status::Malformed;
        end = chunk.offset + 8 + chunk.size;
        if (chunk.version == 1 && file.match(chunk.offset, "main", 4)) {
            if (main) return Status::Malformed;
            main = &chunk;
        }
    }
    if (end != bytes.size()) return Status::Malformed;
    if (!main) return Status::NotManifest;
    if (!supports_layout(tpl)) return Status::Unsupported;

    const size_t header_size = file.u16(main->offset + 10);
    const size_t chunk_size = 8ull + main->size;
    if (header_size < 16 || header_size > chunk_size) return Status::Malformed;
    const Bytes data(file.data() + main->offset + header_size, chunk_size - header_size);
    try {
        ManifestReader reader(data, static_cast<size_t>(header.pointer_size));
        out = reader.read();
        if (dropped_paths) *dropped_paths = reader.dropped_paths();
        return Status::Ok;
    } catch (const Malformed&) {
        return Status::Malformed;
    }
}

} // namespace castlemist::format
