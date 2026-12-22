// Fills pages with known contents, pauses, changes them after resuming, pauses again and exits.
#include "known_memory.hpp"

#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <thread>

namespace {

using namespace known_memory;

void fill_pattern(std::byte* page, std::size_t page_size, unsigned phase) {
    for (std::size_t offset = 0; offset < page_size; ++offset) {
        page[offset] = pattern_byte(offset, phase);
    }
}

}  // namespace

int main() {
    const auto page_size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    void* const mapped =
        mmap(reinterpret_cast<void*>(kBaseAddress), kPageCount * page_size, PROT_READ | PROT_WRITE,
             MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (mapped == MAP_FAILED) {
        std::perror("known_memory: mmap");
        return 1;
    }
    auto* const base = static_cast<std::byte*>(mapped);
    const auto page = [&](Page index) { return base + index * page_size; };

    std::memset(page(kWrittenZeros), 0, page_size);
    fill_pattern(page(kPattern), page_size, 0);
    // Volatile, so that the compiler cannot drop a read whose value is unused.
    [[maybe_unused]] const std::byte unused =
        *static_cast<volatile std::byte*>(page(kReadButNeverWritten));
    std::memset(page(kNoAccess), 0xAB, page_size);
    if (mprotect(page(kNoAccess), page_size, PROT_NONE) != 0) {
        std::perror("known_memory: mprotect");
        return 1;
    }

    // A busy second thread shows whether a pause stops the whole process.
    std::atomic_ref<std::uint64_t> counter(*reinterpret_cast<std::uint64_t*>(page(kThreadCounter)));
    std::atomic<bool> finished{false};
    std::thread worker([&] {
        while (!finished.load(std::memory_order_relaxed)) {
            counter.fetch_add(1, std::memory_order_relaxed);
        }
    });
    // Pausing again before the worker has had CPU time would look like a failed resume.
    const auto wait_for_worker_to_advance = [&counter] {
        const std::uint64_t before = counter.load(std::memory_order_relaxed);
        while (counter.load(std::memory_order_relaxed) == before) {
            std::this_thread::yield();
        }
    };

    wait_for_worker_to_advance();
    raise(SIGSTOP);
    wait_for_worker_to_advance();
    fill_pattern(page(kPattern), page_size, 1);
    raise(SIGSTOP);

    finished = true;
    worker.join();
    return 0;
}
