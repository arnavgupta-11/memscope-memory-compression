#pragma once

#include <cstddef>
#include <cstdint>

// Memory layout shared by the known_memory program and the tests that capture it.
namespace known_memory {

// A fixed address lets the test find the pages without a separate channel. It is free on 64-bit
// ARM and x86 Linux, including under the address sanitizer.
constexpr std::uintptr_t kBaseAddress = 0x3000'0000'0000;

enum Page : std::size_t {
    kWrittenZeros,
    kPattern,
    kUntouched,
    kReadButNeverWritten,
    kNoAccess,
    kThreadCounter,
    kPageCount,
};

constexpr std::uintptr_t address_of(Page page, std::size_t page_size) {
    return kBaseAddress + page * page_size;
}

// Differs between phases and does not repeat with the page or line size, so that a stale,
// shifted or misplaced copy is detected.
constexpr std::byte pattern_byte(std::size_t offset, unsigned phase) {
    return static_cast<std::byte>((offset * 31 + offset / 251 + std::size_t{phase} * 97 + 1) &
                                  0xFF);
}

}  // namespace known_memory
