#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace memscope {

// Packs values into bytes, least significant bit first.
class BitWriter {
  public:
    // The destination must start zeroed.
    explicit BitWriter(std::span<std::byte> destination) : bytes_(destination) {}

    // Appends the low width bits of value; width is at most 64. Throws std::out_of_range if full.
    void write(std::uint64_t value, unsigned width);

    [[nodiscard]] std::size_t bit_count() const { return position_; }

  private:
    std::span<std::byte> bytes_;
    std::size_t position_ = 0;
};

class BitReader {
  public:
    explicit BitReader(std::span<const std::byte> source) : bytes_(source) {}

    // Reads width bits; width is at most 64. Throws std::out_of_range past the end.
    std::uint64_t read(unsigned width);

  private:
    std::span<const std::byte> bytes_;
    std::size_t position_ = 0;
};

}  // namespace memscope
