/// @file
/// @brief One content pack with quick ways to its objects' fields, and all packs read on several
///        threads: what the lists out of the content database share (collectibles.cpp, books.cpp,
///        achievements.cpp, recipes.cpp, talks.cpp, gem_store.cpp, stories.cpp).
///
/// Private to the format layer.
#pragma once

#include "castlemist/format/content_object_store.h"
#include "castlemist/format/content_objects.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <exception>
#include <functional>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace castlemist::cschema {

/// A place in the content database: the pack from the root pack on, and the byte in it.
using Ref = uint64_t;
inline constexpr Ref kNoRef = ~Ref{0};
inline Ref ref_of(uint32_t pack, uint32_t offset) { return Ref{pack} << 32 | offset; }

/// More entries than any list here has; a count beyond it is not one.
inline constexpr uint32_t kMaxList = 4096;

/// One pack with quick ways to its objects' fields.
class Pack {
public:
    Pack(std::span<const uint8_t> bytes, uint32_t number, std::span<const uint32_t> file_refs) : number_(number) {
        auto rows = read_content_objects_untyped(bytes);
        auto links = read_content_object_links(bytes, number);
        auto files = read_content_object_files(bytes, file_refs, true);
        if (!rows || !links || !files) return;
        rows_ = std::move(*rows), links_ = std::move(*links), files_ = std::move(*files);
        content_ = content_bytes(bytes);
        for (uint32_t i = 0; i < rows_.size(); ++i) starts_.emplace_back(rows_[i].offset, i);
        std::sort(starts_.begin(), starts_.end());
        ok_ = true;
    }
    bool ok() const { return ok_; }
    const std::vector<ContentObjectRow>& rows() const { return rows_; }
    Ref ref(uint32_t row) const { return ref_of(number_, rows_[row].offset); }

    /// The object's bytes, up to the next object.
    std::span<const uint8_t> bytes(uint32_t row) const {
        const uint32_t from = rows_[row].offset;
        const auto next = std::upper_bound(starts_.begin(), starts_.end(), std::pair{from, UINT32_MAX});
        const size_t end = next == starts_.end() ? content_.size() : std::min<size_t>(next->first, content_.size());
        return from < end ? content_.subspan(from, end - from) : std::span<const uint8_t>();
    }
    uint32_t u32(uint32_t row, uint32_t at) const {
        const auto b = bytes(row);
        uint32_t v = 0;
        if (size_t{at} + 4 <= b.size()) std::memcpy(&v, b.data() + at, 4);   // a damaged list can start just below 4 GB
        return v;
    }
    Ref link(uint32_t row, uint32_t at) const {
        const auto it = std::lower_bound(links_.begin(), links_.end(), std::pair{row, at},
                                         [](const ContentObjectLink& l, const auto& key) { return std::pair{l.row, l.at} < key; });
        return it != links_.end() && it->row == row && it->at == at ? ref_of(it->pack, it->offset) : kNoRef;
    }
    uint32_t file(uint32_t row, uint32_t at) const {
        const auto it = std::lower_bound(files_.begin(), files_.end(), std::pair{row, at},
                                         [](const ContentObjectFile& f, const auto& key) { return std::pair{f.row, f.at} < key; });
        return it != files_.end() && it->row == row && it->at == at ? it->file_id : 0;
    }
    /// The pointers of a list: its start is at @p pointer, how many at @p count, one every
    /// @p stride bytes. The list lies in this pack, often after the object's own fields.
    std::vector<Ref> list(uint32_t row, uint32_t pointer, uint32_t count, uint32_t stride) const {
        std::vector<Ref> out;
        const uint32_t n = u32(row, count);
        const auto start = list_start(row, pointer);
        if (!start || n > kMaxList) return out;
        for (uint32_t i = 0; i < n; ++i)
            if (const Ref r = link(start->first, start->second + i * stride); r != kNoRef) out.push_back(r);
        return out;
    }
    /// Where a list starts, when it lies in this pack: the row whose bytes hold it, and the place in
    /// them. For a list whose entries are more than a pointer.
    std::optional<std::pair<uint32_t, uint32_t>> list_start(uint32_t row, uint32_t pointer) const {
        const auto at = own_place(row, pointer);
        if (!at) return std::nullopt;
        const auto owner = std::upper_bound(starts_.begin(), starts_.end(), std::pair{*at, UINT32_MAX});
        if (owner == starts_.begin()) return std::nullopt;
        const auto& [first, holder] = *(owner - 1);
        return std::pair{holder, *at - first};
    }
    /// The numbers of a list: its start is at @p pointer, how many at @p count.
    std::vector<uint32_t> words(uint32_t row, uint32_t pointer, uint32_t count) const {
        const uint32_t n = u32(row, count);
        const auto at = own_place(row, pointer);
        if (!at || n > kMaxList || *at > content_.size() || content_.size() - *at < size_t{n} * 4) return {};
        std::vector<uint32_t> out(n);
        if (n) std::memcpy(out.data(), content_.data() + *at, size_t{n} * 4);
        return out;
    }

private:
    /// Where a pointer goes when it stays in this pack.
    std::optional<uint32_t> own_place(uint32_t row, uint32_t pointer) const {
        const Ref r = link(row, pointer);
        if (r == kNoRef || r >> 32 != number_) return std::nullopt;
        return static_cast<uint32_t>(r);
    }

    uint32_t number_ = 0;
    std::vector<ContentObjectRow> rows_;
    std::vector<ContentObjectLink> links_;
    std::vector<ContentObjectFile> files_;
    std::vector<std::pair<uint32_t, uint32_t>> starts_;   ///< first byte, row
    std::span<const uint8_t> content_;
    bool ok_ = false;
};

template <class Part> struct PackParts {
    std::vector<Part> parts;   ///< by pack; empty when none read
    std::string error;
    bool stopped = false;
};

/// Every content pack through @p read_part(const Pack&, number), on several threads.
/// @p progress(packs done) runs on those threads, one at a time.
template <class Part, class ReadPart>
PackParts<Part> read_pack_parts(const ReadContentPack& read_pack, const ReadPart& read_part, const std::function<void(size_t)>& progress,
                                const std::function<bool()>& stop) {
    PackParts<Part> out;
    if (stop && stop()) {
        out.stopped = true;
        return out;
    }
    const std::vector<uint8_t> root = read_pack(CONTENT_ROOT_FILE_ID);
    if (root.empty()) {
        out.error = "This archive has no content database.";
        return out;
    }
    const std::vector<uint32_t> file_refs = read_content_file_refs(root);

    // The packs follow each other; the first number that is none ends them.
    std::mutex lock;
    std::vector<std::optional<Part>> parts(1);
    std::exception_ptr failed;
    std::atomic<uint32_t> next{0}, end{UINT32_MAX};
    std::atomic<bool> stopped{false};
    size_t done = 0;
    const auto work = [&] {
        try {
            for (;;) {
                const uint32_t n = next++;
                if (n >= end) return;
                if (stop && stop()) {
                    stopped = true;
                    end = 0;
                    return;
                }
                const std::vector<uint8_t> bytes = n == 0 ? std::vector<uint8_t>() : read_pack(CONTENT_ROOT_FILE_ID + n);
                const Pack pack(n == 0 ? std::span<const uint8_t>(root) : bytes, n, file_refs);
                std::optional<Part> p;
                if (pack.ok()) p = read_part(pack, n);
                const std::lock_guard hold(lock);
                if (!p) {
                    end = std::min<uint32_t>(end, n);
                    return;
                }
                if (parts.size() <= n) parts.resize(n + 1);
                parts[n] = std::move(p);
                if (progress) progress(++done);
            }
        } catch (...) {
            const std::lock_guard hold(lock);
            if (!failed) failed = std::current_exception();
            end = 0;
        }
    };
    {
        std::vector<std::jthread> threads;
        const unsigned count = std::clamp(std::thread::hardware_concurrency(), 1u, 8u);
        for (unsigned i = 1; i < count; ++i) threads.emplace_back(work);
        work();
    }
    if (failed) std::rethrow_exception(failed);
    if (stopped) {
        out.stopped = true;
        return out;
    }
    for (std::optional<Part>& p : parts) {
        if (!p) break;
        out.parts.push_back(std::move(*p));
    }
    if (out.parts.empty()) out.error = "The first content pack did not read.";
    return out;
}

} // namespace castlemist::cschema
