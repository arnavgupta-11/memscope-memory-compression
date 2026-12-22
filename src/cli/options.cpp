#include "options.hpp"

#include <charconv>

namespace memscope::cli {
namespace {

std::uint64_t parse_number(const std::string& option, const std::string& text,
                           std::uint64_t minimum, std::uint64_t maximum) {
    std::uint64_t value = 0;
    const char* const end = text.data() + text.size();
    const auto [parsed_to, error] = std::from_chars(text.data(), end, value);
    if (error != std::errc{} || parsed_to != end || value < minimum || value > maximum) {
        throw UsageError(option + " needs a whole number from " + std::to_string(minimum) + " to " +
                         std::to_string(maximum) + ", not '" + text + "'");
    }
    return value;
}

}  // namespace

RunOptions parse_run_options(const std::vector<std::string>& arguments) {
    constexpr std::uint64_t kMaximumPauseMs = 24ULL * 60 * 60 * 1000;
    constexpr std::uint64_t kMaximumMarkerBytes = 64;

    RunOptions options;
    auto argument = arguments.begin();
    while (argument != arguments.end() && *argument != "--") {
        const std::string option = *argument++;
        if (option != "--pause-after" && option != "--zero-marker-bytes" && option != "--output") {
            throw UsageError("unknown option '" + option + "'; put the command after --");
        }
        if (argument == arguments.end() || *argument == "--") {
            throw UsageError(option + " needs a value");
        }
        const std::string value = *argument++;
        if (option == "--pause-after") {
            options.pause_after =
                std::chrono::milliseconds(parse_number(option, value, 0, kMaximumPauseMs));
        } else if (option == "--zero-marker-bytes") {
            options.zero_marker_bytes = parse_number(option, value, 1, kMaximumMarkerBytes);
        } else {
            options.output = value;
        }
    }
    if (argument != arguments.end()) {
        options.command.assign(argument + 1, arguments.end());
    }
    if (options.command.empty()) {
        throw UsageError("no command to run; put it after --");
    }
    return options;
}

}  // namespace memscope::cli
