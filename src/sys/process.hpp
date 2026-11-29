#pragma once

#include "sys/fd.hpp"

#include <sys/types.h>

#include <chrono>
#include <string>
#include <string_view>
#include <vector>

namespace cpcoach {

struct ProcessResult {
    int exit_code = -1;  // -1 when the program was killed by a signal
    std::string out;
    std::string err;
};

// Runs argv[0] (an absolute path; PATH is not searched) with `input` on its
// standard input and waits for it. Throws std::runtime_error if it cannot be
// started or does not finish within `timeout`.
ProcessResult run_process(const std::vector<std::string>& argv, std::string_view input = {},
                          std::chrono::milliseconds timeout = std::chrono::seconds(8));

// A running child whose standard output can be read. When the object is
// destroyed the child's standard input is closed, it is asked to terminate
// and it is reaped.
class ChildProcess {
public:
    explicit ChildProcess(const std::vector<std::string>& argv);
    ~ChildProcess();
    ChildProcess(const ChildProcess&) = delete;
    ChildProcess& operator=(const ChildProcess&) = delete;

    int stdout_fd() const { return out_.get(); }
    bool running();

private:
    pid_t pid_ = -1;
    Fd in_;  // kept open: the child sees end of input when this object goes away
    Fd out_;
};

}  // namespace cpcoach
