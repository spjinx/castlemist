/// @file
/// @brief Reads all content packs of an archive side by side (content_packs.h).

#include "content_packs.h"

#include "castlemist/format/content_schema.h"
#include "castlemist/world/dat_read.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <thread>

namespace castlemist::world {

namespace fmt = castlemist::format;

bool side_by_side(size_t count, unsigned threads, const std::function<bool()>& stop, const std::function<void(size_t)>& each) {
    std::atomic<size_t> next{0};
    std::atomic<bool> gaveUp{false};
    const auto work = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        for (size_t i; !gaveUp && (i = next++) < count;) {
            if (stop && stop()) gaveUp = true;
            else each(i);
        }
    };
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < std::max(1u, threads); ++t) pool.emplace_back(work);
    for (std::thread& t : pool) t.join();
    return !gaveUp;
}

std::optional<std::vector<fmt::MarkerPack>> read_packs(
    Gw2Dat& dat, unsigned threads, const std::function<bool()>& stop,
    const std::function<fmt::MarkerPack(castlemist::cntc::Pack&&, const std::vector<uint8_t>&, size_t)>& part) {
    std::vector<std::optional<fmt::MarkerPack>> got(kMostPacks);
    std::atomic<size_t> end{kMostPacks};   // the first file id that is no content pack
    if (!side_by_side(kMostPacks, threads, stop, [&](size_t i) {
            if (i >= end) return;
            const uint32_t id = castlemist::cschema::CONTENT_ROOT_FILE_ID + static_cast<uint32_t>(i);
            fmt::MarkerPack kept;
            kept.file_id = id;
            bool pack = true;
            try {
                const std::optional<std::vector<uint8_t>> bytes = read_file_bytes(dat, id);
                pack = bytes && bytes->size() >= 12 && std::memcmp(bytes->data() + 8, "cntc", 4) == 0;
                if (pack)
                    if (auto p = castlemist::cntc::parse_pack(*bytes, 0, id)) kept = part(std::move(*p), *bytes, i);
            } catch (const std::exception&) {}   // an unreadable pack keeps its place
            if (pack) {
                got[i] = std::move(kept);
                return;
            }
            size_t was = end;
            while (i < was && !end.compare_exchange_weak(was, i)) {}
        }))
        return std::nullopt;
    std::vector<fmt::MarkerPack> packs;
    for (size_t i = 0; i < end && got[i]; ++i) packs.push_back(std::move(*got[i]));
    return packs;
}

} // namespace castlemist::world
