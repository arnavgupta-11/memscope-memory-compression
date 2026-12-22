#include <gtest/gtest.h>

#include <cstddef>
#include <vector>

#include "memscope/zero_page.hpp"

namespace {

constexpr std::size_t kPageSize = 4096;

TEST(ZeroPage, ZeroPageCostsOnlyItsMarker) {
    const std::vector<std::byte> page(kPageSize);
    const auto size = memscope::zero_page_encoded_size(page, 8);
    EXPECT_EQ(size.payload_bits, 0U);
    EXPECT_EQ(size.metadata_bits, 64U);
}

TEST(ZeroPage, OneNonZeroByteAnywhereMeansTheWholePageIsStored) {
    for (std::size_t position = 0; position < kPageSize; ++position) {
        std::vector<std::byte> page(kPageSize);
        page[position] = std::byte{1};
        const auto size = memscope::zero_page_encoded_size(page, 8);
        ASSERT_EQ(size.payload_bits, kPageSize * 8) << "position " << position;
        ASSERT_EQ(size.metadata_bits, 1U);
    }
}

}  // namespace
