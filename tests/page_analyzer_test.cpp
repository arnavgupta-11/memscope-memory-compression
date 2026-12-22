#include "memscope/page_analyzer.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <vector>

namespace {

using memscope::PageClass;

constexpr std::size_t kPageSize = 4096;
constexpr std::uint64_t kLines = kPageSize / 64;

TEST(PageAnalyzer, AddsUpLinesAndKeepsClassesApart) {
    memscope::PageAnalyzer analyzer(8);
    const std::vector<std::byte> zeros(kPageSize);
    std::vector<std::byte> one_raw_line(kPageSize);
    for (std::size_t offset = 0; offset < 64; ++offset) {
        one_raw_line[offset] = static_cast<std::byte>(offset * offset * 37 + offset * 101);
    }
    analyzer.add({0, PageClass::private_anonymous, zeros});
    analyzer.add({kPageSize, PageClass::private_anonymous, one_raw_line});

    const auto& bdi = analyzer.totals().at(0).bdi;
    EXPECT_EQ(bdi.lines_by_mode.at(memscope::BdiMode::zeros), 2 * kLines - 1);
    EXPECT_EQ(bdi.lines_by_mode.at(memscope::BdiMode::uncompressed), 1U);
    EXPECT_EQ(bdi.encoded.total_bits(), (2 * kLines - 1) * 12 + 516);
    // One 64-bit segment for a zero line, eight for a raw line, and a 4-bit tag for each.
    EXPECT_EQ(bdi.segmented_bits, (2 * kLines - 1) * (64 + 4) + 512 + 4);

    const auto& fpc = analyzer.totals().at(0).fpc;
    EXPECT_EQ(fpc.compressed_lines, 2 * kLines - 1);
    EXPECT_EQ(fpc.raw_lines, 1U);
    EXPECT_EQ(fpc.words_by_pattern.at(0), (2 * kLines - 1) * 16);
    // A zero line is two runs of eight: 12 bits and a flag.
    EXPECT_EQ(fpc.encoded.total_bits(), (2 * kLines - 1) * 13 + 513);
    EXPECT_EQ(fpc.segmented_bits, (2 * kLines - 1) * (64 + 1) + 512 + 1);

    EXPECT_EQ(analyzer.totals().at(0).zero_page.zero_pages, 1U);
    EXPECT_EQ(analyzer.totals().at(1).bdi.encoded.total_bits(), 0U);
}

TEST(SchemeTotals, ReportsPageRatiosByNearestRank) {
    memscope::SchemeTotals totals;
    EXPECT_FALSE(totals.page_ratios(kPageSize).has_value());
    // 100 pages whose ratios are 1, 2, ... 100.
    for (std::uint64_t ratio = 1; ratio <= 100; ++ratio) {
        totals.add_page({1'000'000'000'000 / ratio, 0});
    }
    const auto ratios = totals.page_ratios(1'000'000'000'000 / 8);
    ASSERT_TRUE(ratios.has_value());
    EXPECT_NEAR(ratios->minimum, 1, 1e-6);
    EXPECT_NEAR(ratios->median, 50, 1e-6);
    EXPECT_NEAR(ratios->percentile95, 95, 1e-6);
}

}  // namespace
