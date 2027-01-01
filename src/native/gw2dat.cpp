#include "castlemist/native/gw2dat.h"
#include "castlemist/native/cmp_decompress_method0.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

/// What load_dat_file() reads once for all.
struct DatTables {
    DatHeader dat_header{};
    MftHeader mft_header{};
    std::vector<MftData> mft_data_list;
    std::vector<MftFileIdData> mft_file_id_data_list;
    std::vector<MftBaseIdData> mft_base_id_data_list;
};
using Tables = std::shared_ptr<const DatTables>;

/// The tables while they are read.
struct DatReading : DatTables {
    std::ifstream dat_file;
    FileInfo file_info;
};

constexpr uint64_t kMftHeaderBytes = 24, kMftRowBytes = 24;   // as stored in the file

// Bytes from `offset` to the end of the file; 0 when `offset` is past it.
uint64_t bytes_after(const DatReading& d, uint64_t offset) {
    return offset < d.file_info.file_size ? d.file_info.file_size - offset : 0;
}

[[noreturn]] void not_a_dat(const DatReading& d) {
    throw std::runtime_error("This is not a Guild Wars 2 data file (Gw2.dat): " + d.file_info.file_path);
}

[[noreturn]] void damaged_dat(const DatReading& d, const char* what) {
    throw std::runtime_error(std::string("The data file is damaged or cut short (") + what + "): " + d.file_info.file_path);
}

void parse_dat_header(DatReading& data_gw2) {
    if (data_gw2.file_info.file_size < sizeof(DatHeader)) not_a_dat(data_gw2);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.version);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.identifier);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.header_size);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.unknown_field);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.chunk_size);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.crc);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.unknown_field_2);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.mft_offset);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.mft_size);
    read_from_file(data_gw2.dat_file, data_gw2.dat_header.flag);

    // "AN": the same check as db::read_dat_fingerprint.
    if (data_gw2.dat_header.identifier[0] != 'A' || data_gw2.dat_header.identifier[1] != 'N') not_a_dat(data_gw2);
    if (bytes_after(data_gw2, data_gw2.dat_header.mft_offset) < kMftHeaderBytes)
        damaged_dat(data_gw2, "its file table is missing");

    if (!data_gw2.dat_file.seekg(static_cast<std::streamoff>(data_gw2.dat_header.mft_offset), std::ios::beg)) {
        throw std::runtime_error("Failed to seek into MFT offset.");
    }
}

void parse_mft_header(DatReading& data_gw2) {
    read_from_file(data_gw2.dat_file, data_gw2.mft_header.identifier);
    read_from_file(data_gw2.dat_file, data_gw2.mft_header.unknown_field);
    read_from_file(data_gw2.dat_file, data_gw2.mft_header.mft_entry_size);
    read_from_file(data_gw2.dat_file, data_gw2.mft_header.unknown_field_2);
    read_from_file(data_gw2.dat_file, data_gw2.mft_header.unknown_field_3);
    if (std::string_view(data_gw2.mft_header.identifier, 3) != "Mft") damaged_dat(data_gw2, "its file table is missing");
}

[[noreturn]] void throw_cut_off(const MftData& entry) {
    throw std::runtime_error("the game archive ends inside this file (" + std::to_string(entry.size) +
                             " bytes at offset " + std::to_string(entry.offset) + "): it is cut short");
}

/// One row of the MFT as the file stores it.
#pragma pack(push, 1)
struct MftRow {
    uint64_t offset;
    uint32_t size;
    uint16_t compression_flag;
    uint16_t entry_flag;
    uint32_t counter;
    uint32_t crc;
};
#pragma pack(pop)
static_assert(sizeof(MftRow) == 24);

constexpr size_t kReadBlock = 32768;   // rows read at a time

template <typename T>
void read_block(std::ifstream& file, T* out, size_t count) {
    if (!file.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(count * sizeof(T))))
        throw std::runtime_error("Failed to read binary data from file.");
}

void parse_mft_data(DatReading& data_gw2) {
    if (data_gw2.mft_header.mft_entry_size == 0) {
        throw std::runtime_error("MFT reports zero entries.");
    }

    const uint64_t entry_count = data_gw2.mft_header.mft_entry_size - 1;
    // Checked before the list is made: a wrong count would ask for up to 170 GB.
    if (entry_count > (bytes_after(data_gw2, data_gw2.dat_header.mft_offset) - kMftHeaderBytes) / kMftRowBytes)
        damaged_dat(data_gw2, "its file table does not fit in the file");
    data_gw2.mft_data_list.resize(entry_count);

    // Every viewer that opens a file parses this table (800,000 rows): read in blocks, not
    // field by field.
    std::vector<MftRow> block(kReadBlock);
    for (uint64_t i = 0; i < entry_count;) {
        const size_t n = static_cast<size_t>(std::min<uint64_t>(block.size(), entry_count - i));
        read_block(data_gw2.dat_file, block.data(), n);
        for (size_t k = 0; k < n; ++k, ++i) {
            const MftRow& row = block[k];
            MftData& entry = data_gw2.mft_data_list[i];
            entry.original_index = i;
            entry.offset = row.offset;
            entry.size = row.size;
            entry.compression_flag = row.compression_flag;
            entry.entry_flag = row.entry_flag;
            entry.counter = row.counter;
            entry.crc = row.crc;
        }
    }

    for (size_t row = 0; row < data_gw2.mft_data_list.size(); ++row) {
        MftData& entry = data_gw2.mft_data_list[row];
        entry.framed = row != 0 && row != MFT_ENTRY_INDEX_NUM && entry.offset != data_gw2.dat_header.mft_offset;
    }

    // For entries stored uncompressed (flag == 0), the CRC-stripped size *is*
    // the final size, so it can be computed up front without decompressing.
    for (auto& entry : data_gw2.mft_data_list) {
        if (entry.compression_flag != 0) {
            continue;
        }

        entry.uncompressed_size = static_cast<uint32_t>(castlemist::cmp::unframed_size(entry.size));
    }
}

void parse_mft_file_id_data(DatReading& data_gw2) {
    if (MFT_ENTRY_INDEX_NUM >= data_gw2.mft_data_list.size()) {
        throw std::runtime_error("MFT_ENTRY_INDEX_NUM is out of bounds.");
    }

    const MftData& index_entry = data_gw2.mft_data_list[MFT_ENTRY_INDEX_NUM];
    const size_t num_entries = index_entry.size / sizeof(MftFileIdData);
    if (index_entry.size > bytes_after(data_gw2, index_entry.offset))
        damaged_dat(data_gw2, "its file id table does not fit in the file");
    data_gw2.mft_file_id_data_list.resize(num_entries);

    if (!data_gw2.dat_file.seekg(static_cast<std::streamoff>(index_entry.offset), std::ios::beg)) {
        throw std::runtime_error("Failed to seek to MFT file ID data offset.");
    }

    static_assert(sizeof(MftFileIdData) == 8, "the file's own pair");
    if (num_entries != 0) read_block(data_gw2.dat_file, data_gw2.mft_file_id_data_list.data(), num_entries);

    // The canonical mapping (N10, review R20 #7): one rule shared by every lookup here,
    // by the index builder's file_ids table and by the archive revision hash.
    //  - A pair with baseId 0 is dropped: baseIds start at 1. The retail table carries
    //    one such pair, (0, 0).
    //  - A fileId listed more than once maps to its highest baseId that has an MFT row;
    //    only when none of its baseIds has a row does it keep the highest of them. A
    //    fileId whose baseId is past the last row stays "found, not valid" (gw2dat_cli
    //    resolve/lookup, contract K2), not silently unknown.
    // So get_by_base_id, the SQL file_ids table and archive_identity_of() all describe
    // the same mapping, independent of the order the pairs are stored in.
    auto& list = data_gw2.mft_file_id_data_list;
    const uint64_t rows = data_gw2.mft_data_list.size();
    list.erase(std::remove_if(list.begin(), list.end(), [](const MftFileIdData& p) { return p.base_id == 0; }),
               list.end());
    std::sort(list.begin(), list.end(), [rows](const MftFileIdData& a, const MftFileIdData& b) {
        if (a.file_id != b.file_id) return a.file_id < b.file_id;
        const bool ra = a.base_id <= rows, rb = b.base_id <= rows;
        if (ra != rb) return !ra;  // pairs with a row sort last, so they win
        return a.base_id < b.base_id;
    });
    // Keep the last pair of each run of equal fileIds (the highest baseId with a row).
    size_t keep = 0;
    for (size_t i = 0; i < list.size(); ++i) {
        if (i + 1 < list.size() && list[i + 1].file_id == list[i].file_id) continue;
        list[keep++] = list[i];
    }
    list.resize(keep);

    // The same pairs by baseId, each baseId's fileIds in ascending order (as the list has
    // them): counted into place for the baseIds with a row, sorted for the few past the last.
    std::vector<uint32_t> start(rows + 2, 0);
    std::vector<MftFileIdData> beyond;
    for (const MftFileIdData& p : list) {
        if (p.base_id <= rows) ++start[p.base_id + 1];
        else beyond.push_back(p);
    }
    size_t bases = 0;
    for (size_t b = 1; b < start.size(); ++b) {
        bases += start[b] != 0;
        start[b] += start[b - 1];
    }
    std::vector<uint32_t> files(start.back());
    std::vector<uint32_t> next(start.begin(), start.end() - 1);
    for (const MftFileIdData& p : list)
        if (p.base_id <= rows) files[next[p.base_id]++] = p.file_id;

    auto& by_base = data_gw2.mft_base_id_data_list;
    by_base.reserve(bases + beyond.size());
    for (uint64_t b = 1; b <= rows; ++b)
        if (start[b] != start[b + 1])
            by_base.push_back(MftBaseIdData{{files.begin() + start[b], files.begin() + start[b + 1]},
                                            static_cast<uint32_t>(b)});
    std::stable_sort(beyond.begin(), beyond.end(),
                     [](const MftFileIdData& a, const MftFileIdData& b) { return a.base_id < b.base_id; });
    for (const MftFileIdData& p : beyond) {
        if (by_base.empty() || by_base.back().base_id != p.base_id) by_base.push_back(MftBaseIdData{{}, p.base_id});
        by_base.back().file_id.push_back(p.file_id);
    }
}

/// The stored blocks of one entry, read from the disk as they are asked for.
class DiskBlocks {
public:
    DiskBlocks(const std::string& path, const MftData& entry)
        : entry_(entry), left_(entry.size), blocks_((size_t(entry.size) + CHUNK_SIZE - 1) / CHUNK_SIZE) {
        // The reads are block-sized or larger: no second buffer in the stream.
        file_.rdbuf()->pubsetbuf(nullptr, 0);
        file_.open(path, std::ios::binary);
        if (!file_.is_open()) throw std::runtime_error("Failed to open file: " + path);
        file_.seekg(static_cast<std::streamoff>(entry.offset));
    }

    std::span<const uint8_t> next() {
        if (pos_ == have_) fill();
        const size_t n = std::min(CHUNK_SIZE, have_ - pos_);
        const std::span<const uint8_t> block(buffer_.data() + pos_, n);
        if (n == 0) return block;
        if (entry_.framed && !castlemist::cmp::block_crc_ok(block.data(), n))
            throw castlemist::cmp::entry_damaged(block_, blocks_);
        pos_ += n;
        ++block_;
        return block;
    }

private:
    void fill() {
        // One block first, for a caller that only wants the head; then larger reads.
        have_ = std::min(left_, block_ == 0 ? CHUNK_SIZE : kPiece);
        pos_ = 0;
        if (have_ == 0) return;
        if (buffer_.size() < have_) buffer_.resize(have_);
        if (!file_.read(reinterpret_cast<char*>(buffer_.data()), static_cast<std::streamsize>(have_)))
            throw_cut_off(entry_);
        left_ -= have_;
    }

    static constexpr size_t kPiece = 16 * CHUNK_SIZE;
    std::ifstream file_;
    const MftData& entry_;
    size_t left_;
    size_t blocks_, block_ = 0;
    std::vector<uint8_t> buffer_;
    size_t pos_ = 0, have_ = 0;
};

/// Which file, in which state.
struct FileState {
    uint64_t volume = 0, file = 0, size = 0, written = 0;
    // The archive's header and the start of its file table: the game can hold the file open for
    // hours, and Windows may date its writes only when it lets go.
    std::array<char, sizeof(DatHeader) + kMftHeaderBytes + 4 * kMftRowBytes> head{};

    bool operator==(const FileState&) const = default;
};

/// Nothing when Windows cannot tell.
std::optional<FileState> state_of(const std::string& path) {
    const HANDLE h = CreateFileA(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::nullopt;
    const std::unique_ptr<void, decltype(&CloseHandle)> closes(h, &CloseHandle);
    const auto read_at = [h](uint64_t offset, char* out, size_t n) {   // less than n at the end of the file
        OVERLAPPED at{};
        at.Offset = static_cast<DWORD>(offset);
        at.OffsetHigh = static_cast<DWORD>(offset >> 32);
        DWORD got = 0;
        return ReadFile(h, out, static_cast<DWORD>(n), &got, &at) || GetLastError() == ERROR_HANDLE_EOF;
    };
    FileState s;
    DatHeader header{};
    if (!read_at(0, s.head.data(), sizeof header)) return std::nullopt;
    std::memcpy(&header, s.head.data(), sizeof header);
    BY_HANDLE_FILE_INFORMATION i;
    if (!GetFileInformationByHandle(h, &i)) return std::nullopt;
    const auto wide = [](DWORD high, DWORD low) { return uint64_t{high} << 32 | low; };
    s.volume = i.dwVolumeSerialNumber;
    s.file = wide(i.nFileIndexHigh, i.nFileIndexLow);
    s.size = wide(i.nFileSizeHigh, i.nFileSizeLow);
    s.written = wide(i.ftLastWriteTime.dwHighDateTime, i.ftLastWriteTime.dwLowDateTime);
    if (header.mft_offset < s.size &&
        !read_at(header.mft_offset, s.head.data() + sizeof header, s.head.size() - sizeof header))
        return std::nullopt;
    return s;
}

/// Written in the last two seconds: a second write could still carry the same time.
bool just_written(const FileState& s) {
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return s.written + 20'000'000 > (uint64_t{now.dwHighDateTime} << 32 | now.dwLowDateTime);
}

void read_tables(DatReading& r, const std::string& file_path) {
    r.dat_file.open(file_path, std::ios::binary | std::ios::ate);
    if (!r.dat_file.is_open()) {
        throw std::runtime_error("Failed to open file: " + file_path);
    }

    r.file_info.file_path = file_path;
    r.file_info.file_size = static_cast<uint64_t>(r.dat_file.tellg());
    r.dat_file.seekg(0, std::ios::beg);

    parse_dat_header(r);
    parse_mft_header(r);
    parse_mft_data(r);
    parse_mft_file_id_data(r);
}

/// Puts @p t into @p dat. One owner for all three lists: they live and go together.
void hand_out(Gw2Dat& dat, const Tables& t, FileInfo info) {
    dat.file_info = std::move(info);
    dat.dat_header = t->dat_header;
    dat.mft_header = t->mft_header;
    dat.mft_data_list = SharedList<MftData>({t, &t->mft_data_list});
    dat.mft_file_id_data_list = SharedList<MftFileIdData>({t, &t->mft_file_id_data_list});
    dat.mft_base_id_data_list = SharedList<MftBaseIdData>({t, &t->mft_base_id_data_list});
}

/// Reads the tables from the file into @p dat. After an error @p dat has what was read before
/// it: some callers go on with that.
Tables read_anew(Gw2Dat& dat, const std::string& file_path) {
    for (int tries_left = 3;; --tries_left) {
        const std::optional<FileState> before = state_of(file_path);
        DatReading r;
        std::exception_ptr failed;
        try {
            read_tables(r, file_path);
        } catch (const std::exception&) {
            failed = std::current_exception();
        }
        const std::optional<FileState> after = before ? state_of(file_path) : std::nullopt;
        if (before != after) {
            // Written to meanwhile: these can be half the old and half the new tables.
            if (tries_left) {
                Sleep(100);
                continue;
            }
            // The game can write files for minutes; only new tables stand in the way.
            if (!failed && !(after && after->head == before->head && after->file == before->file))
                throw std::runtime_error("The data file is being changed right now. Try again when the update is done: " + file_path);
        }
        const Tables t = std::make_shared<const DatTables>(std::move(static_cast<DatTables&>(r)));
        hand_out(dat, t, std::move(r.file_info));
        if (failed) std::rethrow_exception(failed);
        return t;
    }
}

/// Tables somebody has, or reads right now.
struct Opened {
    FileState state;
    std::weak_ptr<const DatTables> tables;
    std::shared_future<Tables> reading;   // valid only until they are read: it would keep them
};
std::mutex g_opened_mutex;   // held for a look at the list, never while a file is read
std::vector<Opened> g_opened;

/// A place in the list while its tables are read; gone again when that fails.
class Reader {
public:
    /// With g_opened_mutex held.
    explicit Reader(const FileState& s) : state_(s) { g_opened.push_back({s, {}, promise_.get_future().share()}); }
    ~Reader() {
        if (!done_) finish(nullptr);
        SetThreadPriority(GetCurrentThread(), priority_);
    }
    Reader(const Reader&) = delete;
    Reader& operator=(const Reader&) = delete;
    /// @p t null: whoever waits looks at the file again.
    void finish(const Tables& t) {
        done_ = true;
        {
            const std::lock_guard lock(g_opened_mutex);
            const auto it = std::find_if(g_opened.begin(), g_opened.end(),
                                         [&](const Opened& o) { return o.reading.valid() && o.state == state_; });
            if (t) it->tables = t, it->reading = {};
            else g_opened.erase(it);
        }
        promise_.set_value(t);
    }

private:
    FileState state_;
    std::promise<Tables> promise_;
    bool done_ = false;
    // A quiet worker reads at the usual speed here: a window may be waiting for the same tables.
    int priority_ = [] {
        const int was = GetThreadPriority(GetCurrentThread());
        if (was < THREAD_PRIORITY_NORMAL) SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
        return was;
    }();
};

} // namespace

void load_dat_file_anew(Gw2Dat& data_gw2, const std::string& file_path) { read_anew(data_gw2, file_path); }

size_t open_dat_tables() {
    const std::lock_guard lock(g_opened_mutex);
    return static_cast<size_t>(std::count_if(g_opened.begin(), g_opened.end(),
                                             [](const Opened& o) { return o.reading.valid() || !o.tables.expired(); }));
}

void load_dat_file(Gw2Dat& data_gw2, const std::string& file_path) {
    for (;;) {
        const std::optional<FileState> state = state_of(file_path);
        if (!state || just_written(*state)) {
            read_anew(data_gw2, file_path);
            return;
        }
        Tables tables;
        std::shared_future<Tables> reading;
        std::optional<Reader> reader;
        {
            const std::lock_guard lock(g_opened_mutex);
            std::erase_if(g_opened, [](const Opened& o) { return !o.reading.valid() && o.tables.expired(); });
            const auto it = std::find_if(g_opened.begin(), g_opened.end(), [&](const Opened& o) { return o.state == *state; });
            if (it == g_opened.end()) reader.emplace(*state);
            else if (it->reading.valid()) reading = it->reading;
            else tables = it->tables.lock();
        }
        if (reader) {
            tables = read_anew(data_gw2, file_path);
            // Changed while it was read: these are for this caller alone.
            reader->finish(state_of(file_path) == state ? tables : nullptr);
            return;
        }
        if (reading.valid()) tables = reading.get();
        if (!tables) continue;   // it failed for the other thread, or the last user just left
        hand_out(data_gw2, tables, FileInfo{file_path, state->size});
        return;
    }
}

std::vector<uint8_t> read_entry_bytes(const std::string& file_path, const MftData& entry) {
    if (entry.size == 0) {
        return {};
    }

    std::ifstream file(file_path, std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open file: " + file_path);
    }

    std::vector<uint8_t> raw_data(entry.size);
    file.seekg(static_cast<std::streamoff>(entry.offset));
    file.read(reinterpret_cast<char*>(raw_data.data()), entry.size);

    if (file.gcount() != static_cast<std::streamsize>(entry.size)) {
        throw_cut_off(entry);
    }

    return raw_data;
}

std::vector<uint8_t> read_entry(const std::string& file_path, const MftData& entry, size_t max_output) {
    namespace cmp = castlemist::cmp;
    if (entry.size == 0 || max_output == 0) return {};
    if (entry.compression_flag != 0) {
        DiskBlocks blocks(file_path, entry);
        std::vector<uint8_t> out = cmp::decompress_blocks(blocks, max_output);
        if (max_output == SIZE_MAX)
            while (!blocks.next().empty()) {}   // what the stream did not need is checked too
        return out;
    }
    const size_t size = std::min(cmp::unframed_size(entry.size), max_output);
    if (size > cmp::max_entry_output) throw cmp::entry_too_large();
    if (max_output == SIZE_MAX) {   // one read, one buffer
        std::vector<uint8_t> raw = read_entry_bytes(file_path, entry);
        if (const size_t bad = entry.framed ? cmp::first_bad_block(raw) : cmp::no_bad_block; bad != cmp::no_bad_block)
            throw cmp::entry_damaged(bad, (raw.size() + CHUNK_SIZE - 1) / CHUNK_SIZE);
        return cmp::strip_in_place(std::move(raw));
    }
    std::vector<uint8_t> out;
    out.reserve(size);
    DiskBlocks blocks(file_path, entry);
    while (out.size() < size) {
        const std::span<const uint8_t> block = blocks.next();
        if (block.size() <= 4) break;
        const size_t n = std::min(block.size() - 4, size - out.size());
        out.insert(out.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(n));
    }
    return out;
}

void read_stored_entry(const std::string& file_path, const MftData& entry,
                       const std::function<void(std::span<const uint8_t>)>& piece) {
    if (entry.size == 0) return;
    DiskBlocks blocks(file_path, entry);
    for (std::span<const uint8_t> block = blocks.next(); !block.empty(); block = blocks.next())
        if (block.size() > 4) piece(block.first(block.size() - 4));
}

std::vector<uint8_t> extract_compressed_data(Gw2Dat& data_gw2, uint32_t mft_index) {
    if (mft_index >= data_gw2.mft_data_list.size()) {
        throw std::out_of_range("MFT index out of range: " + std::to_string(mft_index));
    }
    return read_entry_bytes(data_gw2.file_info.file_path, data_gw2.mft_data_list[mft_index]);
}

std::vector<uint32_t> search_by_base_id(Gw2Dat& data_gw2, uint32_t base_id) {
    std::vector<uint32_t> results;

    uint64_t divisor = 1;   // 64-bit: 10^10 for a ten-digit id
    for (uint32_t temp = base_id; temp > 0; temp /= 10) {
        divisor *= 10;
    }

    for (const auto& entry : data_gw2.mft_base_id_data_list) {
        uint32_t num = entry.base_id;
        while (num >= base_id) {
            if (num % divisor == base_id) {
                results.push_back(entry.base_id);
                break;
            }
            num /= 10;
        }
    }

    std::sort(results.begin(), results.end());
    return results;
}

uint32_t get_by_base_id(Gw2Dat& data_gw2, uint32_t file_id) {
    // mft_file_id_data_list is sorted by file_id (parse_mft_file_id_data), so the
    // first entry not less than file_id is the first equal one, as a scan found.
    const auto& list = data_gw2.mft_file_id_data_list;
    const auto it = std::lower_bound(
        list.begin(), list.end(), file_id,
        [](const MftFileIdData& e, uint32_t key) { return e.file_id < key; });
    if (it != list.end() && it->file_id == file_id) {
        return it->base_id;
    }
    return 0;
}

std::vector<uint32_t> get_by_file_id(Gw2Dat& data_gw2, uint32_t base_id) {
    // mft_base_id_data_list is sorted by base_id (parse_mft_file_id_data).
    const auto& list = data_gw2.mft_base_id_data_list;
    const auto it = std::lower_bound(
        list.begin(), list.end(), base_id,
        [](const MftBaseIdData& e, uint32_t key) { return e.base_id < key; });
    if (it != list.end() && it->base_id == base_id) {
        std::vector<uint32_t> file_ids = it->file_id;
        std::sort(file_ids.begin(), file_ids.end());
        return file_ids;
    }
    return {};
}

std::vector<uint32_t> search_by_file_id(Gw2Dat& data_gw2, uint32_t file_id) {
    std::vector<uint32_t> results;

    uint64_t divisor = 1;   // 64-bit: 10^10 for a ten-digit id
    for (uint32_t temp = file_id; temp > 0; temp /= 10) {
        divisor *= 10;
    }

    for (const auto& entry : data_gw2.mft_file_id_data_list) {
        uint32_t num = entry.file_id;
        while (num >= file_id) {
            if (num % divisor == file_id) {
                results.push_back(entry.file_id);
                break;
            }
            num /= 10;
        }
    }

    std::sort(results.begin(), results.end());
    return results;
}

bool mft_row_of_base_id(const Gw2Dat& data_gw2, uint64_t base_id, uint32_t& row) {
    if (base_id == 0 || base_id - 1 >= data_gw2.mft_data_list.size()) {
        return false;
    }
    row = static_cast<uint32_t>(base_id - 1);
    return true;
}

bool mft_row_of_file_id(Gw2Dat& data_gw2, uint64_t file_id, uint32_t& base_id, uint32_t& row) {
    base_id = 0;
    if (file_id == 0 || file_id > UINT32_MAX) {
        return false;
    }
    base_id = get_by_base_id(data_gw2, static_cast<uint32_t>(file_id));
    return mft_row_of_base_id(data_gw2, base_id, row);
}

bool parse_id_text(const std::string& text, uint32_t& id, std::string& why) {
    why.clear();
    if (text.empty()) {
        why = "is not an id (decimal digits only)";
        return false;
    }
    uint64_t v = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') {
            why = "is not an id (decimal digits only)";
            return false;
        }
    }
    for (const char c : text) {
        v = v * 10 + static_cast<uint64_t>(c - '0');
        if (v > UINT32_MAX) {
            why = "out of range (ids are 32-bit, at most 4294967295)";
            return false;
        }
    }
    id = static_cast<uint32_t>(v);
    return true;
}
