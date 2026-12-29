/// @file
/// @brief What the list's Type, Container and Uncompressed columns and the filter boxes
///        need of the open index, read in one pass over its entries.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace castlemist::ui {

/// Type and container of every entry of an index, by base id. Base ids are dense, so an
/// array is smaller and faster than a hash table.
class IndexMeta {
public:
    static constexpr uint32_t kNoName = 0xFFFF;  ///< the entry has no type (or container)
    struct Entry {
        uint32_t type = kNoName, container = kNoName;  ///< places in IndexColumns' names
    };
    void set(uint32_t base_id, uint32_t type, uint32_t container);
    /// False when the index has no such entry.
    bool get(uint32_t base_id, Entry& out) const;
    void clear();
    void reserve(size_t base_ids) { packed_.reserve(base_ids); }

private:
    static constexpr uint32_t kAbsent = 0xFFFEFFFE;
    std::vector<uint32_t> packed_;  // type << 16 | container
};

struct IndexColumns {
    std::vector<std::string> type_names, container_names;  ///< distinct, in the order met
    IndexMeta meta;
    std::vector<uint64_t> sizes;  ///< real decompressed size by base id; 0 = unknown
};

/// Reads the open index (castlemist::db). Empty when none may answer. Any thread. Ends early,
/// with part of it, once @p stop is set.
IndexColumns read_index_columns(const std::atomic<bool>* stop = nullptr);

} // namespace castlemist::ui
