#include "memscope/memory_reader.hpp"

#include <sys/uio.h>

#include <cerrno>

namespace memscope {

ReadResult read_process_memory(pid_t pid, std::uintptr_t address,
                               std::span<std::byte> destination) {
    const iovec local{destination.data(), destination.size()};
    // The address belongs to the other process; it is never dereferenced here.
    const iovec remote{reinterpret_cast<void*>(address), destination.size()};
    const ssize_t count = process_vm_readv(pid, &local, 1, &remote, 1, 0);
    if (count < 0) {
        return {ReadOutcome::failed, 0, errno};
    }
    const auto bytes_read = static_cast<std::size_t>(count);
    const bool complete = bytes_read == destination.size();
    return {complete ? ReadOutcome::complete : ReadOutcome::partial, bytes_read, 0};
}

}  // namespace memscope
