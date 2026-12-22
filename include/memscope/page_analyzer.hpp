#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>

#include "memscope/bdi.hpp"
#include "memscope/encoded_size.hpp"
#include "memscope/fpc.hpp"
#include "memscope/page_capture.hpp"

namespace memscope {

// Compression ratios of single pages. Percentiles use the nearest-rank method.
struct PageRatios {
    double minimum;
    double median;
    double percentile95;
};

struct SchemeTotals {
    EncodedSize encoded;
    // How many pages encoded to each size in bits.
    std::map<std::uint64_t, std::uint64_t> pages_by_encoded_bits;
    std::chrono::nanoseconds encoding_time{};

    void add_page(const EncodedSize& size);
    // Returns nothing if no page was added.
    [[nodiscard]] std::optional<PageRatios> page_ratios(std::uint64_t page_size) const;
};

struct ZeroPageTotals : SchemeTotals {
    std::uint64_t zero_pages = 0;
};

struct LineSchemeTotals : SchemeTotals {
    // Size if each line's data fills whole 8-byte segments, plus its tag.
    std::uint64_t segmented_bits = 0;
};

struct BdiTotals : LineSchemeTotals {
    std::map<BdiMode, std::uint64_t> lines_by_mode;
};

struct FpcTotals : LineSchemeTotals {
    std::uint64_t compressed_lines = 0;
    std::uint64_t raw_lines = 0;
    // Indexed by FpcPattern. Covers the words of compressed lines only.
    std::array<std::uint64_t, kFpcPatternCount> words_by_pattern{};
};

struct ClassTotals {
    ZeroPageTotals zero_page;
    BdiTotals bdi;
    FpcTotals fpc;
};

// Runs every scheme over captured pages and adds up the results per page class.
class PageAnalyzer {
  public:
    explicit PageAnalyzer(std::uint64_t zero_marker_bytes)
        : zero_marker_bytes_(zero_marker_bytes) {}

    // Also decodes every line and throws std::logic_error if one differs from the original.
    void add(const CapturedPage& page);

    [[nodiscard]] const std::array<ClassTotals, kPageClassCount>& totals() const { return totals_; }

  private:
    std::uint64_t zero_marker_bytes_;
    std::array<ClassTotals, kPageClassCount> totals_;
};

}  // namespace memscope
