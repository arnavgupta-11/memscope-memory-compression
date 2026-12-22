#pragma once

#include <sys/types.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace memscope {

// One line of /proc/<pid>/maps.
struct MemoryMapping {
    std::uintptr_t start;
    std::uintptr_t end;
    bool readable;
    bool shared;
    // File path, a kernel label such as "[heap]", or empty.
    std::string name;
};

// Returns nothing if the line is malformed.
std::optional<MemoryMapping> parse_mapping(const std::string& line);

// Throws std::system_error if the list cannot be read, std::runtime_error if it is malformed.
std::vector<MemoryMapping> read_mappings(pid_t pid);

// True for pages the kernel supplies to every process, such as [vdso]. They are not the
// application's memory and some of them cannot be read.
bool is_kernel_supplied(const MemoryMapping& mapping);

}  // namespace memscope
