#ifndef GW2DAT_H
#define GW2DAT_H

#include <cstdint>
#include <fstream>
#include <functional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include "castlemist/native/file_id_list.h"
#include "castlemist/native/shared_list.h"

constexpr size_t DAT_MAGIC_NUMBER = 3;
constexpr size_t MFT_MAGIC_NUMBER = 4;
constexpr size_t MFT_ENTRY_INDEX_NUM = 1;
constexpr size_t CHUNK_SIZE = 0x10000;

#pragma pack(push, 1)
struct DatHeader {
    uint8_t version;
    char identifier[DAT_MAGIC_NUMBER];
    uint32_t header_size;
    uint32_t unknown_field;
    uint32_t chunk_size;
    uint32_t crc;
    uint32_t unknown_field_2;
    uint64_t mft_offset;
    uint32_t mft_size;
    uint32_t flag;
};

struct MftHeader {
    char identifier[MFT_MAGIC_NUMBER];
    uint64_t unknown_field;
    uint32_t mft_entry_size;
    uint32_t unknown_field_2;
    uint32_t unknown_field_3;
};
#pragma pack(pop)

struct MftData {
    uint64_t original_index = 0;
    uint64_t offset = 0;
    uint32_t size = 0;
    uint16_t compression_flag = 0;
    uint16_t entry_flag = 0;
    uint32_t counter = 0;
    uint32_t crc = 0;
    uint32_t uncompressed_size = 0;
    // A CRC-32C follows every 0xFFFC bytes (cmp_crc32c.hpp). Not so for the archive's own
    // three rows: its header (row 0), the file-id table (row 1) and the MFT itself.
    bool framed = true;
};

struct MftFileIdData {
    uint32_t file_id;
    uint32_t base_id;
};

struct MftBaseIdData {
    FileIdList file_id;
    uint32_t base_id;
};

struct FileInfo {
    std::string file_path;
    uint64_t file_size = 0;
};

// An opened archive. Each user has one of its own; the three lists in it are the same rows in
// memory for all who have the same file open (load_dat_file). They read like const vectors;
// who must change a row does it through edit(), on a copy that only that user sees.
struct Gw2Dat {
    FileInfo file_info;
    DatHeader dat_header{};
    MftHeader mft_header{};
    SharedList<MftData> mft_data_list;
    SharedList<MftFileIdData> mft_file_id_data_list;
    SharedList<MftBaseIdData> mft_base_id_data_list;
};

template <typename T>
void read_from_file(std::ifstream& file, T& value) {
    if (!file.read(reinterpret_cast<char*>(&value), sizeof(T))) {
        throw std::runtime_error("Failed to read binary data from file.");
    }
}

template <typename T, size_t N>
void read_from_file(std::ifstream& file, T (&array)[N]) {
    if (!file.read(reinterpret_cast<char*>(array), sizeof(T) * N)) {
        throw std::runtime_error("Failed to read binary array from file.");
    }
}

// Opens an archive: its header and tables (some 55 MB for the game's own). Entry bytes are
// read on demand by read_entry_bytes() and read_entry() below, each call through a file
// handle of its own, so nothing here holds the file open.
//
// The tables are read once for each file and each state of it (size, time of writing, header):
// while anybody still has them, the next caller gets the same rows, and the last one to let go
// frees them. A file that changed since has other tables: who opened it before keeps the old
// ones, who opens it now gets the new ones, never a mix of the two. Two threads that open the
// same file at once read it once; the second waits for the first.
//
// Any thread, as long as no other uses this same `data_gw2` meanwhile. Throws
// std::runtime_error when the file is no archive, is damaged, or its tables are being written
// at this moment.
void load_dat_file(Gw2Dat& data_gw2, const std::string& file_path);

// The same, but always read from the file and shared with nobody: for who checks what the
// file holds now.
void load_dat_file_anew(Gw2Dat& data_gw2, const std::string& file_path);

// How many files' tables load_dat_file() has in memory now, for the tests.
size_t open_dat_tables();

// Reads the raw, still CRC32C-laced bytes for one MFT entry straight off
// disk, via a fresh file handle scoped to this call -- thread-safe to call
// concurrently (including from a background thread) as long as `entry` and
// `file_path` outlive the call, which is easiest to guarantee by copying
// them (both are cheap: a path string and one small POD struct).
std::vector<uint8_t> read_entry_bytes(const std::string& file_path, const MftData& entry);

// One entry's finished bytes, checked: read in pieces, each piece's CRC-32C compared
// (when entry.framed) and unpacked as it comes, so the packed bytes are never in memory
// as a whole. Thread-safe like read_entry_bytes().
// Throws castlemist::cmp::entry_damaged for a wrong CRC, cmp::decode_error for a stream
// that does not unpack or an entry over cmp::max_entry_output, std::runtime_error when the
// archive cannot be read or ends inside the entry.
// max_output: only the first bytes, and only the pieces they need are read and checked.
std::vector<uint8_t> read_entry(const std::string& file_path, const MftData& entry, size_t max_output = SIZE_MAX);

// A stored (not packed) entry's bytes, checked and given to `piece` as they are read, so a
// 100 MB movie needs next to no memory. Throws as read_entry(): pieces given before a
// damaged one were good, but the file is not whole.
void read_stored_entry(const std::string& file_path, const MftData& entry,
                       const std::function<void(std::span<const uint8_t>)>& piece);

// Convenience wrapper: looks up data_gw2.mft_data_list[mft_index] and calls
// read_entry_bytes(). Only safe to call from the thread that owns data_gw2
// (no synchronization -- for cross-thread use, copy the MftData entry and
// call read_entry_bytes() directly instead, see entry_extractor.h).
std::vector<uint8_t> extract_compressed_data(Gw2Dat& data_gw2, uint32_t mft_index);

std::vector<uint32_t> search_by_base_id(Gw2Dat& data_gw2, uint32_t base_id);
// get_by_base_id / get_by_file_id binary-search the two lists, so they require
// mft_file_id_data_list sorted by file_id and mft_base_id_data_list sorted by
// base_id -- exactly how load_dat_file leaves them. Returns 0 / empty on a miss.
// load_dat_file canonicalizes the file-id table (N10): pairs with baseId 0 are
// dropped and a repeated fileId keeps its highest baseId that has an MFT row (its
// highest baseId when none has one), so each fileId appears once -- the same mapping
// the index's file_ids table stores.
uint32_t get_by_base_id(Gw2Dat& data_gw2, uint32_t file_id);
std::vector<uint32_t> get_by_file_id(Gw2Dat& data_gw2, uint32_t base_id);
std::vector<uint32_t> search_by_file_id(Gw2Dat& data_gw2, uint32_t file_id);

// Id kinds (contract K2, step 1). A baseId is 1-based and 0 is never valid;
// an MFT row is the 0-based index into mft_data_list, and row = baseId - 1
// (parse_mft_data keeps mft_entry_size - 1 rows, so row i holds baseId i + 1).
// A fileId is the game's logical id, mapped to a baseId by the file-id table;
// fileId 0 is the null reference and is never valid. These two functions are
// the one conversion; callers do not subtract 1 themselves.

// baseId -> MFT row. False for baseId 0 or a baseId with no row.
bool mft_row_of_base_id(const Gw2Dat& data_gw2, uint64_t base_id, uint32_t& row);

// fileId -> baseId (file-id table) -> MFT row. @p base_id gets the table's
// baseId, 0 when fileId is 0, above 32 bits or not in the table. False when
// there is no baseId or that baseId has no row.
bool mft_row_of_file_id(Gw2Dat& data_gw2, uint64_t file_id, uint32_t& base_id, uint32_t& row);

// The one checked parser for a fileId / baseId / MFT row typed by a user
// (review R4 I1): the whole of @p text must be decimal digits and the value
// at most 4294967295. No sign, space, hex or trailing text, and never a
// wrap-around (std::stoul("4294974297") cast to 32 bits is 7001). False with
// @p why ("is not an id (decimal digits only)" or "out of range (ids are
// 32-bit, at most 4294967295)") otherwise. 0 parses; whether 0 is a valid id
// is the caller's rule. Used by gw2dat_cli, the viewers and the research tools.
bool parse_id_text(const std::string& text, uint32_t& id, std::string& why);

#endif // GW2DAT_H
