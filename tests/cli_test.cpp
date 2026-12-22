#include <gtest/gtest.h>
#include <unistd.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "memscope/child_process.hpp"

namespace {

using namespace std::chrono_literals;
using nlohmann::json;

class CommandLine : public testing::Test {
  protected:
    // Named after the process, because CTest may run several of these tests at once.
    CommandLine()
        : report_path_(std::filesystem::temp_directory_path() /
                       ("memscope-test-" + std::to_string(getpid()) + ".json")) {}
    ~CommandLine() override {
        std::error_code ignored;
        std::filesystem::remove(report_path_, ignored);
    }

    static int exit_code(const std::vector<std::string>& arguments) {
        std::vector<std::string> command{MEMSCOPE_PATH};
        command.insert(command.end(), arguments.begin(), arguments.end());
        auto process = memscope::ChildProcess::launch(command);
        const auto result = process.wait(20s);
        EXPECT_EQ(result.outcome, memscope::WaitOutcome::exited);
        return result.code;
    }

    int run(std::vector<std::string> options, const std::vector<std::string>& workload) {
        options.insert(options.begin(), {"run", "--output", report_path_.string()});
        options.emplace_back("--");
        options.insert(options.end(), workload.begin(), workload.end());
        return exit_code(options);
    }

    json report() {
        std::ifstream file(report_path_);
        return json::parse(file);
    }

    std::filesystem::path report_path_;
};

TEST_F(CommandLine, ReportsConsistentSizesForCooperativeWorkload) {
    ASSERT_EQ(run({"--pause-after", "10000", "--zero-marker-bytes", "4"}, {KNOWN_MEMORY_PATH}), 0);
    const json result = report();
    EXPECT_EQ(result.at("checkpoint").at("chosen_by"), "workload");

    const auto page_size = result.at("system").at("page_size").get<std::uint64_t>();
    const json& anonymous = result.at("page_classes").at("private_anonymous");
    const json& scheme = anonymous.at("schemes").at("zero_page");
    const auto captured = anonymous.at("pages").at("captured").get<std::uint64_t>();
    const auto zero = scheme.at("zero_pages").get<std::uint64_t>();
    const auto stored = captured - zero;
    EXPECT_GE(zero, 1U);
    EXPECT_GE(stored, 1U);
    EXPECT_EQ(scheme.at("original_bytes"), captured * page_size);
    EXPECT_EQ(scheme.at("payload_bits"), stored * page_size * 8);
    EXPECT_EQ(scheme.at("metadata_bits"), zero * 4 * 8 + stored);
    EXPECT_NEAR(scheme.at("compression_ratio").get<double>(),
                static_cast<double>(captured * page_size * 8) /
                    static_cast<double>(stored * page_size * 8 + zero * 32 + stored),
                1e-9);

    const json& bdi = anonymous.at("schemes").at("bdi");
    std::uint64_t lines = 0;
    for (const auto& mode : bdi.at("lines_by_mode")) {
        lines += mode.get<std::uint64_t>();
    }
    EXPECT_EQ(lines, captured * page_size / 64);
    EXPECT_EQ(
        bdi.at("payload_bits").get<std::uint64_t>() + bdi.at("metadata_bits").get<std::uint64_t>(),
        bdi.at("encoded_bits"));
    const json& fpc = anonymous.at("schemes").at("fpc");
    const auto compressed = fpc.at("compressed_lines").get<std::uint64_t>();
    EXPECT_EQ(compressed + fpc.at("raw_lines").get<std::uint64_t>(), lines);
    std::uint64_t words = 0;
    for (const auto& pattern : fpc.at("compressed_line_words_by_pattern")) {
        words += pattern.get<std::uint64_t>();
    }
    EXPECT_EQ(words, compressed * 16);
    EXPECT_GT(bdi.at("payload_only_ratio"), bdi.at("compression_ratio"));
    EXPECT_GT(bdi.at("compression_ratio"), bdi.at("segmented_ratio"));
}

TEST_F(CommandLine, PausesUncooperativeWorkloadAfterDelay) {
    ASSERT_EQ(run({"--pause-after", "100"}, {"sleep", "60"}), 0);
    EXPECT_EQ(report().at("checkpoint").at("chosen_by"), "timer");
}

TEST_F(CommandLine, AcceptsArgumentsThatAreNotValidUtf8) {
    ASSERT_EQ(run({"--pause-after", "100"}, {"sh", "-c", "sleep 60; :", "\xff\"\n"}), 0);
    EXPECT_EQ(report().at("command").at(0), "sh");
}

TEST_F(CommandLine, ReportsWorkloadsThatCannotBeMeasured) {
    EXPECT_EQ(run({}, {"true"}), 1);
    EXPECT_EQ(run({}, {"/nonexistent/program"}), 1);
    EXPECT_EQ(exit_code({"run", "--output", "/nonexistent/report.json", "--", "sleep", "60"}), 1);
}

TEST_F(CommandLine, FailedRunKeepsEarlierReport) {
    ASSERT_EQ(run({"--pause-after", "100"}, {"sleep", "60"}), 0);
    const json before = report();
    EXPECT_EQ(run({}, {"true"}), 1);
    EXPECT_EQ(report(), before);
    EXPECT_FALSE(std::filesystem::exists(report_path_.string() + ".partial"));
}

TEST_F(CommandLine, RejectsBadUsage) {
    EXPECT_EQ(exit_code({}), 2);
    EXPECT_EQ(exit_code({"frobnicate"}), 2);
    EXPECT_EQ(exit_code({"run"}), 2);
    EXPECT_EQ(exit_code({"run", "--"}), 2);
    EXPECT_EQ(exit_code({"run", "sleep", "60"}), 2);
    EXPECT_EQ(exit_code({"run", "--pause-after", "--", "true"}), 2);
    EXPECT_EQ(exit_code({"run", "--zero-marker-bytes", "0", "--", "true"}), 2);
    for (const char* value : {"-1", "1.5", "ten", "", "99999999999999999999"}) {
        EXPECT_EQ(exit_code({"run", "--pause-after", value, "--", "true"}), 2) << value;
    }
}

}  // namespace
