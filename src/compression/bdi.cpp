#include "memscope/bdi.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>

#include "codec_common.hpp"

namespace memscope {
namespace {

constexpr std::size_t kMaximumWords = kLineSize / 2;
constexpr unsigned kRepeatedValueBytes = 8;

struct DeltaFormat {
    BdiMode mode;
    unsigned word_bytes;
    unsigned delta_bytes;

    [[nodiscard]] constexpr std::size_t word_count() const { return kLineSize / word_bytes; }
};

// Ordered by total size, so the first format that fits is the smallest. Base 2 delta 1 and
// base 4 delta 2 tie at 308 bits; the one with the smaller payload goes first.
constexpr std::array<DeltaFormat, 6> kFormats{{
    {BdiMode::base8_delta1, 8, 1},
    {BdiMode::base4_delta1, 4, 1},
    {BdiMode::base8_delta2, 8, 2},
    {BdiMode::base2_delta1, 2, 1},
    {BdiMode::base4_delta2, 4, 2},
    {BdiMode::base8_delta4, 8, 4},
}};

using Words = std::array<std::uint64_t, kMaximumWords>;

Words load_words(Line line, const DeltaFormat& format) {
    Words words{};
    for (std::size_t index = 0; index < format.word_count(); ++index) {
        std::memcpy(&words.at(index), line.data() + index * format.word_bytes, format.word_bytes);
    }
    return words;
}

std::uint64_t truncate(std::uint64_t value, unsigned bytes) {
    return bytes == 8 ? value : value & ((std::uint64_t{1} << (bytes * 8)) - 1);
}

// Whether a word survives being cut to the delta width and sign-extended back.
bool fits_delta(std::uint64_t word, const DeltaFormat& format) {
    return truncate(sign_extend(word, format.delta_bytes * 8), format.word_bytes) == word;
}

struct DeltaEncoding {
    std::uint64_t base = 0;
    // Bit i is set if word i is relative to the base, clear if relative to zero.
    std::uint64_t mask = 0;
    Words deltas{};
};

std::optional<DeltaEncoding> try_format(Line line, const DeltaFormat& format) {
    const Words words = load_words(line, format);
    DeltaEncoding result;
    for (std::size_t index = 0; index < format.word_count(); ++index) {
        const std::uint64_t word = words.at(index);
        if (fits_delta(word, format)) {
            result.deltas.at(index) = word;
            continue;
        }
        if (result.mask == 0) {
            // As in the paper, the base is the first word that zero cannot serve.
            result.base = word;
        }
        const std::uint64_t delta = truncate(word - result.base, format.word_bytes);
        if (!fits_delta(delta, format)) {
            return std::nullopt;
        }
        result.mask |= std::uint64_t{1} << index;
        result.deltas.at(index) = delta;
    }
    return result;
}

// Writes the tag and mask, then lets write_payload add the rest, and records both sizes.
template <typename WritePayload>
BdiLine write_line(BdiMode mode, std::uint64_t mask, unsigned mask_bits,
                   const WritePayload& write_payload) {
    BdiLine line{mode, {}};
    BitWriter writer(line.encoded.bytes);
    writer.write(static_cast<std::uint64_t>(mode), kBdiTagBits);
    writer.write(mask, mask_bits);
    line.encoded.size.metadata_bits = writer.bit_count();
    write_payload(writer);
    line.encoded.size.payload_bits = writer.bit_count() - line.encoded.size.metadata_bits;
    return line;
}

const DeltaFormat& format_of(std::uint64_t tag) {
    const auto* const format =
        std::find_if(kFormats.begin(), kFormats.end(), [tag](const DeltaFormat& candidate) {
            return static_cast<std::uint64_t>(candidate.mode) == tag;
        });
    if (format == kFormats.end()) {
        throw std::invalid_argument("unknown BDI tag " + std::to_string(tag));
    }
    return *format;
}

}  // namespace

BdiLine bdi_encode(Line line) {
    std::uint64_t first = 0;
    std::memcpy(&first, line.data(), sizeof(first));
    // A line that equals itself shifted by one value repeats that value throughout.
    const bool repeated = std::equal(line.begin() + kRepeatedValueBytes, line.end(), line.begin());
    if (repeated && first == 0) {
        // The paper gives an all-zero line one byte of payload.
        return write_line(BdiMode::zeros, 0, 0, [](BitWriter& writer) { writer.write(0, 8); });
    }
    if (repeated) {
        return write_line(BdiMode::repeated_value, 0, 0,
                          [first](BitWriter& writer) { writer.write(first, 64); });
    }
    for (const DeltaFormat& format : kFormats) {
        if (const auto encoding = try_format(line, format)) {
            return write_line(
                format.mode, encoding->mask, static_cast<unsigned>(format.word_count()),
                [&](BitWriter& writer) {
                    writer.write(encoding->base, format.word_bytes * 8);
                    for (std::size_t index = 0; index < format.word_count(); ++index) {
                        writer.write(encoding->deltas.at(index), format.delta_bytes * 8);
                    }
                });
        }
    }
    return write_line(BdiMode::uncompressed, 0, 0,
                      [line](BitWriter& writer) { write_raw_line(writer, line); });
}

LineBuffer bdi_decode(std::span<const std::byte> encoded) {
    BitReader reader(encoded);
    LineBuffer line{};
    const std::uint64_t tag = reader.read(kBdiTagBits);
    if (tag == static_cast<std::uint64_t>(BdiMode::zeros)) {
        return line;
    }
    if (tag == static_cast<std::uint64_t>(BdiMode::repeated_value)) {
        const std::uint64_t value = reader.read(kRepeatedValueBytes * 8);
        for (std::size_t offset = 0; offset < kLineSize; offset += sizeof(value)) {
            std::memcpy(line.data() + offset, &value, sizeof(value));
        }
        return line;
    }
    if (tag == static_cast<std::uint64_t>(BdiMode::uncompressed)) {
        return read_raw_line(reader);
    }

    const DeltaFormat& format = format_of(tag);
    const std::uint64_t mask = reader.read(static_cast<unsigned>(format.word_count()));
    const std::uint64_t base = reader.read(format.word_bytes * 8);
    for (std::size_t index = 0; index < format.word_count(); ++index) {
        const std::uint64_t delta =
            sign_extend(reader.read(format.delta_bytes * 8), format.delta_bytes * 8);
        const bool uses_base = ((mask >> index) & 1) != 0;
        // Only the low word_bytes are copied, which wraps the sum at the word width.
        const std::uint64_t word = uses_base ? base + delta : delta;
        std::memcpy(line.data() + index * format.word_bytes, &word, format.word_bytes);
    }
    return line;
}

}  // namespace memscope
