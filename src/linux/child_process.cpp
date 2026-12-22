#include "memscope/child_process.hpp"

#include <fcntl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <csignal>
#include <stdexcept>
#include <system_error>
#include <thread>
#include <utility>

namespace memscope {
namespace {

constexpr int kLaunchFailedExitCode = 127;

[[noreturn]] void throw_errno(int error, const std::string& action) {
    throw std::system_error(error, std::generic_category(), action);
}

// Runs in the child between fork and exec, so it may only use async-signal-safe calls.
[[noreturn]] void exec_or_report(char* const* arguments, pid_t parent, int error_pipe) {
    // The parent may already have died before prctl took effect; getppid catches that.
    if (setpgid(0, 0) == 0 && prctl(PR_SET_PDEATHSIG, SIGKILL) == 0) {
        if (getppid() != parent) {
            _exit(kLaunchFailedExitCode);
        }
        execvp(arguments[0], arguments);
    }
    const int error = errno;
    // If this write fails the parent still sees the child exit with kLaunchFailedExitCode.
    [[maybe_unused]] const ssize_t written = write(error_pipe, &error, sizeof(error));
    _exit(kLaunchFailedExitCode);
}

// Returns the child's launch error, or zero if the pipe closed because exec succeeded.
int read_launch_error(int error_pipe) {
    int error = 0;
    ssize_t count = 0;
    do {
        count = read(error_pipe, &error, sizeof(error));
    } while (count < 0 && errno == EINTR);
    if (count < 0) {
        return errno;
    }
    return count == static_cast<ssize_t>(sizeof(error)) ? error : 0;
}

}  // namespace

ChildProcess ChildProcess::launch(const std::vector<std::string>& command) {
    if (command.empty()) {
        throw std::invalid_argument("no command given to launch");
    }
    std::vector<char*> arguments;
    arguments.reserve(command.size() + 1);
    for (const std::string& argument : command) {
        // execvp takes char* for historical reasons but does not modify the strings.
        arguments.push_back(const_cast<char*>(argument.c_str()));
    }
    arguments.push_back(nullptr);

    // Close-on-exec: a successful exec closes the pipe, which tells the parent it worked.
    int error_pipe[2];
    if (pipe2(error_pipe, O_CLOEXEC) != 0) {
        throw_errno(errno, "create launch pipe");
    }

    const pid_t parent = getpid();
    const pid_t pid = fork();
    if (pid == 0) {
        exec_or_report(arguments.data(), parent, error_pipe[1]);
    }
    const int fork_error = errno;
    close(error_pipe[1]);
    if (pid < 0) {
        close(error_pipe[0]);
        throw_errno(fork_error, "fork");
    }

    ChildProcess child(pid);
    const int launch_error = read_launch_error(error_pipe[0]);
    close(error_pipe[0]);
    if (launch_error != 0) {
        throw_errno(launch_error, "launch '" + command.front() + "'");
    }
    return child;
}

ChildProcess::ChildProcess(ChildProcess&& other) noexcept
    : pid_(other.pid_), reaped_(std::exchange(other.reaped_, true)) {}

ChildProcess::~ChildProcess() {
    if (reaped_) {
        return;
    }
    // A negative PID means the whole process group, which includes programs the workload started.
    kill(-pid_, SIGKILL);
    while (waitpid(pid_, nullptr, 0) < 0 && errno == EINTR) {
    }
}

void ChildProcess::send_signal(int signal) const {
    if (reaped_) {
        throw std::logic_error("the workload has already ended");
    }
    if (kill(pid_, signal) != 0) {
        throw_errno(errno, "signal workload");
    }
}

void ChildProcess::request_stop() { send_signal(SIGSTOP); }

void ChildProcess::resume() { send_signal(SIGCONT); }

WaitResult ChildProcess::wait(std::chrono::milliseconds timeout) {
    if (reaped_) {
        throw std::logic_error("the workload has already ended");
    }
    constexpr std::chrono::milliseconds kPollInterval{1};
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        int status = 0;
        const pid_t changed = waitpid(pid_, &status, WUNTRACED | WNOHANG);
        if (changed < 0) {
            throw_errno(errno, "wait for workload");
        }
        if (changed == pid_) {
            if (WIFSTOPPED(status)) {
                return {WaitOutcome::stopped, WSTOPSIG(status)};
            }
            reaped_ = true;
            if (WIFEXITED(status)) {
                return {WaitOutcome::exited, WEXITSTATUS(status)};
            }
            return {WaitOutcome::killed_by_signal, WTERMSIG(status)};
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return {WaitOutcome::timed_out, 0};
        }
        std::this_thread::sleep_for(kPollInterval);
    }
}

}  // namespace memscope
