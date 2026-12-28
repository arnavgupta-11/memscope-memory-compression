// Measures synthetic data whose ratios can be worked out by hand from SPEC.md's size tables.
// This covers the whole path: launch, pause, capture, encode, add up and report.
#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <optional>
#include <ostream>
#include <string>

#include "memscope/child_process.hpp"

namespace {

struct Expected {
    std::string kind;
    double bdi_line_bits;
    // Empty if it cannot be known in advance.
    std::optional<double> fpc_line_bits;
};

void PrintTo(const Expected& expected, std::ostream* output) { *output << expected.kind; }

class SyntheticWorkload : public testing::TestWithParam<Expected> {};

TEST_P(SyntheticWorkload, MatchesRatiosWorkedOutByHand) {
    const std::string report_path = std::filesystem::temp_directory_path() /
                                    ("memscope-workload-" + std::to_string(getpid()) + ".json");
    auto process = memscope::ChildProcess::launch({MEMSCOPE_PATH, "run", "--pause-after", "50000",
                                                   "--output", report_path, "--",
                                                   SYNTHETIC_WORKLOAD_PATH, GetParam().kind, "32"});
    const auto result = process.wait(std::chrono::seconds(55));
    ASSERT_EQ(result.outcome, memscope::WaitOutcome::exited);
    ASSERT_EQ(result.code, 0);
    std::ifstream file(report_path);
    const auto report = nlohmann::json::parse(file);
    std::filesystem::remove(report_path);

    const auto& anonymous = report.at("page_classes").at("private_anonymous");
    constexpr double kDataLines = 32.0 * 1024 * 1024 / 64;
    const double lines = anonymous.at("schemes").at("bdi").at("original_bytes").get<double>() / 64;
    // The process has a little memory besides the data, which compresses in its own way.
    const double other_lines = lines - kDataLines;
    EXPECT_GE(other_lines, 0);
    EXPECT_LT(other_lines, kDataLines * 0.02);
    const auto expect_bits = [&](const char* scheme, double line_bits) {
        const double bits = anonymous.at("schemes").at(scheme).at("encoded_bits").get<double>();
        const double data_bits = kDataLines * line_bits;
        EXPECT_GE(bits, data_bits * 0.999) << scheme;
        EXPECT_LE(bits, data_bits * 1.001 + other_lines * 516) << scheme;
    };
    expect_bits("bdi", GetParam().bdi_line_bits);
    if (GetParam().fpc_line_bits) {
        expect_bits("fpc", *GetParam().fpc_line_bits);
    }
}

// Small integers are uniform over -100..100. Of those 201 values, one is zero (6 bits), 15 fit
// in 4 bits (7 with the prefix) and 185 need 8 bits (11 with the prefix).
constexpr double kSmallIntegerWordBits = (1 * 6 + 15 * 7 + 185 * 11) / 201.0;

INSTANTIATE_TEST_SUITE_P(
    AllKinds, SyntheticWorkload,
    testing::Values(Expected{"zeros", 12, 13},
                    // Base 4, delta 1; FPC stores each word by itself.
                    Expected{"small-integers", 180, 1 + 16 * kSmallIntegerWordBits},
                    // Base 8, delta 4. FPC depends on where Linux happens to place the data.
                    Expected{"pointers", 332, std::nullopt},
                    // One 8-byte value, and sixteen words that match no FPC pattern.
                    Expected{"repeated-values", 68, 513}, Expected{"random", 516, 513}),
    [](const auto& instance) {
        std::string name = instance.param.kind;
        std::erase(name, '-');
        return name;
    });

}  // namespace
