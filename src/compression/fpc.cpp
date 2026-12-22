#include "memscope/fpc.hpp"

#include <algorithm>
#include <cstring>
#include <stdexcept>

#include "codec_common.hpp"

namespace memscope {
namespace {

constexpr std::size_t kWordCount = kLineSize / sizeof(std::uint32_t);
constexpr unsigned kPrefixBits = 3;
constexpr unsigned kRunLengthBits = 3;
constexpr std::size_t kLongestRun = 8;
constexpr std::uint32_t kRepeatByte = 0x01010101;

using Words = std::array<std::uint32_t, kWordCount>;

// One prefix and what follows it. A zero run covers several words and has no data.
struct Token {
    FpcPattern pattern;
    std::uint32_t data;
    std::size_t run_length;
};

// Not used for zero runs, whose length is stored with the prefix.
unsigned data_bits(FpcPattern pattern) {
    switch (pattern) {
        case FpcPattern::zero_run:
            return 0;
        case FpcPattern::signed_4_bit:
            return 4;
        case FpcPattern::signed_byte:
        case FpcPattern::repeated_byte:
            return 8;
        case FpcPattern::signed_halfword:
        case FpcPattern::zero_padded_halfword:
        case FpcPattern::two_signed_bytes:
            return 16;
        case FpcPattern::uncompressed:
            return 32;
    }
    throw std::invalid_argument("unknown FPC pattern");
}

std::uint32_t extend_word(std::uint32_t value, unsigned from_bits) {
    return static_cast<std::uint32_t>(sign_extend(value, from_bits));
}

std::uint32_t extend_halfword(std::uint32_t byte) { return extend_word(byte, 8) & 0xFFFF; }

std::uint32_t expand(FpcPattern pattern, std::uint32_t data) {
    switch (pattern) {
        case FpcPattern::zero_run:
            return 0;
        case FpcPattern::signed_4_bit:
        case FpcPattern::signed_byte:
        case FpcPattern::signed_halfword:
            return extend_word(data, data_bits(pattern));
        case FpcPattern::zero_padded_halfword:
            return data << 16;
        case FpcPattern::two_signed_bytes:
            return extend_halfword(data >> 8) << 16 | extend_halfword(data & 0xFF);
        case FpcPattern::repeated_byte:
            return data * kRepeatByte;
        case FpcPattern::uncompressed:
            return data;
    }
    throw std::invalid_argument("unknown FPC pattern");
}

// The data a pattern would store for this word, whether or not the pattern suits the word.
std::uint32_t extract(FpcPattern pattern, std::uint32_t word) {
    switch (pattern) {
        case FpcPattern::zero_padded_halfword:
            return word >> 16;
        case FpcPattern::two_signed_bytes:
            return (word >> 16 & 0xFF) << 8 | (word & 0xFF);
        default:
            return static_cast<std::uint32_t>(word &
                                              ((std::uint64_t{1} << data_bits(pattern)) - 1));
    }
}

Token encode_nonzero_word(std::uint32_t word) {
    // Smallest first, so the first pattern that restores the word is the best one.
    constexpr std::array kPatterns{
        FpcPattern::signed_4_bit,    FpcPattern::signed_byte,          FpcPattern::repeated_byte,
        FpcPattern::signed_halfword, FpcPattern::zero_padded_halfword, FpcPattern::two_signed_bytes,
    };
    for (const FpcPattern pattern : kPatterns) {
        const std::uint32_t data = extract(pattern, word);
        if (expand(pattern, data) == word) {
            return {pattern, data, 1};
        }
    }
    return {FpcPattern::uncompressed, word, 1};
}

struct Tokens {
    std::array<Token, kWordCount> items{};
    std::size_t count = 0;

    [[nodiscard]] std::span<const Token> used() const { return std::span(items).first(count); }
};

Tokens tokenize(const Words& words) {
    Tokens tokens;
    std::size_t index = 0;
    while (index < kWordCount) {
        Token token{};
        if (words.at(index) == 0) {
            const std::size_t limit = std::min(index + kLongestRun, kWordCount);
            std::size_t end = index;
            while (end < limit && words.at(end) == 0) {
                ++end;
            }
            token = {FpcPattern::zero_run, 0, end - index};
        } else {
            token = encode_nonzero_word(words.at(index));
        }
        tokens.items.at(tokens.count++) = token;
        index += token.run_length;
    }
    return tokens;
}

EncodedSize size_of(const Tokens& tokens) {
    EncodedSize size{0, kFpcFlagBits};
    for (const Token& token : tokens.used()) {
        size.metadata_bits += kPrefixBits;
        // The paper's table lists the run length as the zero run's data.
        size.payload_bits +=
            token.pattern == FpcPattern::zero_run ? kRunLengthBits : data_bits(token.pattern);
    }
    return size;
}

FpcLine encode_raw(Line line) {
    FpcLine result{};
    BitWriter writer(result.encoded.bytes);
    writer.write(0, kFpcFlagBits);
    write_raw_line(writer, line);
    result.encoded.size = {kLineSize * 8, kFpcFlagBits};
    return result;
}

}  // namespace

FpcLine fpc_encode(Line line) {
    Words words{};
    std::memcpy(words.data(), line.data(), line.size());
    const Tokens tokens = tokenize(words);
    const EncodedSize size = size_of(tokens);
    if (size.total_bits() >= kLineSize * 8 + kFpcFlagBits) {
        return encode_raw(line);
    }

    FpcLine result{};
    result.compressed = true;
    result.encoded.size = size;
    BitWriter writer(result.encoded.bytes);
    writer.write(1, kFpcFlagBits);
    for (const Token& token : tokens.used()) {
        writer.write(static_cast<std::uint64_t>(token.pattern), kPrefixBits);
        if (token.pattern == FpcPattern::zero_run) {
            writer.write(token.run_length - 1, kRunLengthBits);
        }
        auto& count = result.words_by_pattern.at(static_cast<std::size_t>(token.pattern));
        count = static_cast<std::uint8_t>(count + token.run_length);
    }
    for (const Token& token : tokens.used()) {
        writer.write(token.data, data_bits(token.pattern));
    }
    if (writer.bit_count() != size.total_bits()) {
        throw std::logic_error("FPC wrote a different size than it reported");
    }
    return result;
}

LineBuffer fpc_decode(std::span<const std::byte> encoded) {
    BitReader reader(encoded);
    if (reader.read(kFpcFlagBits) == 0) {
        return read_raw_line(reader);
    }

    std::array<FpcPattern, kWordCount> patterns{};
    std::size_t index = 0;
    while (index < kWordCount) {
        const auto pattern = static_cast<FpcPattern>(reader.read(kPrefixBits));
        const std::size_t length =
            pattern == FpcPattern::zero_run ? reader.read(kRunLengthBits) + 1 : 1;
        if (length > kWordCount - index) {
            throw std::invalid_argument("FPC zero run passes the end of the line");
        }
        std::fill_n(patterns.begin() + static_cast<std::ptrdiff_t>(index), length, pattern);
        index += length;
    }

    Words words{};
    std::ranges::transform(patterns, words.begin(), [&reader](FpcPattern pattern) {
        return expand(pattern, static_cast<std::uint32_t>(reader.read(data_bits(pattern))));
    });
    LineBuffer line{};
    std::memcpy(line.data(), words.data(), line.size());
    return line;
}

}  // namespace memscope
