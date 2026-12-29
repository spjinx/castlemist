/// @file
/// @brief Checks our archive decoders against the slow reference decoder, byte by byte.
///
/// gw2dat_cli check-decoders runs this over entries of a Gw2.dat.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <vector>

namespace castlemist::cmp {

/// A decoder under test: raw stored bytes to the finished file.
struct NamedDecoder {
    std::string name;
    std::function<std::vector<uint8_t>(std::span<const uint8_t> raw)> decode;
};

/// Every in-memory way this program unpacks a compressed entry, or takes the checksums out
/// of a stored one.
std::vector<NamedDecoder> entry_decoders(bool compressed);

/// Where one decoder does not agree with the reference.
struct DecoderDifference {
    std::string decoder;
    size_t offset = 0;          ///< The first byte that differs, or the shorter length.
    int expected = -1;          ///< The reference's byte there; -1 past its end.
    int got = -1;               ///< The decoder's byte there; -1 past its end.
    size_t expected_size = 0;
    size_t got_size = 0;
    std::string error;          ///< Set when just one of the two refused the entry: what it said.
};

struct DecoderCheck {
    size_t size = 0;            ///< Of the finished file, by the reference.
    std::string refused;        ///< What the reference said when it cannot unpack the entry.
    std::vector<DecoderDifference> differences;
};

DecoderCheck check_decoders(std::span<const uint8_t> raw, bool compressed, std::span<const NamedDecoder> decoders);

} // namespace castlemist::cmp
