#pragma once

#include <sys/types.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <span>

namespace memscope {

// What a page holds. Decided per page, because writing to a private file mapping gives the
// process its own anonymous copy of just that page.
enum class PageClass { private_anonymous, private_file_backed, shared };
constexpr std::size_t kPageClassCount = 3;

struct CapturedPage {
    std::uintptr_t address;
    PageClass page_class;
    // Valid only during the callback that receives it.
    std::span<const std::byte> contents;
};

// Every present page is counted in exactly one of the first five fields.
struct PageCounts {
    std::uint64_t captured = 0;
    // Read but never written, so backed by Linux's single shared page of zeros.
    std::uint64_t shared_zero = 0;
    // The mapping does not allow reading.
    std::uint64_t no_read_permission = 0;
    std::uint64_t partial_reads = 0;
    // Failed reads by errno value.
    std::map<int, std::uint64_t> failed_reads;
    std::uint64_t swapped = 0;
};

struct CaptureSummary {
    std::array<PageCounts, kPageClassCount> counts;
    // False on kernels that cannot identify shared zero pages; they are then in captured.
    bool shared_zero_pages_identified = true;

    [[nodiscard]] const PageCounts& of(PageClass page_class) const {
        return counts.at(static_cast<std::size_t>(page_class));
    }
};

// Copies each present, readable page of a paused process and passes it to the callback, one at a
// time, so that memory use does not grow with the size of the process.
CaptureSummary capture_pages(pid_t pid, const std::function<void(const CapturedPage&)>& on_page);

}  // namespace memscope
