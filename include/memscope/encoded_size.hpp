#pragma once

#include <cstdint>

namespace memscope {

// Sizes are in bits, because tags and masks are smaller than a byte.
struct EncodedSize {
    std::uint64_t payload_bits = 0;
    std::uint64_t metadata_bits = 0;

    [[nodiscard]] std::uint64_t total_bits() const { return payload_bits + metadata_bits; }

    EncodedSize& operator+=(const EncodedSize& other) {
        payload_bits += other.payload_bits;
        metadata_bits += other.metadata_bits;
        return *this;
    }
};

}  // namespace memscope
