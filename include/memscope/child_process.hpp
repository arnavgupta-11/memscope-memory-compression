#pragma once

#include <sys/types.h>

#include <chrono>
#include <string>
#include <vector>

namespace memscope {

enum class WaitOutcome { stopped, exited, killed_by_signal, timed_out };

struct WaitResult {
    WaitOutcome outcome;
    // Stop signal, exit code or fatal signal, depending on outcome. Zero on timeout.
    int code;
};

// A workload launched by MemScope, in its own process group. Destroying this object kills the
// group, so programs that the workload started end too. If MemScope itself is killed, Linux ends
// only the workload; programs it started carry on. Pausing also affects only the workload.
//
// The death signal is tied to the launching thread: keep that thread alive while the child runs.
class ChildProcess {
  public:
    // Throws std::system_error if the program cannot be started.
    static ChildProcess launch(const std::vector<std::string>& command);

    ChildProcess(ChildProcess&& other) noexcept;
    ChildProcess& operator=(ChildProcess&&) = delete;
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;
    ~ChildProcess();

    [[nodiscard]] pid_t pid() const { return pid_; }

    // Asks the child to pause. Call wait() to learn when it has.
    void request_stop();
    void resume();

    // Waits for the child to pause or end. Linux reports a pause only after every thread in the
    // process has stopped, so memory is stable once this returns WaitOutcome::stopped.
    WaitResult wait(std::chrono::milliseconds timeout);

  private:
    explicit ChildProcess(pid_t pid) : pid_(pid) {}
    void send_signal(int signal) const;

    pid_t pid_;
    // Once the child is reaped its PID can be reused, so it must not be signalled again.
    bool reaped_ = false;
};

}  // namespace memscope
