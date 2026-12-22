#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

#include "memscope/encoded_line.hpp"

namespace memscope {

// Frequent Pattern Compression, from Alameldeen and Wood, Technical Report 1500, Table 1.
// The values are the paper's 3-bit prefixes.
enum class FpcPattern : std::uint8_t {
    zero_run = 0b000,
    signed_4_bit = 0b001,
    signed_byte = 0b010,
    signed_halfword = 0b011,
    // The paper does not say which half is zero. Here it is the lower one.
    zero_padded_halfword = 0b100,
    two_signed_bytes = 0b101,
    repeated_byte = 0b110,
    uncompressed = 0b111,
};
constexpr std::size_t kFpcPatternCount = 8;

// Says whether the line is compressed. Like BDI's tag, it is counted apart from the line's data.
constexpr unsigned kFpcFlagBits = 1;

struct FpcLine {
    // False if encoding would not have made the line smaller, so it is stored raw.
    bool compressed;
    // Indexed by pattern; all zero for a raw line. Each word of a zero run is counted.
    std::array<std::uint8_t, kFpcPatternCount> words_by_pattern;
    EncodedLine encoded;
};

// Layout: flag, then every prefix with its zero-run length, then the data of every word. The
// paper also puts prefixes and run lengths first, to speed up decompression.
FpcLine fpc_encode(Line line);

// Returns the original line. Throws std::invalid_argument if a zero run passes the end of the
// line and std::out_of_range for truncated input.
LineBuffer fpc_decode(std::span<const std::byte> encoded);

}  // namespace memscope
