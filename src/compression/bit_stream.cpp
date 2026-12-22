#include "memscope/bit_stream.hpp"

#include <algorithm>
#include <stdexcept>

namespace memscope {
namespace {

constexpr unsigned kByteBits = 8;

void require_room(std::size_t position, unsigned width, std::size_t byte_count) {
    if (position + width > byte_count * kByteBits) {
        throw std::out_of_range("bit stream is too short");
    }
}

}  // namespace

void BitWriter::write(std::uint64_t value, unsigned width) {
    require_room(position_, width, bytes_.size());
    while (width > 0) {
        const auto used = static_cast<unsigned>(position_ % kByteBits);
        const unsigned count = std::min(width, kByteBits - used);
        const std::uint64_t part = value & ((1U << count) - 1);
        bytes_[position_ / kByteBits] |= static_cast<std::byte>(part << used);
        value >>= count;
        width -= count;
        position_ += count;
    }
}

std::uint64_t BitReader::read(unsigned width) {
    require_room(position_, width, bytes_.size());
    std::uint64_t value = 0;
    unsigned done = 0;
    while (done < width) {
        const auto used = static_cast<unsigned>(position_ % kByteBits);
        const unsigned count = std::min(width - done, kByteBits - used);
        const auto byte = std::to_integer<std::uint64_t>(bytes_[position_ / kByteBits]);
        value |= ((byte >> used) & ((1U << count) - 1)) << done;
        done += count;
        position_ += count;
    }
    return value;
}

}  // namespace memscope
