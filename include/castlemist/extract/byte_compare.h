/// @file
/// @brief What differs between two files' bytes. Bytes put in or taken out do not turn
///        everything after them into a change.
/// @ingroup extract
///
/// The two are cut into pieces: Beside (as many bytes on both sides, compared one by one),
/// OnlyLeft and OnlyRight. Where the pieces lie is found by blocks that both files have
/// exactly once. Pure; tested in tests/test_extract_compare_bytes.cpp.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <vector>

namespace castlemist::extract {

struct BytePiece {
    enum class Kind : uint8_t { Beside, OnlyLeft, OnlyRight };
    Kind kind = Kind::Beside;
    size_t left = 0, right = 0;             ///< where it starts in each file
    size_t left_size = 0, right_size = 0;   ///< equal for Beside; 0 on the side that lacks it
    size_t size() const { return left_size > right_size ? left_size : right_size; }
};

/// One place to jump to: @p size bytes of piece @p piece from @p at on. Differences with only a
/// few equal bytes between them are one place.
struct ByteChange {
    uint32_t piece = 0;
    size_t at = 0, size = 0;
};

struct ByteCompare {
    bool same = false;                 ///< every byte, and as many of them
    std::vector<BytePiece> pieces;     ///< all of both files, in order
    std::vector<ByteChange> changes;
    size_t differ = 0;                 ///< bytes that differ beside each other
    size_t only_left = 0, only_right = 0;
    bool gave_up = false;              ///< no matching was done: byte by byte from the start
    bool cut = false;                  ///< there are more changes than `changes` lists
    bool stopped = false;              ///< @p stop was set; nothing else is filled
};

struct ByteLimits {
    size_t match = size_t{256} << 20;  ///< both files together, bytes: above it no blocks are matched
    size_t changes = 200000;
};

ByteCompare compare_bytes(std::span<const uint8_t> left, std::span<const uint8_t> right, const std::atomic<bool>* stop = nullptr,
                          const ByteLimits& limits = {});

/// @brief The two files as rows of 16 bytes: each piece starts a row, so that what belongs together
///        is beside each other.
class ByteRows {
public:
    static constexpr size_t kBytes = 16;
    using Bytes = std::shared_ptr<const std::vector<uint8_t>>;
    ByteRows(Bytes left, Bytes right, std::shared_ptr<const ByteCompare> compare);

    struct Row {
        BytePiece::Kind kind = BytePiece::Kind::Beside;
        size_t left = 0, right = 0;             ///< where it starts in each file
        size_t left_size = 0, right_size = 0;   ///< up to kBytes; 0 on the side that lacks it
        uint32_t changed = 0;                   ///< bit i: byte i differs, or only one side has it
    };
    size_t size() const { return count_; }
    Row row(size_t at) const;
    const ByteCompare& compare() const { return *c_; }
    std::span<const uint8_t> left() const { return *left_; }
    std::span<const uint8_t> right() const { return *right_; }

    /// The row in which change @p i of ByteCompare::changes starts.
    size_t row_of(size_t i) const;
    /// The first change that starts after row @p at (-1: the first), or before it. -1: none.
    int next_change(int at) const;
    int previous_change(int at) const;

private:
    Bytes left_, right_;
    std::shared_ptr<const ByteCompare> c_;
    std::vector<size_t> first_;   ///< each piece's first row
    size_t count_ = 0;
};

} // namespace castlemist::extract
