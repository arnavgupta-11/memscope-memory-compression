#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>

#include "memscope/bit_stream.hpp"
#include "memscope/encoded_line.hpp"

namespace memscope {

static_assert(std::endian::native == std::endian::little,
              "words are defined as little-endian and are copied straight from memory");

// Treats the low bits of value as a signed number and extends it to 64 bits.
inline std::uint64_t sign_extend(std::uint64_t value, unsigned from_bits) {
    const unsigned shift = 64 - from_bits;
    return static_cast<std::uint64_t>(static_cast<std::int64_t>(value << shift) >> shift);
}

inline void write_raw_line(BitWriter& writer, Line line) {
    for (const std::byte value : line) {
        writer.write(std::to_integer<std::uint64_t>(value), 8);
    }
}

inline LineBuffer read_raw_line(BitReader& reader) {
    LineBuffer line{};
    for (std::byte& value : line) {
        value = static_cast<std::byte>(reader.read(8));
    }
    return line;
}

}  // namespace memscope
