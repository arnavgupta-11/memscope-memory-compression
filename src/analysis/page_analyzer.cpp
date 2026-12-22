#include "memscope/page_analyzer.hpp"

#include <algorithm>
#include <stdexcept>
#include <vector>

#include "memscope/zero_page.hpp"

namespace memscope {
namespace {

using Clock = std::chrono::steady_clock;

constexpr std::uint64_t kSegmentBits = 64;

std::uint64_t segmented_bits(const EncodedSize& size, unsigned tag_bits) {
    const std::uint64_t data_bits = size.total_bits() - tag_bits;
    return (data_bits + kSegmentBits - 1) / kSegmentBits * kSegmentBits + tag_bits;
}

Line line_at(std::span<const std::byte> page, std::size_t index) {
    return page.subspan(index * kLineSize).first<kLineSize>();
}

void add_zero_page(std::span<const std::byte> page, std::uint64_t marker_bytes,
                   ZeroPageTotals& totals) {
    const auto started = Clock::now();
    const EncodedSize size = zero_page_encoded_size(page, marker_bytes);
    totals.encoding_time += Clock::now() - started;
    totals.add_page(size);
    totals.zero_pages += size.payload_bits == 0 ? 1 : 0;
}

// Encodes every line of a page, checks that each decodes to the original, and adds the sizes.
// record_line receives each encoded line, to collect the scheme's own statistics.
template <typename Encode, typename Decode, typename RecordLine>
void add_lines(std::span<const std::byte> page, unsigned tag_bits, LineSchemeTotals& totals,
               const Encode& encode, const Decode& decode, const RecordLine& record_line) {
    std::vector<decltype(encode(line_at(page, 0)))> lines;
    lines.reserve(page.size() / kLineSize);
    const auto started = Clock::now();
    for (std::size_t index = 0; index < page.size() / kLineSize; ++index) {
        lines.push_back(encode(line_at(page, index)));
    }
    totals.encoding_time += Clock::now() - started;

    EncodedSize page_size;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        const EncodedLine& encoded = lines[index].encoded;
        if (!std::ranges::equal(decode(encoded.bytes), line_at(page, index))) {
            throw std::logic_error(
                "a line changed when it was encoded and decoded; this is a bug in MemScope");
        }
        page_size += encoded.size;
        totals.segmented_bits += segmented_bits(encoded.size, tag_bits);
        record_line(lines[index]);
    }
    totals.add_page(page_size);
}

void add_bdi(std::span<const std::byte> page, BdiTotals& totals) {
    add_lines(page, kBdiTagBits, totals, bdi_encode, bdi_decode,
              [&totals](const BdiLine& line) { ++totals.lines_by_mode[line.mode]; });
}

void add_fpc(std::span<const std::byte> page, FpcTotals& totals) {
    add_lines(page, kFpcFlagBits, totals, fpc_encode, fpc_decode, [&totals](const FpcLine& line) {
        ++(line.compressed ? totals.compressed_lines : totals.raw_lines);
        for (std::size_t pattern = 0; pattern < kFpcPatternCount; ++pattern) {
            totals.words_by_pattern.at(pattern) += line.words_by_pattern.at(pattern);
        }
    });
}

}  // namespace

void SchemeTotals::add_page(const EncodedSize& size) {
    encoded += size;
    ++pages_by_encoded_bits[size.total_bits()];
}

std::optional<PageRatios> SchemeTotals::page_ratios(std::uint64_t page_size) const {
    std::uint64_t page_count = 0;
    for (const auto& [bits, count] : pages_by_encoded_bits) {
        page_count += count;
    }
    if (page_count == 0) {
        return std::nullopt;
    }
    const auto ratio_at_percentile = [&](std::uint64_t percent) {
        const std::uint64_t rank = std::max<std::uint64_t>(1, (page_count * percent + 99) / 100);
        std::uint64_t seen = 0;
        // The largest encoded size is the smallest ratio, so walk the sizes downwards.
        auto entry = pages_by_encoded_bits.rbegin();
        while (seen + entry->second < rank) {
            seen += entry->second;
            ++entry;
        }
        return static_cast<double>(page_size) * 8 / static_cast<double>(entry->first);
    };
    return PageRatios{ratio_at_percentile(0), ratio_at_percentile(50), ratio_at_percentile(95)};
}

void PageAnalyzer::add(const CapturedPage& page) {
    ClassTotals& totals = totals_.at(static_cast<std::size_t>(page.page_class));
    add_zero_page(page.contents, zero_marker_bytes_, totals.zero_page);
    add_bdi(page.contents, totals.bdi);
    add_fpc(page.contents, totals.fpc);
}

}  // namespace memscope
