#include <unistd.h>

#include <chrono>
#include <csignal>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

#include "memscope/child_process.hpp"
#include "memscope/page_analyzer.hpp"
#include "memscope/page_capture.hpp"
#include "memscope/run_report.hpp"
#include "options.hpp"

namespace {

using Clock = std::chrono::steady_clock;
using memscope::WaitOutcome;

constexpr int kFailure = 1;
constexpr int kUsageFailure = 2;

constexpr const char* kUsage =
    R"(usage: memscope run [options] -- <command> [arguments]

Launches the command, pauses it, measures its memory, then ends it.
The pause happens when the command stops itself (SIGSTOP) or after a delay.

  --pause-after <ms>          longest wait before pausing (default 1000)
  --zero-marker-bytes <n>     assumed cost of storing a zero page (default 8)
  --output <file>             JSON report, replaced if it exists
                              (default memscope-report.json)
)";

// Returns whether the workload paused itself, as opposed to being paused after the delay.
bool pause_workload(memscope::ChildProcess& workload, std::chrono::milliseconds pause_after) {
    constexpr std::chrono::seconds kStopTimeout{10};
    auto result = workload.wait(pause_after);
    const bool workload_chose = result.outcome == WaitOutcome::stopped;
    if (workload_chose && result.code != SIGSTOP) {
        // For example SIGTTIN, sent when a background program reads from the terminal.
        throw std::runtime_error("the command was stopped by signal " +
                                 std::to_string(result.code) +
                                 "; if it reads input, redirect it, for example from /dev/null");
    }
    if (result.outcome == WaitOutcome::timed_out) {
        workload.request_stop();
        result = workload.wait(kStopTimeout);
    }
    switch (result.outcome) {
        case WaitOutcome::stopped:
            return workload_chose;
        case WaitOutcome::exited:
            throw std::runtime_error("the command ended (exit code " + std::to_string(result.code) +
                                     ") before it was paused; try a smaller --pause-after");
        case WaitOutcome::killed_by_signal:
            throw std::runtime_error("the command was killed by signal " +
                                     std::to_string(result.code) + " before it was paused");
        case WaitOutcome::timed_out:
            break;
    }
    throw std::runtime_error("the command did not pause when asked");
}

memscope::RunReport measure(const memscope::cli::RunOptions& options) {
    memscope::RunReport report;
    report.command = options.command;
    report.page_size = static_cast<std::uint64_t>(sysconf(_SC_PAGESIZE));
    report.zero_marker_bytes = options.zero_marker_bytes;

    const auto launched = Clock::now();
    auto workload = memscope::ChildProcess::launch(options.command);
    report.workload_chose_checkpoint = pause_workload(workload, options.pause_after);
    const auto paused = Clock::now();
    report.time_to_pause = paused - launched;

    memscope::PageAnalyzer analyzer(options.zero_marker_bytes);
    std::uint64_t captured = 0;
    report.capture =
        memscope::capture_pages(workload.pid(), [&](const memscope::CapturedPage& page) {
            const auto started = Clock::now();
            analyzer.add(page);
            ++captured;
            report.analysis_time += Clock::now() - started;
        });
    report.capture_time = Clock::now() - paused - report.analysis_time;
    report.totals = analyzer.totals();
    if (captured == 0) {
        throw std::runtime_error("none of the command's memory could be read");
    }
    return report;
}

int run(const std::vector<std::string>& arguments) {
    const auto options = memscope::cli::parse_run_options(arguments);
    // Written beside the target and renamed at the end, so that a failed run cannot damage an
    // earlier report. Opened first, so that a bad path is reported before the workload runs.
    const std::string unfinished = options.output + ".partial";
    std::ofstream output(unfinished);
    if (!output) {
        throw std::runtime_error("cannot write to '" + unfinished + "'");
    }
    memscope::RunReport report;
    try {
        report = measure(options);
        output << memscope::to_json(report);
        output.close();
        if (!output) {
            throw std::runtime_error("could not finish writing '" + unfinished + "'");
        }
        std::filesystem::rename(unfinished, options.output);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(unfinished, ignored);
        throw;
    }
    // Standard output belongs to the workload.
    std::cerr << memscope::to_summary(report) << "Report: " << options.output << "\n";
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const std::vector<std::string> arguments(argv + 1, argv + argc);
        if (arguments.empty() || arguments.front() == "--help") {
            std::cout << kUsage;
            return arguments.empty() ? kUsageFailure : 0;
        }
        if (arguments.front() != "run") {
            throw memscope::cli::UsageError("unknown command '" + arguments.front() + "'");
        }
        return run({arguments.begin() + 1, arguments.end()});
    } catch (const memscope::cli::UsageError& error) {
        std::cerr << "memscope: " << error.what() << "\n\n" << kUsage;
        return kUsageFailure;
    } catch (const std::exception& error) {
        std::cerr << "memscope: " << error.what() << "\n";
        return kFailure;
    }
}
