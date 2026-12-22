#include "memscope/bdi.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <random>
#include <stdexcept>
#include <vector>

namespace {

using memscope::bdi_decode;
using memscope::bdi_encode;
using memscope::BdiMode;
using memscope::kLineSize;
using memscope::LineBuffer;

struct Format {
    BdiMode mode;
    unsigned word_bytes;
    unsigned delta_bytes;
};

const std::vector<Format> kFormats{{BdiMode::base8_delta1, 8, 1}, {BdiMode::base8_delta2, 8, 2},
                                   {BdiMode::base8_delta4, 8, 4}, {BdiMode::base4_delta1, 4, 1},
                                   {BdiMode::base4_delta2, 4, 2}, {BdiMode::base2_delta1, 2, 1}};

// Payload bytes from Table 2 of the paper for 64-byte lines.
const std::map<BdiMode, unsigned> kPaperBytes{
    {BdiMode::zeros, 1},         {BdiMode::repeated_value, 8}, {BdiMode::base8_delta1, 16},
    {BdiMode::base8_delta2, 24}, {BdiMode::base8_delta4, 40},  {BdiMode::base4_delta1, 20},
    {BdiMode::base4_delta2, 36}, {BdiMode::base2_delta1, 34},  {BdiMode::uncompressed, 64}};

const std::map<BdiMode, unsigned> kMaskBits{
    {BdiMode::zeros, 0},         {BdiMode::repeated_value, 0}, {BdiMode::base8_delta1, 8},
    {BdiMode::base8_delta2, 8},  {BdiMode::base8_delta4, 8},   {BdiMode::base4_delta1, 16},
    {BdiMode::base4_delta2, 16}, {BdiMode::base2_delta1, 32},  {BdiMode::uncompressed, 0}};

std::uint64_t cut(std::uint64_t value, unsigned bytes) {
    return bytes == 8 ? value : value % (std::uint64_t{1} << (bytes * 8));
}

LineBuffer line_of(const std::vector<std::uint64_t>& words, unsigned word_bytes) {
    LineBuffer line{};
    for (std::size_t index = 0; index < kLineSize / word_bytes; ++index) {
        std::memcpy(line.data() + index * word_bytes, &words.at(index), word_bytes);
    }
    return line;
}

std::vector<std::uint64_t> words_of(const LineBuffer& line, unsigned word_bytes) {
    std::vector<std::uint64_t> words(kLineSize / word_bytes);
    for (std::size_t index = 0; index < words.size(); ++index) {
        std::memcpy(&words[index], line.data() + index * word_bytes, word_bytes);
    }
    return words;
}

std::uint64_t total_bits(BdiMode mode) {
    return kPaperBytes.at(mode) * std::uint64_t{8} + 4 + kMaskBits.at(mode);
}

// A separate statement of the rules, by range comparison instead of sign extension.
bool applies(const Format& format, const LineBuffer& line) {
    const std::uint64_t half = std::uint64_t{1} << (format.delta_bytes * 8 - 1);
    const auto fits = [&](std::uint64_t difference) {
        return cut(difference + half, format.word_bytes) < 2 * half;
    };
    const auto words = words_of(line, format.word_bytes);
    const auto base = std::ranges::find_if_not(words, fits);
    return std::ranges::all_of(
        words, [&](std::uint64_t word) { return fits(word) || fits(word - *base); });
}

std::uint64_t smallest_total_bits(const LineBuffer& line) {
    const auto words = words_of(line, 8);
    if (std::ranges::all_of(words, [&](std::uint64_t word) { return word == words[0]; })) {
        return total_bits(words[0] == 0 ? BdiMode::zeros : BdiMode::repeated_value);
    }
    std::uint64_t smallest = total_bits(BdiMode::uncompressed);
    for (const Format& format : kFormats) {
        if (applies(format, line)) {
            smallest = std::min(smallest, total_bits(format.mode));
        }
    }
    return smallest;
}

// Checks everything that must hold for any line, and returns the mode chosen.
BdiMode check(const LineBuffer& line) {
    const auto result = bdi_encode(line);
    EXPECT_EQ(result.encoded.size.payload_bits, kPaperBytes.at(result.mode) * 8);
    EXPECT_EQ(result.encoded.size.metadata_bits, 4 + kMaskBits.at(result.mode));
    EXPECT_EQ(result.encoded.size.total_bits(), smallest_total_bits(line));
    // Only the bytes the size accounts for are passed on, so nothing uncounted can be needed.
    const std::size_t used = (result.encoded.size.total_bits() + 7) / 8;
    EXPECT_EQ(bdi_decode(std::span(result.encoded.bytes).first(used)), line);
    return result.mode;
}

TEST(Bdi, EncodesZeroRepeatedAndIncompressibleLines) {
    EXPECT_EQ(check(LineBuffer{}), BdiMode::zeros);
    EXPECT_EQ(check(line_of(std::vector<std::uint64_t>(8, 0x0123456789ABCDEF), 8)),
              BdiMode::repeated_value);
    LineBuffer mixed{};
    std::mt19937 random(1);
    std::ranges::generate(mixed, [&] { return static_cast<std::byte>(random()); });
    EXPECT_EQ(check(mixed), BdiMode::uncompressed);
}

TEST(Bdi, ProducesTheDocumentedBits) {
    // Pointers 0x18 apart, with a small integer in word 1 that uses the zero base.
    const std::uint64_t base = 0x0000FFFF12345600;
    const auto line = line_of(
        {base, 5, base + 0x18, base + 0x30, base + 0x48, base + 0x60, base + 0x78, base - 0x80}, 8);
    ASSERT_EQ(check(line), BdiMode::base8_delta1);
    // Worked out by hand: tag 2, mask 0xFD, base, deltas; each shifted by the 4-bit tag.
    const std::vector<unsigned> expected{0xD2, 0x0F, 0x60, 0x45, 0x23, 0xF1, 0xFF, 0x0F, 0x00,
                                         0x00, 0x50, 0x80, 0x01, 0x83, 0x04, 0x86, 0x07, 0x08};
    const auto result = bdi_encode(line);
    for (std::size_t index = 0; index < expected.size(); ++index) {
        EXPECT_EQ(std::to_integer<unsigned>(result.encoded.bytes.at(index)), expected[index])
            << "byte " << index;
    }
}

TEST(Bdi, AcceptsDeltasUpToEachLimitAndNoFurther) {
    for (const Format& format : kFormats) {
        const std::uint64_t half = std::uint64_t{1} << (format.delta_bytes * 8 - 1);
        // One base in mid-range, and one where adding a delta wraps around the word.
        for (const std::uint64_t base :
             {std::uint64_t{0x5A5A5A5A5A5A5A5A}, std::uint64_t{0} - 3 * half}) {
            const auto line_with = [&](std::uint64_t delta) {
                std::vector<std::uint64_t> words(kLineSize / format.word_bytes, base);
                words.back() = base + delta;
                return line_of(words, format.word_bytes);
            };
            const std::uint64_t negative_limit = std::uint64_t{0} - half;
            EXPECT_TRUE(applies(format, line_with(half - 1)));
            EXPECT_TRUE(applies(format, line_with(negative_limit)));
            check(line_with(half - 1));
            check(line_with(negative_limit));
            check(line_with(half));
            check(line_with(negative_limit - 1));
        }
        // The same limits for words that use the zero base.
        std::vector<std::uint64_t> small(kLineSize / format.word_bytes, half - 1);
        small[0] = std::uint64_t{0} - half;
        EXPECT_TRUE(applies(format, line_of(small, format.word_bytes)));
        check(line_of(small, format.word_bytes));
    }
}

// Lines built to land near each mode, so that random testing reaches all of them.
TEST(Bdi, RoundTripsRandomLinesAtTheSmallestSize) {
    constexpr int kLinesPerFormat = 20000;
    std::mt19937_64 random(20121);
    std::map<BdiMode, int> seen;
    for (const Format& format : kFormats) {
        const std::uint64_t span = std::uint64_t{1} << (format.delta_bytes * 8);
        for (int count = 0; count < kLinesPerFormat; ++count) {
            const std::uint64_t base = random();
            std::vector<std::uint64_t> words(kLineSize / format.word_bytes);
            for (std::uint64_t& word : words) {
                const std::uint64_t small = random() % span - span / 2;
                word = random() % 4 == 0 ? small : base + small / 2;
            }
            if (random() % 4 == 0) {
                words[random() % words.size()] = random();
            }
            ++seen[check(line_of(words, format.word_bytes))];
            if (HasFailure()) {
                FAIL() << "stopped at the first bad line";
            }
        }
    }
    for (const Format& format : kFormats) {
        EXPECT_GT(seen[format.mode], 100) << "tag " << static_cast<int>(format.mode);
    }
    EXPECT_GT(seen[BdiMode::uncompressed], 100);
}

TEST(Bdi, RejectsUnknownTagsAndTruncatedInput) {
    for (unsigned tag = 8; tag < 15; ++tag) {
        std::vector<std::byte> encoded(72);
        encoded[0] = static_cast<std::byte>(tag);
        EXPECT_THROW(bdi_decode(encoded), std::invalid_argument) << "tag " << tag;
    }
    EXPECT_THROW(bdi_decode({}), std::out_of_range);
    const auto result = bdi_encode(line_of({1, 1000, 1, 1, 1, 1, 1, 1}, 8));
    EXPECT_THROW(bdi_decode(std::span(result.encoded.bytes).first(10)), std::out_of_range);
}

}  // namespace
