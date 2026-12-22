#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "memscope/encoded_line.hpp"

namespace memscope {

// Base-Delta-Immediate compression, from Pekhimenko et al., PACT 2012, Table 2 and section 5.1.
// The values are the paper's 4-bit encoding tags.
enum class BdiMode : std::uint8_t {
    zeros = 0b0000,
    repeated_value = 0b0001,
    base8_delta1 = 0b0010,
    base8_delta2 = 0b0011,
    base8_delta4 = 0b0100,
    base4_delta1 = 0b0101,
    base4_delta2 = 0b0110,
    base2_delta1 = 0b0111,
    uncompressed = 0b1111,
};

// The tag identifies the mode and is stored apart from the line's data in the paper's cache.
constexpr unsigned kBdiTagBits = 4;

struct BdiLine {
    BdiMode mode;
    EncodedLine encoded;
};

// Uses the mode with the smallest total size. Layout: tag, base mask, base, deltas.
BdiLine bdi_encode(Line line);

// Returns the original line. Throws std::invalid_argument for an unknown tag and
// std::out_of_range for truncated input.
LineBuffer bdi_decode(std::span<const std::byte> encoded);

}  // namespace memscope
