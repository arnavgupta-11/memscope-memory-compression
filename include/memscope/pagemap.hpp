#pragma once

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace memscope {

struct PageState {
    bool present;
    bool swapped;
    bool file_backed_or_shared;
};

// Half-open range of addresses in another process.
struct AddressRange {
    std::uintptr_t start;
    std::uintptr_t end;
};

// Reads page states from /proc/<pid>/pagemap. Physical frame numbers are not used.
class Pagemap {
  public:
    // Throws std::system_error if the file cannot be opened.
    explicit Pagemap(pid_t pid);
    Pagemap(const Pagemap&) = delete;
    Pagemap& operator=(const Pagemap&) = delete;
    ~Pagemap();

    // Returns the state of page_count pages from address. Throws std::system_error on failure.
    [[nodiscard]] std::vector<PageState> states(std::uintptr_t address,
                                                std::size_t page_count) const;

    // Finds pages that were read but never written, in address order. Linux backs them all with
    // one shared page of zeros. Returns nothing if the kernel cannot tell (before Linux 6.7).
    [[nodiscard]] std::optional<std::vector<AddressRange>> shared_zero_pages(
        AddressRange range) const;

  private:
    int descriptor_;
    std::size_t page_size_;
};

}  // namespace memscope
