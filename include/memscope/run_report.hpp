#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

#include "memscope/page_analyzer.hpp"
#include "memscope/page_capture.hpp"

namespace memscope {

struct RunReport {
    std::vector<std::string> command;
    // True if the workload paused itself, false if MemScope paused it after a delay.
    bool workload_chose_checkpoint = false;
    std::chrono::nanoseconds time_to_pause{};
    std::chrono::nanoseconds capture_time{};
    // Encoding by every scheme, plus checking that each line decodes correctly.
    std::chrono::nanoseconds analysis_time{};
    std::uint64_t page_size = 0;
    std::uint64_t zero_marker_bytes = 0;
    CaptureSummary capture;
    std::array<ClassTotals, kPageClassCount> totals;
};

// Contains statistics only, never page contents.
std::string to_json(const RunReport& report);

// A few lines for the terminal.
std::string to_summary(const RunReport& report);

}  // namespace memscope
