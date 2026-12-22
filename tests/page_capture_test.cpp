#include "memscope/page_capture.hpp"

#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <cstdint>
#include <fstream>
#include <map>
#include <sstream>
#include <string>

#include "fixtures/known_memory.hpp"
#include "memscope/child_process.hpp"
#include "memscope/memory_mapping.hpp"
#include "memscope/pagemap.hpp"

namespace {

using namespace std::chrono_literals;
using memscope::PageClass;

std::size_t page_size() { return static_cast<std::size_t>(sysconf(_SC_PAGESIZE)); }

TEST(ParseMapping, ReadsFieldsAndNamesWithSpaces) {
    const auto mapping = memscope::parse_mapping(
        "7f00a000-7f00c000 r--s 00001000 fd:01 42    /tmp/my file (deleted)");
    ASSERT_TRUE(mapping.has_value());
    EXPECT_EQ(mapping->start, 0x7f00a000U);
    EXPECT_EQ(mapping->end, 0x7f00c000U);
    EXPECT_TRUE(mapping->readable);
    EXPECT_TRUE(mapping->shared);
    EXPECT_EQ(mapping->name, "/tmp/my file (deleted)");
}

TEST(ParseMapping, AcceptsUnnamedMappingAndHighestAddresses) {
    const auto mapping =
        memscope::parse_mapping("ffffffffff600000-ffffffffff601000 ---p 00000000 00:00 0 ");
    ASSERT_TRUE(mapping.has_value());
    EXPECT_EQ(mapping->start, 0xffffffffff600000U);
    EXPECT_FALSE(mapping->readable);
    EXPECT_FALSE(mapping->shared);
    EXPECT_EQ(mapping->name, "");
}

TEST(ParseMapping, RejectsMalformedLines) {
    for (const char* line : {"", "nonsense", "1000-2000", "1000-2000 rw 0 00:00 0",
                             "2000-1000 rw-p 0 00:00 0", "1000 2000 rw-p 0 00:00 0"}) {
        EXPECT_FALSE(memscope::parse_mapping(line).has_value()) << "'" << line << "'";
    }
}

class PageCapture : public testing::Test {
  protected:
    void SetUp() override { ASSERT_EQ(child_.wait(10s).outcome, memscope::WaitOutcome::stopped); }

    memscope::ChildProcess child_ = memscope::ChildProcess::launch({KNOWN_MEMORY_PATH});
};

TEST_F(PageCapture, FindsKnownPagesAndLeavesOutTheRest) {
    using namespace known_memory;
    std::map<std::uintptr_t, std::byte> second_byte;
    const auto summary =
        memscope::capture_pages(child_.pid(), [&](const memscope::CapturedPage& page) {
            if (page.address >= kBaseAddress &&
                page.address < kBaseAddress + kPageCount * page_size()) {
                EXPECT_EQ(page.page_class, PageClass::private_anonymous);
                second_byte[page.address] = page.contents[1];
            }
        });

    ASSERT_EQ(second_byte.size(), 3U);
    EXPECT_EQ(second_byte.at(address_of(kWrittenZeros, page_size())), std::byte{0});
    EXPECT_EQ(second_byte.at(address_of(kPattern, page_size())), pattern_byte(1, 0));
    EXPECT_TRUE(second_byte.contains(address_of(kThreadCounter, page_size())));

    const auto& anonymous = summary.of(PageClass::private_anonymous);
    if (summary.shared_zero_pages_identified) {
        EXPECT_GE(anonymous.shared_zero, 1U);
    }
    EXPECT_GE(anonymous.no_read_permission, 1U);
    EXPECT_GT(summary.of(PageClass::private_file_backed).captured, 0U);
}

TEST_F(PageCapture, IdentifiesExactlyThePageThatWasOnlyRead) {
    using namespace known_memory;
    const auto ranges =
        memscope::Pagemap(child_.pid())
            .shared_zero_pages({kBaseAddress, kBaseAddress + kPageCount * page_size()});
    if (!ranges) {
        GTEST_SKIP() << "this kernel cannot identify shared zero pages (needs Linux 6.7)";
    }
    ASSERT_EQ(ranges->size(), 1U);
    EXPECT_EQ(ranges->front().start, address_of(kReadButNeverWritten, page_size()));
    EXPECT_EQ(ranges->front().end, address_of(kNoAccess, page_size()));
}

// The resident size the kernel reports, leaving out the mappings that MemScope leaves out.
std::uint64_t kernel_resident_bytes(pid_t pid) {
    std::ifstream file("/proc/" + std::to_string(pid) + "/smaps");
    std::uint64_t kilobytes = 0;
    bool counted = false;
    std::string line;
    while (std::getline(file, line)) {
        if (const auto mapping = memscope::parse_mapping(line)) {
            counted = !memscope::is_kernel_supplied(*mapping);
        } else if (counted && line.starts_with("Rss:")) {
            kilobytes += std::stoull(line.substr(4));
        }
    }
    return kilobytes * 1024;
}

TEST_F(PageCapture, PageCountsMatchTheKernelsResidentSize) {
    std::uint64_t delivered = 0;
    const auto summary =
        memscope::capture_pages(child_.pid(), [&](const memscope::CapturedPage&) { ++delivered; });
    if (!summary.shared_zero_pages_identified) {
        GTEST_SKIP() << "shared zero pages are not in the resident size but cannot be removed here";
    }
    std::uint64_t captured = 0;
    std::uint64_t resident = 0;
    for (const auto& counts : summary.counts) {
        EXPECT_EQ(counts.partial_reads, 0U);
        EXPECT_TRUE(counts.failed_reads.empty());
        captured += counts.captured;
        resident += counts.captured + counts.no_read_permission;
    }
    EXPECT_EQ(captured, delivered);
    EXPECT_EQ(resident * page_size(), kernel_resident_bytes(child_.pid()));
}

}  // namespace
