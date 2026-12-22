#include "memscope/page_capture.hpp"

#include <unistd.h>

#include <algorithm>
#include <vector>

#include "memscope/memory_mapping.hpp"
#include "memscope/memory_reader.hpp"
#include "memscope/pagemap.hpp"

namespace memscope {
namespace {

// Bounds the memory used for page states when a process reserves a very large range.
constexpr std::size_t kPagesPerBatch = 65'536;

PageClass classify(const MemoryMapping& mapping, const PageState& state) {
    if (mapping.shared) {
        return PageClass::shared;
    }
    return state.file_backed_or_shared ? PageClass::private_file_backed
                                       : PageClass::private_anonymous;
}

class Capturer {
  public:
    Capturer(pid_t pid, const std::function<void(const CapturedPage&)>& on_page)
        : pid_(pid),
          on_page_(on_page),
          pagemap_(pid),
          buffer_(static_cast<std::size_t>(sysconf(_SC_PAGESIZE))) {}

    CaptureSummary run() {
        for (const MemoryMapping& mapping : read_mappings(pid_)) {
            if (!is_kernel_supplied(mapping)) {
                capture_mapping(mapping);
            }
        }
        return summary_;
    }

  private:
    void capture_mapping(const MemoryMapping& mapping) {
        const auto zero_ranges = pagemap_.shared_zero_pages({mapping.start, mapping.end});
        if (!zero_ranges) {
            summary_.shared_zero_pages_identified = false;
        }
        const std::vector<AddressRange> zeros = zero_ranges.value_or(std::vector<AddressRange>{});
        auto next_zeros = zeros.begin();

        const std::size_t page_size = buffer_.size();
        std::uintptr_t address = mapping.start;
        while (address < mapping.end) {
            const std::size_t remaining = (mapping.end - address) / page_size;
            for (const PageState& state :
                 pagemap_.states(address, std::min(remaining, kPagesPerBatch))) {
                while (next_zeros != zeros.end() && next_zeros->end <= address) {
                    ++next_zeros;
                }
                const bool shared_zero = next_zeros != zeros.end() && next_zeros->start <= address;
                capture_page(mapping, address, state, shared_zero);
                address += page_size;
            }
        }
    }

    void capture_page(const MemoryMapping& mapping, std::uintptr_t address, const PageState& state,
                      bool shared_zero) {
        const PageClass page_class = classify(mapping, state);
        PageCounts& counts = summary_.counts.at(static_cast<std::size_t>(page_class));
        if (state.swapped) {
            ++counts.swapped;
            return;
        }
        if (!state.present) {
            return;
        }
        if (shared_zero) {
            ++counts.shared_zero;
            return;
        }
        if (!mapping.readable) {
            ++counts.no_read_permission;
            return;
        }
        const ReadResult result = read_process_memory(pid_, address, buffer_);
        switch (result.outcome) {
            case ReadOutcome::complete:
                ++counts.captured;
                on_page_({address, page_class, buffer_});
                break;
            case ReadOutcome::partial:
                ++counts.partial_reads;
                break;
            case ReadOutcome::failed:
                ++counts.failed_reads[result.error];
                break;
        }
    }

    pid_t pid_;
    const std::function<void(const CapturedPage&)>& on_page_;
    Pagemap pagemap_;
    std::vector<std::byte> buffer_;
    CaptureSummary summary_;
};

}  // namespace

CaptureSummary capture_pages(pid_t pid, const std::function<void(const CapturedPage&)>& on_page) {
    return Capturer(pid, on_page).run();
}

}  // namespace memscope
