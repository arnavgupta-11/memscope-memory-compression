#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

#include "memscope/encoded_size.hpp"

namespace memscope {

bool is_zero_page(std::span<const std::byte> page);

// Size of a page under zero-page detection. A zero page costs only its marker. Any other page is
// stored raw with one extra bit that says so.
EncodedSize zero_page_encoded_size(std::span<const std::byte> page, std::uint64_t marker_bytes);

}  // namespace memscope
