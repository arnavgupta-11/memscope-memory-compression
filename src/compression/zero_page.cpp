#include "memscope/zero_page.hpp"

#include <algorithm>

namespace memscope {

bool is_zero_page(std::span<const std::byte> page) {
    return std::all_of(page.begin(), page.end(),
                       [](std::byte value) { return value == std::byte{0}; });
}

EncodedSize zero_page_encoded_size(std::span<const std::byte> page, std::uint64_t marker_bytes) {
    if (is_zero_page(page)) {
        return {0, marker_bytes * 8};
    }
    return {page.size() * 8, 1};
}

}  // namespace memscope
