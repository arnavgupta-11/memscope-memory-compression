#include "memscope/fpc.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using memscope::fpc_decode;
using memscope::fpc_encode;
using memscope::FpcPattern;
using memscope::LineBuffer;

using Words = std::array<std::uint32_t, 16>;

LineBuffer line_of(const Words& words) {
    LineBuffer line{};
    std::memcpy(line.data(), words.data(), line.size());
    return line;
}

bool within(std::int64_t value, std::int64_t limit) { return value >= -limit && value < limit; }

// Data bits for a nonzero word, stated separately from the encoder as ranges of numbers.
unsigned expected_data_bits(std::uint32_t word) {
    const auto value = static_cast<std::int32_t>(word);
    const auto low = static_cast<std::int16_t>(word % 65536);
    const auto high = static_cast<std::int16_t>(word / 65536);
    if (within(value, 8)) {
        return 4;
    }
    if (within(value, 128) || word % 256 * 16843009ULL == word) {
        return 8;
    }
    if (within(value, 32768) || low == 0 || (within(low, 128) && within(high, 128))) {
        return 16;
    }
    return 32;
}

std::uint64_t expected_total_bits(const Words& words) {
    std::uint64_t bits = 1;
    unsigned run = 0;
    for (const std::uint32_t word : words) {
        if (word != 0) {
            run = 0;
            bits += 3 + expected_data_bits(word);
        } else if (run++ % 8 == 0) {
            bits += 6;
        }
    }
    return std::min<std::uint64_t>(bits, 513);
}

// Checks everything that must hold for any line.
memscope::FpcLine check(const Words& words) {
    const LineBuffer line = line_of(words);
    const auto result = fpc_encode(line);
    EXPECT_EQ(result.encoded.size.total_bits(), expected_total_bits(words));
    EXPECT_EQ(result.compressed, result.encoded.size.total_bits() < 513);
    // Only the bytes the size accounts for are passed on, so nothing uncounted can be needed.
    const std::size_t used = (result.encoded.size.total_bits() + 7) / 8;
    EXPECT_EQ(fpc_decode(std::span(result.encoded.bytes).first(used)), line);
    return result;
}

// Places the word among zeros, so that the line is always compressed.
FpcPattern pattern_of(std::uint32_t word) {
    Words words{};
    words[5] = word;
    const auto result = check(words);
    for (std::size_t pattern = 1; pattern < memscope::kFpcPatternCount; ++pattern) {
        if (result.words_by_pattern.at(pattern) == 1) {
            return static_cast<FpcPattern>(pattern);
        }
    }
    return FpcPattern::zero_run;
}

TEST(Fpc, ChoosesPatternsUpToTheirLimitsAndNoFurther) {
    const auto word = [](std::int64_t value) { return static_cast<std::uint32_t>(value); };
    EXPECT_EQ(pattern_of(0), FpcPattern::zero_run);
    for (const std::int64_t value : {1, 7, -1, -8}) {
        EXPECT_EQ(pattern_of(word(value)), FpcPattern::signed_4_bit) << value;
    }
    for (const std::int64_t value : {8, 127, -9, -128}) {
        EXPECT_EQ(pattern_of(word(value)), FpcPattern::signed_byte) << value;
    }
    for (const std::int64_t value : {128, 32767, -129, -32768}) {
        EXPECT_EQ(pattern_of(word(value)), FpcPattern::signed_halfword) << value;
    }
    for (const std::uint32_t value : {0x00010000U, 0x7FFF0000U, 0x80000000U, 0xFFFF0000U}) {
        EXPECT_EQ(pattern_of(value), FpcPattern::zero_padded_halfword) << std::hex << value;
    }
    for (const std::uint32_t value : {0x007F007FU, 0xFF80FF80U, 0x0000FFFFU, 0xFFFF0001U}) {
        EXPECT_EQ(pattern_of(value), FpcPattern::two_signed_bytes) << std::hex << value;
    }
    for (const std::uint32_t value : {0x01010101U, 0x20202020U, 0x80808080U, 0xFEFEFEFEU}) {
        EXPECT_EQ(pattern_of(value), FpcPattern::repeated_byte) << std::hex << value;
    }
    for (const std::uint32_t value :
         {0x00008000U, 0x0000FF7FU, 0x0080007FU, 0x007F0080U, 0xFF7FFF80U, 0x20202021U}) {
        EXPECT_EQ(pattern_of(value), FpcPattern::uncompressed) << std::hex << value;
    }
}

TEST(Fpc, SplitsZeroRunsAfterEightWords) {
    for (std::size_t zeros = 0; zeros <= 16; ++zeros) {
        Words words{};
        std::fill(words.begin() + static_cast<std::ptrdiff_t>(zeros), words.end(), 1U);
        const std::uint64_t runs = (zeros + 7) / 8;
        EXPECT_EQ(check(words).encoded.size.total_bits(), 1 + runs * 6 + (16 - zeros) * 7);
    }
}

TEST(Fpc, ProducesTheDocumentedBits) {
    const Words words{0,    0,          0, 5, 0xFFFFFF9C, 0x12340000, 0x0012FFF0, 0x7A7A7A7A,
                      1000, 0xDEADBEEF, 0, 0, 0,          0,          0,          0};
    const auto result = check(words);
    // Worked out by hand from the paper's table. Each field is written lowest bit first.
    const std::string expected =
        "1"  // compressed
        "000"
        "010"  // run of 3
        "100"
        "010"
        "001"
        "101"
        "011"
        "110"
        "111"  // prefixes 1, 2, 4, 5, 6, 3, 7
        "000"
        "101"               // run of 6
        "1010"              // 5
        "00111001"          // 0x9C
        "0010110001001000"  // 0x1234
        "00001111"
        "01001000"                           // low byte 0xF0, high byte 0x12
        "01011110"                           // 0x7A
        "0001011111000000"                   // 0x03E8
        "11110111011111011011010101111011";  // 0xDEADBEEF
    ASSERT_EQ(result.encoded.size.total_bits(), expected.size());
    EXPECT_EQ(result.encoded.size.metadata_bits, 1U + 9 * 3);
    std::string actual;
    for (std::size_t bit = 0; bit < expected.size(); ++bit) {
        const auto byte = std::to_integer<unsigned>(result.encoded.bytes.at(bit / 8));
        actual += (byte >> (bit % 8) & 1) != 0 ? '1' : '0';
    }
    EXPECT_EQ(actual, expected);
}

TEST(Fpc, StoresLineRawUnlessEncodingMakesItSmaller) {
    Words words{};
    words.fill(0xDEADBEEF);
    EXPECT_FALSE(check(words).compressed);
    // Fourteen raw words and two bytes: 1 + 14 * 35 + 2 * 11 = 513 bits, the same as raw.
    words[0] = 100;
    words[1] = 100;
    EXPECT_EQ(expected_total_bits(words), 513U);
    EXPECT_FALSE(check(words).compressed);
    // One 4-bit value instead of a byte saves four bits.
    words[0] = 1;
    EXPECT_TRUE(check(words).compressed);
    EXPECT_EQ(check(words).encoded.size.total_bits(), 509U);
}

TEST(Fpc, RoundTripsRandomLinesAtTheSmallestSize) {
    constexpr int kLines = 120000;
    std::mt19937 engine(1500);
    const auto random = [&engine] { return static_cast<std::uint32_t>(engine()); };
    const auto next_word = [&]() -> std::uint32_t {
        const std::uint32_t value = random();
        const auto small = [&](unsigned bits) {
            // Slightly wider than the pattern, so that near misses are common.
            return static_cast<std::uint32_t>(static_cast<std::int32_t>(value) >> (31 - bits));
        };
        switch (random() % 9) {
            case 0:
            case 1:
                return 0;
            case 2:
                return small(4);
            case 3:
                return small(8);
            case 4:
                return small(16);
            case 5:
                return value << 16;
            case 6:
                return (value & 0x01FF01FF) ^ ((value >> 9 & 1) * 0xFF00) ^
                       ((value >> 25 & 1) * 0xFF000000);
            case 7:
                return (value & 0xFF) * 0x01010101U;
            default:
                return value;
        }
    };
    std::array<std::uint64_t, memscope::kFpcPatternCount> seen{};
    int raw = 0;
    for (int count = 0; count < kLines; ++count) {
        Words words{};
        // Some lines are mostly incompressible, to reach the raw fallback.
        const bool mostly_random = count % 4 == 0;
        std::ranges::generate(words, [&]() -> std::uint32_t {
            return mostly_random && random() % 8 != 0 ? random() : next_word();
        });
        const auto result = check(words);
        raw += result.compressed ? 0 : 1;
        for (std::size_t pattern = 0; pattern < seen.size(); ++pattern) {
            seen.at(pattern) += result.words_by_pattern.at(pattern);
        }
        if (HasFailure()) {
            FAIL() << "stopped at the first bad line";
        }
    }
    for (std::size_t pattern = 0; pattern < seen.size(); ++pattern) {
        EXPECT_GT(seen.at(pattern), 10000U) << "pattern " << pattern;
    }
    EXPECT_GT(raw, 1000);
}

TEST(Fpc, RejectsOverlongRunsAndTruncatedInput) {
    // Flag, a run of 8, a run of 7, then a run of 2 where only one word is left.
    const std::vector<std::byte> overlong{std::byte{0x71}, std::byte{0x18}, std::byte{0x01},
                                          std::byte{0}};
    EXPECT_THROW(fpc_decode(overlong), std::invalid_argument);
    EXPECT_THROW(fpc_decode({}), std::out_of_range);
    Words words{};
    words.fill(0x12345678);
    const auto result = fpc_encode(line_of(words));
    EXPECT_THROW(fpc_decode(std::span(result.encoded.bytes).first(64)), std::out_of_range);
}

}  // namespace
