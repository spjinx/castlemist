/// @file
/// @brief Links between files (castlemist/extract/file_links.h).

#include "castlemist/extract/file_links.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>

#include "castlemist/core/bytes.h"
#include "castlemist/core/write_atomic.h"
#include "castlemist/extract/load_lists.h"

namespace castlemist::extract {
namespace {

constexpr size_t kChunkHeader = 16;
constexpr size_t kMaxChunks = 4096;

// Chunks that name no file in any version the game's program knows, but hold so many plain
// numbers that a few look like a file id by chance: geometry, collision, bone scales, sounds of
// the ground, skill sequences (docs/research/gw2-file-links.md).
bool only_numbers(const core::Bytes& b, size_t chunk) {
    for (const char* name : {"GEOM", "COLL", "havk", "scal", "surf", "seqn"})
        if (b.match(chunk, name, 4)) return true;
    return false;
}

// The file id at @p at, when the six bytes there are a file reference.
uint32_t reference_at(const core::Bytes& b, uint64_t at) {
    if (at > b.size() || !b.has(static_cast<size_t>(at), 6) || b.u16(static_cast<size_t>(at) + 4)) return 0;
    return core::decode_fileref(b.u16(static_cast<size_t>(at)), b.u16(static_cast<size_t>(at) + 2));
}

} // namespace

FileLinks read_file_links(std::span<const uint8_t> bytes) {
    FileLinks out;
    const core::Bytes b(bytes.data(), bytes.size());
    if (!b.match(0, "PF", 2) || !b.has(0, 12)) return out;
    out.status = LinkRead::Read;
    const size_t pointer = (b.u16(2) & 4) ? 8 : 4;
    const bool collision_list = b.match(8, "cmaC", 4);
    size_t at = b.u16(6);
    if (at < 12) out.status = LinkRead::Damaged;
    for (size_t chunk = 0; out.status == LinkRead::Read && chunk < kMaxChunks && b.has(at, 8); ++chunk) {
        const uint32_t size = b.u32(at + 4);
        const uint32_t header = b.u16(at + 10), table = b.u32(at + 12);
        if (!b.has(at + 8, size)) {
            out.status = LinkRead::Damaged;
            break;
        }
        const size_t end = at + 8 + size, base = at + header;
        const bool numbers = only_numbers(b, at);
        at = end;
        // Without a table a chunk has no pointers, so no links.
        if (size < 8 || header < kChunkHeader || !table || numbers) continue;
        const uint64_t list = uint64_t{base} + table;
        const uint32_t count = list + 4 <= end ? b.u32(static_cast<size_t>(list)) : UINT32_MAX;
        if (count > (end - std::min<uint64_t>(end, list + 4)) / 4) {
            out.status = LinkRead::Damaged;
            break;
        }
        uint32_t model = 0;
        size_t model_at = 0;
        for (uint32_t i = 0; i < count; ++i) {
            const uint64_t place = uint64_t{base} + b.u32(static_cast<size_t>(list) + 4 + size_t{i} * 4);
            if (place + pointer > end) {
                out.status = LinkRead::Damaged;
                break;
            }
            const size_t field = static_cast<size_t>(place);
            const int64_t step = pointer == 8 ? b.i64(field) : b.i32(field);
            if (!step) continue;
            const uint32_t file = reference_at(b, static_cast<uint64_t>(static_cast<int64_t>(field) + step));
            if (!file) continue;
            if (!collision_list) {
                out.files.push_back(file);
            } else if (model && field == model_at + pointer) {   // a row: the model, then its collision file
                out.pairs.emplace_back(model, file);
                model = 0;
            } else {
                model = file;
                model_at = field;
            }
        }
    }
    std::ranges::sort(out.files);
    out.files.erase(std::ranges::unique(out.files).begin(), out.files.end());
    return out;
}

LinkGraph make_link_graph(size_t entries, std::vector<std::pair<uint32_t, uint32_t>> links) {
    LinkGraph g;
    g.state.assign(entries, LinkRead::Read);
    std::erase_if(links, [&](const auto& l) {
        return !l.first || !l.second || l.first == l.second || l.first > entries || l.second > entries;
    });
    std::ranges::sort(links);
    links.erase(std::ranges::unique(links).begin(), links.end());
    g.first.assign(entries + 1, 0);
    g.to.reserve(links.size());
    for (const auto& [from, to] : links) {
        ++g.first[from];
        g.to.push_back(to);
    }
    for (size_t i = 1; i <= entries; ++i) g.first[i] += g.first[i - 1];
    return g;
}

bool kind_holds_no_links(const std::string& type, const std::string& container) {
    if (type.empty()) return false;
    // Checked over the whole archive (docs/research/gw2-file-links.md): sounds, sound banks and
    // baked map shadows are packfiles without a single link.
    if (type == "packfile") return container == "ASND" || container == "ABNK" || container == "mpsd";
    return type != "binary";
}

bool scan_links(const LinkScanInput& in, LinkGraph& out, const std::atomic<bool>& stop, std::string& error,
                const std::function<void(size_t, size_t)>& progress, int threads) {
    const auto started = std::chrono::steady_clock::now();
    error.clear();
    out = {};
    if (!std::ifstream(in.dat_path, std::ios::binary)) {
        error = "Gw2.dat could not be opened.";
        return false;
    }
    const size_t n = in.entries.size();
    const FileTable table(in.ids, n);
    std::vector<LinkRead> state(n, LinkRead::NotOpened);
    std::vector<uint32_t> todo;
    for (size_t i = 0; i < n; ++i)
        if ((i >= in.closed.size() || !in.closed[i]) && in.entries[i].size) todo.push_back(static_cast<uint32_t>(i));

    std::mutex m;
    std::vector<std::pair<uint32_t, uint32_t>> links;
    uint64_t gone = 0;
    std::atomic<size_t> next{0}, done{0};
    const auto work = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        std::vector<std::pair<uint32_t, uint32_t>> mine;
        uint64_t lost = 0;
        for (size_t k; !stop && (k = next.fetch_add(1)) < todo.size();) {
            const uint32_t row = todo[k];
            try {
                // The first bytes say what it is: a picture or a sound is not unpacked whole.
                std::vector<uint8_t> data;
                if (in.closed.empty()) data = read_entry(in.dat_path, in.entries[row], 12);
                if (in.closed.empty() && (data.size() < 12 || std::memcmp(data.data(), "PF", 2) ||
                                          kind_holds_no_links("packfile", std::string(data.begin() + 8, data.end())))) {
                    state[row] = data.size() >= 12 && !std::memcmp(data.data(), "PF", 2) ? LinkRead::NotOpened : LinkRead::NoPackfile;
                } else {
                    data = read_entry(in.dat_path, in.entries[row]);
                    const FileLinks f = read_file_links(data);
                    state[row] = f.status;
                    const auto add = [&](uint32_t from, uint32_t file) {
                        if (const uint32_t to = table.base(file); !to) ++lost;
                        else if (from && to != from) mine.emplace_back(from, to);
                    };
                    for (uint32_t file : f.files) add(row + 1, file);
                    for (const auto& [owner, file] : f.pairs) add(table.base(owner), file);
                }
            } catch (const std::exception&) {
                state[row] = LinkRead::Unreadable;
            }
            const size_t d = done.fetch_add(1) + 1;
            if (progress && (d % 256 == 0 || d == todo.size())) progress(d, todo.size());
        }
        const std::lock_guard lock(m);
        links.insert(links.end(), mine.begin(), mine.end());
        gone += lost;
    };
    if (threads <= 0) threads = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 3, 2, 8);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t) {
        try {
            pool.emplace_back(work);
        } catch (const std::system_error&) {   // Windows is short of memory: the others go on
            break;
        }
    }
    if (pool.empty()) {
        error = "Windows could not start the search.";
        return false;
    }
    for (std::thread& t : pool) t.join();
    if (stop) return false;
    out = make_link_graph(n, std::move(links));
    out.state = std::move(state);
    out.archive = in.archive;
    out.gone = gone;
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return true;
}

// ---------------------------------------------------------------- the cache --

namespace {

struct CacheHead {
    char magic[8] = {'C', 'M', 'L', 'I', 'N', 'K', 'S', 0};
    uint32_t version = kLinkCacheVersion, revision = 0;   // revision: its length in bytes
    uint64_t entries = 0, links = 0, gone = 0;
    double seconds = 0;
    uint64_t check = 0;                                   // of everything after the head
};

uint64_t checksum(std::string_view bytes) {   // FNV-1a over words, then the rest
    uint64_t h = 0xcbf29ce484222325ull;
    size_t i = 0;
    for (; i + 8 <= bytes.size(); i += 8) {
        uint64_t w;
        std::memcpy(&w, bytes.data() + i, 8);
        h = (h ^ w) * 0x100000001b3ull;
        h ^= h >> 32;
    }
    for (; i < bytes.size(); ++i) h = (h ^ static_cast<uint8_t>(bytes[i])) * 0x100000001b3ull;
    return h;
}

} // namespace

bool save_links(const LinkGraph& g, const std::filesystem::path& file, std::string& error) {
    CacheHead head;
    head.revision = static_cast<uint32_t>(g.archive.size());
    head.entries = g.state.size();
    head.links = g.to.size();
    head.gone = g.gone;
    head.seconds = g.seconds;
    std::string body = g.archive;
    const auto put = [&](const void* p, size_t n) { body.append(static_cast<const char*>(p), n); };
    put(g.state.data(), g.state.size());
    put(g.first.data(), g.first.size() * sizeof(uint32_t));
    put(g.to.data(), g.to.size() * sizeof(uint32_t));
    head.check = checksum(body);
    body.insert(0, reinterpret_cast<const char*>(&head), sizeof head);
    return core::write_atomic(file, body, error);
}

bool load_links(LinkGraph& g, const std::filesystem::path& file, const std::string& archive) {
    g = {};
    std::ifstream in(file, std::ios::binary);
    CacheHead head;
    const CacheHead mine;
    if (!in.read(reinterpret_cast<char*>(&head), sizeof head) || std::memcmp(head.magic, mine.magic, sizeof head.magic) ||
        head.version != kLinkCacheVersion || head.revision != archive.size() || head.entries > UINT32_MAX || head.links > UINT32_MAX)
        return false;
    std::error_code ec;
    const uint64_t size = head.revision + head.entries + (head.entries + 1) * 4 + head.links * 4;
    if (std::filesystem::file_size(file, ec) != sizeof head + size || ec) return false;
    std::string body(static_cast<size_t>(size), 0);
    if (!in.read(body.data(), static_cast<std::streamsize>(size)) || !body.starts_with(archive) || checksum(body) != head.check) return false;
    LinkGraph r;
    r.archive = archive;
    r.gone = head.gone;
    r.seconds = head.seconds;
    r.state.resize(static_cast<size_t>(head.entries));
    r.first.resize(static_cast<size_t>(head.entries) + 1);
    r.to.resize(static_cast<size_t>(head.links));
    const char* p = body.data() + archive.size();
    std::memcpy(r.state.data(), p, r.state.size());
    std::memcpy(r.first.data(), p += r.state.size(), r.first.size() * 4);
    std::memcpy(r.to.data(), p + r.first.size() * 4, r.to.size() * 4);
    // The checksum already says so; a wrong place here would be read past the end.
    if (r.first.front() || r.first.back() != r.to.size() || !std::ranges::is_sorted(r.first)) return false;
    g = std::move(r);
    return true;
}

} // namespace castlemist::extract
