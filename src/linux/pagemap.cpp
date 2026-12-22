#include "memscope/pagemap.hpp"

#include <fcntl.h>
#include <linux/fs.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <array>
#include <cerrno>
#include <string>
#include <system_error>

namespace memscope {
namespace {

// Bit positions from the kernel's Documentation/admin-guide/mm/pagemap.rst.
constexpr std::uint64_t kPresentBit = 1ULL << 63;
constexpr std::uint64_t kSwappedBit = 1ULL << 62;
constexpr std::uint64_t kFileOrSharedBit = 1ULL << 61;

}  // namespace

Pagemap::Pagemap(pid_t pid)
    : descriptor_(
          open(("/proc/" + std::to_string(pid) + "/pagemap").c_str(), O_RDONLY | O_CLOEXEC)),
      page_size_(static_cast<std::size_t>(sysconf(_SC_PAGESIZE))) {
    if (descriptor_ < 0) {
        throw std::system_error(errno, std::generic_category(), "open pagemap");
    }
}

Pagemap::~Pagemap() { close(descriptor_); }

std::vector<PageState> Pagemap::states(std::uintptr_t address, std::size_t page_count) const {
    std::vector<std::uint64_t> entries(page_count);
    const std::size_t wanted = page_count * sizeof(std::uint64_t);
    const std::uintptr_t first_entry = address / page_size_ * sizeof(std::uint64_t);
    std::size_t done = 0;
    while (done < wanted) {
        const ssize_t count = pread(descriptor_, reinterpret_cast<char*>(entries.data()) + done,
                                    wanted - done, static_cast<off_t>(first_entry + done));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            // End of file means the address is beyond the end of the address space.
            throw std::system_error(count < 0 ? errno : EFAULT, std::generic_category(),
                                    "read pagemap");
        }
        done += static_cast<std::size_t>(count);
    }

    std::vector<PageState> states;
    states.reserve(page_count);
    for (const std::uint64_t entry : entries) {
        states.push_back({(entry & kPresentBit) != 0, (entry & kSwappedBit) != 0,
                          (entry & kFileOrSharedBit) != 0});
    }
    return states;
}

std::optional<std::vector<AddressRange>> Pagemap::shared_zero_pages(AddressRange range) const {
    std::vector<AddressRange> found;
    std::array<page_region, 512> regions{};
    pm_scan_arg scan{};
    scan.size = sizeof(scan);
    scan.start = range.start;
    scan.end = range.end;
    scan.vec = reinterpret_cast<std::uintptr_t>(regions.data());
    scan.vec_len = regions.size();
    scan.category_mask = PAGE_IS_PFNZERO;
    scan.return_mask = PAGE_IS_PFNZERO;
    while (scan.start < range.end) {
        const int count = ioctl(descriptor_, PAGEMAP_SCAN, &scan);
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            if (errno == ENOTTY) {
                return std::nullopt;
            }
            throw std::system_error(errno, std::generic_category(), "scan pagemap");
        }
        for (std::size_t index = 0; index < static_cast<std::size_t>(count); ++index) {
            found.push_back({regions[index].start, regions[index].end});
        }
        // The kernel stops early when the result array is full; continue from there.
        scan.start = scan.walk_end;
    }
    return found;
}

}  // namespace memscope
