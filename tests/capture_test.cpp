#include <gtest/gtest.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include "fixtures/known_memory.hpp"
#include "memscope/child_process.hpp"
#include "memscope/memory_reader.hpp"
#include "memscope/pagemap.hpp"

namespace {

using namespace std::chrono_literals;
using memscope::ChildProcess;
using memscope::Pagemap;
using memscope::ReadOutcome;
using memscope::WaitOutcome;

constexpr auto kTimeout = 10s;

std::size_t page_size() { return static_cast<std::size_t>(sysconf(_SC_PAGESIZE)); }

std::vector<std::byte> expected_pattern(unsigned phase) {
    std::vector<std::byte> page(page_size());
    for (std::size_t offset = 0; offset < page.size(); ++offset) {
        page[offset] = known_memory::pattern_byte(offset, phase);
    }
    return page;
}

// The state letter from /proc/<pid>/stat, or nothing if the process is gone.
std::optional<char> process_state(pid_t pid) {
    std::ifstream file("/proc/" + std::to_string(pid) + "/stat");
    std::string text;
    if (!std::getline(file, text)) {
        return std::nullopt;
    }
    // The name field may contain spaces and brackets, so search from its last bracket.
    return text.at(text.rfind(')') + 2);
}

// Whoever adopts an orphan may reap it a little later, so a zombie also counts as dead.
bool dies_soon(pid_t pid) {
    const auto deadline = std::chrono::steady_clock::now() + 2s;
    while (std::chrono::steady_clock::now() < deadline) {
        const auto state = process_state(pid);
        if (!state || *state == 'Z') {
            return true;
        }
        std::this_thread::sleep_for(5ms);
    }
    return false;
}

class KnownMemoryCapture : public testing::Test {
  protected:
    void SetUp() override { wait_for_stop(); }

    void wait_for_stop() {
        const auto result = child_.wait(kTimeout);
        ASSERT_EQ(result.outcome, WaitOutcome::stopped);
        ASSERT_EQ(result.code, SIGSTOP);
    }

    memscope::ReadResult read(known_memory::Page page, std::vector<std::byte>& contents) {
        contents.assign(page_size(), std::byte{0xEE});
        return memscope::read_process_memory(child_.pid(),
                                             known_memory::address_of(page, page_size()), contents);
    }

    std::vector<std::byte> read_complete(known_memory::Page page) {
        std::vector<std::byte> contents;
        EXPECT_EQ(read(page, contents).outcome, ReadOutcome::complete);
        return contents;
    }

    bool present(known_memory::Page page) {
        const auto address = known_memory::address_of(page, page_size());
        return Pagemap(child_.pid()).states(address, 1).front().present;
    }

    std::uint64_t thread_counter() {
        std::uint64_t value = 0;
        const auto contents = read_complete(known_memory::kThreadCounter);
        std::memcpy(&value, contents.data(), sizeof(value));
        return value;
    }

    ChildProcess child_ = ChildProcess::launch({KNOWN_MEMORY_PATH});
};

TEST_F(KnownMemoryCapture, CopiesPageContentsExactly) {
    EXPECT_EQ(read_complete(known_memory::kWrittenZeros), std::vector<std::byte>(page_size()));
    EXPECT_EQ(read_complete(known_memory::kPattern), expected_pattern(0));
}

TEST_F(KnownMemoryCapture, ReportsWhichPagesArePresent) {
    EXPECT_TRUE(present(known_memory::kWrittenZeros));
    EXPECT_TRUE(present(known_memory::kPattern));
    EXPECT_FALSE(present(known_memory::kUntouched));
}

TEST_F(KnownMemoryCapture, ReadButNeverWrittenPageIsPresentAndZero) {
    // Linux backs such pages with one shared zero page, so they count as zero pages without
    // using memory of their own. Reports have to account for this.
    EXPECT_TRUE(present(known_memory::kReadButNeverWritten));
    EXPECT_EQ(read_complete(known_memory::kReadButNeverWritten),
              std::vector<std::byte>(page_size()));
}

TEST_F(KnownMemoryCapture, ReportsFailedReadOfInaccessiblePage) {
    std::vector<std::byte> contents;
    const auto result = read(known_memory::kNoAccess, contents);
    EXPECT_EQ(result.outcome, ReadOutcome::failed);
    EXPECT_EQ(result.error, EFAULT);
}

TEST_F(KnownMemoryCapture, ReportsPartialReadAcrossInaccessiblePage) {
    std::vector<std::byte> contents(2 * page_size());
    const auto result = memscope::read_process_memory(
        child_.pid(), known_memory::address_of(known_memory::kReadButNeverWritten, page_size()),
        contents);
    EXPECT_EQ(result.outcome, ReadOutcome::partial);
    EXPECT_EQ(result.bytes_read, page_size());
}

TEST_F(KnownMemoryCapture, PauseStopsEveryThreadAndResumeRestartsThem) {
    const auto first = thread_counter();
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(thread_counter(), first);

    child_.resume();
    wait_for_stop();
    EXPECT_GT(thread_counter(), first);
}

TEST_F(KnownMemoryCapture, SecondSampleSeesChangesAndWorkloadFinishes) {
    child_.resume();
    wait_for_stop();
    EXPECT_EQ(read_complete(known_memory::kPattern), expected_pattern(1));

    child_.resume();
    const auto result = child_.wait(kTimeout);
    EXPECT_EQ(result.outcome, WaitOutcome::exited);
    EXPECT_EQ(result.code, 0);
}

TEST(ChildProcessTest, ReportsProgramThatCannotBeStarted) {
    try {
        ChildProcess::launch({"/nonexistent/memscope-workload"});
        FAIL() << "launch should have thrown";
    } catch (const std::system_error& error) {
        EXPECT_EQ(error.code().value(), ENOENT);
    }
}

TEST(ChildProcessTest, ReportsWorkloadThatExitsBeforeItsCheckpoint) {
    auto child = ChildProcess::launch({"sh", "-c", "exit 3"});
    const auto result = child.wait(kTimeout);
    EXPECT_EQ(result.outcome, WaitOutcome::exited);
    EXPECT_EQ(result.code, 3);
    EXPECT_THROW(child.resume(), std::logic_error);
}

TEST(ChildProcessTest, PausesProgramThatDoesNotCooperate) {
    auto child = ChildProcess::launch({"sleep", "60"});
    EXPECT_EQ(child.wait(20ms).outcome, WaitOutcome::timed_out);
    child.request_stop();
    EXPECT_EQ(child.wait(kTimeout).outcome, WaitOutcome::stopped);
}

TEST(ChildProcessTest, DestructionRemovesPausedWorkload) {
    pid_t pid = 0;
    {
        auto child = ChildProcess::launch({KNOWN_MEMORY_PATH});
        pid = child.pid();
        ASSERT_EQ(child.wait(kTimeout).outcome, WaitOutcome::stopped);
    }
    EXPECT_EQ(process_state(pid), std::nullopt);
}

TEST(ChildProcessTest, DestructionAlsoEndsProcessesTheWorkloadStarted) {
    pid_t grandchild = 0;
    {
        auto child = ChildProcess::launch({"sh", "-c", "sleep 30 & wait"});
        const std::string pid = std::to_string(child.pid());
        const std::string path = "/proc/" + pid + "/task/" + pid + "/children";
        const auto deadline = std::chrono::steady_clock::now() + kTimeout;
        while (grandchild == 0 && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(5ms);
            std::ifstream(path) >> grandchild;
        }
        ASSERT_GT(grandchild, 0);
    }
    EXPECT_TRUE(dies_soon(grandchild));
}

TEST(ChildProcessTest, PausedWorkloadDiesWhenMemScopeIsKilled) {
    int pid_pipe[2];
    ASSERT_EQ(pipe(pid_pipe), 0);
    // This process stands in for a MemScope that is killed without a chance to clean up.
    const pid_t launcher = fork();
    ASSERT_GE(launcher, 0);
    if (launcher == 0) {
        auto child = ChildProcess::launch({KNOWN_MEMORY_PATH});
        const bool stopped = child.wait(kTimeout).outcome == WaitOutcome::stopped;
        const pid_t pid = stopped ? child.pid() : -1;
        if (write(pid_pipe[1], &pid, sizeof(pid)) != static_cast<ssize_t>(sizeof(pid))) {
            _exit(1);
        }
        while (true) {
            pause();
        }
    }
    close(pid_pipe[1]);
    pid_t workload = -1;
    const ssize_t count = read(pid_pipe[0], &workload, sizeof(workload));
    close(pid_pipe[0]);
    kill(launcher, SIGKILL);
    waitpid(launcher, nullptr, 0);
    ASSERT_EQ(count, static_cast<ssize_t>(sizeof(workload)));
    ASSERT_GT(workload, 0);

    EXPECT_TRUE(dies_soon(workload));
}

}  // namespace
