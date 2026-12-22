#include "memscope/memory_mapping.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <system_error>

namespace memscope {

std::optional<MemoryMapping> parse_mapping(const std::string& line) {
    // Example: aaaae4a20000-aaaae4a2c000 r-xp 00000000 fd:01 1234   /usr/bin/sleep
    std::istringstream input(line);
    MemoryMapping mapping{};
    char dash = 0;
    std::string permissions;
    std::string offset;
    std::string device;
    std::string inode;
    input >> std::hex >> mapping.start >> dash >> mapping.end >> permissions >> offset >> device >>
        inode;
    if (!input || dash != '-' || permissions.size() != 4 || mapping.start >= mapping.end) {
        return std::nullopt;
    }
    mapping.readable = permissions[0] == 'r';
    mapping.shared = permissions[3] == 's';
    // The name is optional and may contain spaces.
    std::getline(input >> std::ws, mapping.name);
    return mapping;
}

std::vector<MemoryMapping> read_mappings(pid_t pid) {
    std::ifstream file("/proc/" + std::to_string(pid) + "/maps");
    if (!file) {
        throw std::system_error(errno, std::generic_category(), "open memory map");
    }
    std::vector<MemoryMapping> mappings;
    std::string line;
    while (std::getline(file, line)) {
        auto mapping = parse_mapping(line);
        if (!mapping) {
            throw std::runtime_error("unexpected line in memory map: " + line);
        }
        mappings.push_back(*std::move(mapping));
    }
    if (file.bad()) {
        throw std::system_error(errno, std::generic_category(), "read memory map");
    }
    return mappings;
}

bool is_kernel_supplied(const MemoryMapping& mapping) {
    constexpr std::array<std::string_view, 4> kNames{"[vdso]", "[vvar]", "[vvar_vclock]",
                                                     "[vsyscall]"};
    return std::find(kNames.begin(), kNames.end(), mapping.name) != kNames.end();
}

}  // namespace memscope
