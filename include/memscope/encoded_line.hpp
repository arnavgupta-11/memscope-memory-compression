#pragma once

#include <array>
#include <cstddef>
#include <span>

#include "memscope/encoded_size.hpp"

namespace memscope {

constexpr std::size_t kLineSize = 64;
using Line = std::span<const std::byte, kLineSize>;
using LineBuffer = std::array<std::byte, kLineSize>;

// The bits an encoder produced for one line. Its size is counted from what was written.
struct EncodedLine {
    // Room for a raw line plus the largest tag of any scheme.
    std::array<std::byte, kLineSize + 8> bytes{};
    EncodedSize size;
};

}  // namespace memscope
