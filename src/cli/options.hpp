#pragma once

#include <chrono>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

namespace memscope::cli {

struct RunOptions {
    std::chrono::milliseconds pause_after{1000};
    std::uint64_t zero_marker_bytes = 8;
    std::string output = "memscope-report.json";
    std::vector<std::string> command;
};

class UsageError : public std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Parses the arguments that follow "memscope run". Throws UsageError.
RunOptions parse_run_options(const std::vector<std::string>& arguments);

}  // namespace memscope::cli
