/// @file
/// @brief Search by picture (castlemist/extract/picture_search.h): the pass that describes every
///        texture, and the file the descriptions are kept in.

#include "castlemist/extract/picture_search.h"

#include <windows.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <mutex>
#include <new>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

#include "castlemist/core/write_atomic.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

namespace castlemist::extract {
namespace {

constexpr int kEnoughPixels = 64;            // a side: 8 to a cell
constexpr size_t kFirstBytes = 0x8004;       // of an entry: enough to unpack its first few
constexpr size_t kSeeThrough = kPrintColours + kPrintCells;
constexpr uint32_t kMostRows = 1u << 24;
constexpr size_t kSlice = 60000;             // files between two writes

bool game_texture(std::span<const uint8_t> d) {
    if (d.size() < 12 || (d[0] != 'A' && d[0] != 'C') || d[1] != 'T') return false;
    for (const char* tail : {"EX", "TX", "EC", "EP", "EU", "ET"})
        if (!std::memcmp(d.data() + 2, tail, 2)) return true;
    return false;
}

std::array<char, 5> format_of(std::span<const uint8_t> d) {
    std::array<char, 5> out{};
    const auto starts = [&](const char* s, size_t n) { return d.size() >= n && !std::memcmp(d.data(), s, n); };
    const auto say = [&](const char* s) { std::memcpy(out.data(), s, std::min<size_t>(std::strlen(s), 4)); };
    if (game_texture(d)) std::memcpy(out.data(), d.data() + 4, 4);
    else if (starts("DDS ", 4)) say("DDS");
    else if (starts("\x89PNG", 4)) say("PNG");
    else if (starts("RIFF", 4)) say("WebP");
    else if (starts("\xFF\xD8", 2)) say("JPEG");
    for (char& c : out)
        if (c && (c < 0x20 || c > 0x7E)) c = '?';
    return out;
}

// A normal map; a picture of one channel.
bool no_picture(const std::array<char, 5>& format) { return !std::strcmp(format.data(), "3DCX") || !std::strcmp(format.data(), "DXTA"); }

struct Head {
    char magic[8] = {'C', 'M', 'P', 'R', 'I', 'N', 'T', 0};
    uint32_t version = kPicturePrintsVersion, archive = 0;   // archive: its length in bytes
    uint32_t rows = 0, colours = 0, see_through = 0, unused = 0;
    uint64_t check = 0;                                      // of everything after the head
};
struct FileRow {
    uint64_t offset;
    uint32_t base, size, crc, at, empty_at;
    uint16_t flag, width, height;
    uint8_t state;
    char format[4];
    uint8_t unused[9];
};
static_assert(sizeof(Head) == 40 && sizeof(FileRow) == 48);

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

const PicturePrints::Row* PicturePrints::find(uint32_t base) const {
    const auto it = std::ranges::lower_bound(rows, base, {}, &Row::base);
    return it != rows.end() && it->base == base ? &*it : nullptr;
}

void PicturePrints::add(Row row, const PicturePrint& print) {
    row.at = row.empty_at = kNone;
    if (row.state == PrintState::Ready) {
        row.at = static_cast<uint32_t>(colours.size() / kPrintColours);
        colours.insert(colours.end(), print.rgb.begin(), print.rgb.end());
        if (print.see_through) {
            row.empty_at = static_cast<uint32_t>(see_through.size() / kSeeThrough);
            see_through.insert(see_through.end(), print.over.begin(), print.over.end());
            see_through.insert(see_through.end(), print.empty.begin(), print.empty.end());
        }
    }
    rows.push_back(row);
}

void PicturePrints::sort() { std::ranges::sort(rows, {}, &Row::base); }

bool save_picture_prints(const PicturePrints& p, const std::filesystem::path& file, std::string& error) {
    Head head;
    head.archive = static_cast<uint32_t>(p.archive.size());
    head.rows = static_cast<uint32_t>(p.rows.size());
    head.colours = static_cast<uint32_t>(p.colours.size() / kPrintColours);
    head.see_through = static_cast<uint32_t>(p.see_through.size() / kSeeThrough);
    std::string body;
    body.reserve(sizeof head + p.archive.size() + p.rows.size() * sizeof(FileRow) + p.colours.size() + p.see_through.size());
    body.assign(sizeof head, 0);
    body += p.archive;
    for (const PicturePrints::Row& r : p.rows) {
        FileRow f{r.offset, r.base, r.size, r.crc, r.at, r.empty_at, r.flag, r.width, r.height, static_cast<uint8_t>(r.state), {}, {}};
        std::memcpy(f.format, r.format.data(), 4);
        body.append(reinterpret_cast<const char*>(&f), sizeof f);
    }
    body.append(reinterpret_cast<const char*>(p.colours.data()), p.colours.size());
    body.append(reinterpret_cast<const char*>(p.see_through.data()), p.see_through.size());
    head.check = checksum(std::string_view(body).substr(sizeof head));
    std::memcpy(body.data(), &head, sizeof head);
    return core::write_atomic(file, body, error);
}

bool load_picture_prints(PicturePrints& p, const std::filesystem::path& file) {
    p = {};
    std::ifstream in(file, std::ios::binary);
    Head head;
    const Head mine;
    if (!in.read(reinterpret_cast<char*>(&head), sizeof head) || std::memcmp(head.magic, mine.magic, sizeof head.magic) ||
        head.version != kPicturePrintsVersion || head.archive > 4096 || head.rows > kMostRows || head.colours > head.rows || head.see_through > head.colours)
        return false;
    const uint64_t size = head.archive + uint64_t{head.rows} * sizeof(FileRow) + uint64_t{head.colours} * kPrintColours + uint64_t{head.see_through} * kSeeThrough;
    std::error_code ec;
    if (std::filesystem::file_size(file, ec) != sizeof head + size || ec) return false;
    std::string body(static_cast<size_t>(size), 0);
    if (!in.read(body.data(), static_cast<std::streamsize>(size)) || checksum(body) != head.check) return false;
    PicturePrints r;
    r.archive = body.substr(0, head.archive);
    const char* at = body.data() + head.archive;
    r.rows.reserve(head.rows);
    for (uint32_t i = 0; i < head.rows; ++i, at += sizeof(FileRow)) {
        FileRow f;
        std::memcpy(&f, at, sizeof f);
        // The checksum already says so; a wrong place here would be read past the end.
        const bool ready = f.state == static_cast<uint8_t>(PrintState::Ready);
        if (f.state > static_cast<uint8_t>(PrintState::Unreadable) || ready != (f.at < head.colours) ||
            (f.empty_at != PicturePrints::kNone && (!ready || f.empty_at >= head.see_through)) || (i && f.base <= r.rows.back().base))
            return false;
        PicturePrints::Row row{f.base, f.size, f.crc, f.offset, f.at, f.empty_at, f.flag, f.width, f.height, static_cast<PrintState>(f.state), {}};
        std::memcpy(row.format.data(), f.format, 4);
        r.rows.push_back(row);
    }
    const auto* bytes = reinterpret_cast<const uint8_t*>(at);
    r.colours.assign(bytes, bytes + size_t{head.colours} * kPrintColours);
    bytes += r.colours.size();
    r.see_through.assign(bytes, bytes + size_t{head.see_through} * kSeeThrough);
    p = std::move(r);
    return true;
}

std::vector<uint32_t> keep_current(PicturePrints& p, std::span<const MftData> entries, std::span<const uint32_t> textures) {
    std::vector<uint32_t> want(textures.begin(), textures.end()), todo;
    std::ranges::sort(want);
    want.erase(std::ranges::unique(want).begin(), want.end());
    std::erase_if(want, [&](uint32_t base) { return !base || base > entries.size(); });
    const auto holds = [&](const PicturePrints::Row& r) {
        return std::ranges::binary_search(want, r.base) && r.made_from(entries[r.base - 1]);
    };
    if (!std::ranges::all_of(p.rows, holds)) {
        PicturePrints kept;
        kept.archive = p.archive;
        for (const PicturePrints::Row& r : p.rows) {
            if (!holds(r)) continue;
            PicturePrint print;
            if (r.at != PicturePrints::kNone) std::copy_n(&p.colours[size_t{r.at} * kPrintColours], kPrintColours, print.rgb.begin());
            if (r.empty_at != PicturePrints::kNone) {
                const uint8_t* s = &p.see_through[size_t{r.empty_at} * kSeeThrough];
                print.see_through = true;
                std::copy_n(s, kPrintColours, print.over.begin());
                std::copy_n(s + kPrintColours, kPrintCells, print.empty.begin());
            }
            kept.add(r, print);
        }
        p = std::move(kept);
    }
    for (uint32_t base : want)
        if (!p.find(base)) todo.push_back(base);
    std::ranges::sort(todo, {}, [&](uint32_t base) { return entries[base - 1].offset; });
    return todo;
}

bool describe_archive(const DescribeInput& in, PicturePrints& out, const std::atomic<bool>& stop, std::string& error,
                      const std::function<void(size_t, size_t)>& progress, int threads) {
    error.clear();
    if (!std::ifstream(in.dat_path, std::ios::binary)) {
        error = "Gw2.dat could not be opened.";
        return false;
    }
    std::mutex m;
    std::atomic<size_t> next{0}, done{0};
    std::atomic<bool> short_of_memory{false};
    const auto work = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        std::ifstream dat(in.dat_path, std::ios::binary);
        PicturePrints mine;
        std::vector<uint8_t> raw;
        for (size_t k; !stop && !short_of_memory && (k = next.fetch_add(1)) < in.todo.size();) {
            const uint32_t base = in.todo[k];
            if (!base || base > in.entries.size()) continue;
            const MftData& e = in.entries[base - 1];
            PicturePrints::Row row;
            row.base = base;
            row.offset = e.offset;
            row.size = e.size;
            row.crc = e.crc;
            row.flag = e.compression_flag;
            PicturePrint print;
            try {
                const auto read = [&](size_t from, size_t to) {
                    raw.resize(to);
                    dat.clear();
                    dat.seekg(static_cast<std::streamoff>(e.offset + from));
                    if (to > from && !dat.read(reinterpret_cast<char*>(raw.data() + from), static_cast<std::streamsize>(to - from)))
                        throw std::runtime_error("short read");
                };
                const size_t first = std::min<size_t>(e.size, kFirstBytes);
                read(0, first);
                const std::vector<uint8_t> head = cmp::decode_entry(raw, e.compression_flag != 0, 16);
                row.format = format_of(head);
                const bool of_the_game = game_texture(head);
                if (of_the_game) {
                    row.width = static_cast<uint16_t>(head[8] | head[9] << 8);
                    row.height = static_cast<uint16_t>(head[10] | head[11] << 8);
                }
                if (no_picture(row.format)) {
                    row.state = PrintState::LeftOut;
                } else {
                    if (e.size > first) read(first, e.size);
                    PicturePixels px;
                    if (in.decode(cmp::decode_entry(raw, e.compression_flag != 0), kEnoughPixels, px) && px.width > 0 && px.height > 0 &&
                        px.rgba.size() >= static_cast<size_t>(px.width) * static_cast<size_t>(px.height) * 4) {
                        if (!of_the_game) {
                            row.width = static_cast<uint16_t>(std::min(px.width, 0xFFFF));
                            row.height = static_cast<uint16_t>(std::min(px.height, 0xFFFF));
                        }
                        print = describe_picture(px.view());
                        row.state = print.one_colour ? PrintState::OneColour : PrintState::Ready;
                    }
                }
            } catch (const std::bad_alloc&) {
                short_of_memory = true;   // not the file's fault: it is read another time
                break;
            } catch (const std::exception&) {
                row.state = PrintState::Unreadable;
            }
            mine.add(row, print);
            const size_t d = done.fetch_add(1) + 1;
            if (progress && (d % 256 == 0 || d == in.todo.size())) progress(d, in.todo.size());
        }
        const std::lock_guard lock(m);
        const auto colours = static_cast<uint32_t>(out.colours.size() / kPrintColours);
        const auto empties = static_cast<uint32_t>(out.see_through.size() / kSeeThrough);
        for (PicturePrints::Row r : mine.rows) {
            if (r.at != PicturePrints::kNone) r.at += colours;
            if (r.empty_at != PicturePrints::kNone) r.empty_at += empties;
            out.rows.push_back(r);
        }
        out.colours.insert(out.colours.end(), mine.colours.begin(), mine.colours.end());
        out.see_through.insert(out.see_through.end(), mine.see_through.begin(), mine.see_through.end());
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
    out.sort();
    if (short_of_memory) error = "There is not enough memory.";
    return !stop && !short_of_memory;
}

bool describe_and_keep(DescribeInput in, PicturePrints& out, const std::filesystem::path& file, const std::atomic<bool>& stop,
                       std::string& error, std::string& unsaved, const std::function<void(size_t, size_t)>& progress) {
    const std::vector<uint32_t> todo = std::exchange(in.todo, {});
    size_t at = 0;
    bool ok = true;
    do {
        in.todo.assign(todo.begin() + static_cast<ptrdiff_t>(at), todo.begin() + static_cast<ptrdiff_t>(std::min(todo.size(), at + kSlice)));
        ok = describe_archive(in, out, stop, error, [&](size_t done, size_t) {
            if (progress) progress(at + done, todo.size());
        });
        at += in.todo.size();
        unsaved.clear();
        save_picture_prints(out, file, unsaved);
    } while (ok && at < todo.size());
    return ok;
}

} // namespace castlemist::extract
