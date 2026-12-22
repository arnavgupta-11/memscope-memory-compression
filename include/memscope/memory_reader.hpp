#pragma once

#include <sys/types.h>

#include <cstddef>
#include <cstdint>
#include <span>

namespace memscope {

enum class ReadOutcome { complete, partial, failed };

struct ReadResult {
    ReadOutcome outcome;
    std::size_t bytes_read;
    // errno value when outcome is failed, otherwise zero.
    int error;
};

// Copies destination.size() bytes from another process. Read one page at a time, so that a
// failure affects only that page. The contents are usable only when the outcome is complete.
ReadResult read_process_memory(pid_t pid, std::uintptr_t address, std::span<std::byte> destination);

}  // namespace memscope
