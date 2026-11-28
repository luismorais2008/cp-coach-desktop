#include "sys/process.hpp"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>

#include <array>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <thread>

extern char** environ;

namespace cpcoach {
namespace {

using Clock = std::chrono::steady_clock;

struct Pipe {
    Fd read;
    Fd write;
};

Pipe make_pipe() {
    int ends[2];
    if (::pipe2(ends, O_CLOEXEC) != 0) throw std::runtime_error("pipe: " + std::string(std::strerror(errno)));
    return {Fd(ends[0]), Fd(ends[1])};
}

class FileActions {
public:
    FileActions() { ::posix_spawn_file_actions_init(&actions_); }
    ~FileActions() { ::posix_spawn_file_actions_destroy(&actions_); }
    FileActions(const FileActions&) = delete;
    FileActions& operator=(const FileActions&) = delete;

    void redirect(int target, const Fd& source) { ::posix_spawn_file_actions_adddup2(&actions_, source.get(), target); }
    void discard(int target, int flags) { ::posix_spawn_file_actions_addopen(&actions_, target, "/dev/null", flags, 0); }
    const posix_spawn_file_actions_t* get() const { return &actions_; }

private:
    posix_spawn_file_actions_t actions_;
};

pid_t spawn(const std::vector<std::string>& argv, const FileActions& actions) {
    if (argv.empty()) throw std::invalid_argument("empty command line");
    std::vector<char*> arguments;
    for (const auto& argument : argv) arguments.push_back(const_cast<char*>(argument.c_str()));
    arguments.push_back(nullptr);
    pid_t pid = -1;
    if (const int error = ::posix_spawn(&pid, argv[0].c_str(), actions.get(), nullptr, arguments.data(), environ))
        throw std::runtime_error(argv[0] + ": " + std::strerror(error));
    return pid;
}

// Kills and reaps the child unless it was already reaped.
class Reaper {
public:
    explicit Reaper(pid_t pid) : pid_(pid) {}
    ~Reaper() {
        if (pid_ > 0) {
            ::kill(pid_, SIGKILL);
            ::waitpid(pid_, nullptr, 0);
        }
    }
    Reaper(const Reaper&) = delete;
    Reaper& operator=(const Reaper&) = delete;

    // Returns the wait status once the child has ended, or nothing after the deadline.
    bool wait_until(Clock::time_point deadline, int& status) {
        for (;;) {
            if (::waitpid(pid_, &status, WNOHANG) == pid_) {
                pid_ = -1;
                return true;
            }
            if (Clock::now() >= deadline) return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    }

private:
    pid_t pid_;
};

// Appends what is available; returns false at end of file.
bool drain(const Fd& fd, std::string& into) {
    std::array<char, 4096> buffer;
    const ssize_t count = ::read(fd.get(), buffer.data(), buffer.size());
    if (count > 0) into.append(buffer.data(), static_cast<std::size_t>(count));
    return count > 0 || (count < 0 && (errno == EINTR || errno == EAGAIN));
}

}  // namespace

ProcessResult run_process(const std::vector<std::string>& argv, std::string_view input,
                          std::chrono::milliseconds timeout) {
    Pipe in = make_pipe(), out = make_pipe(), err = make_pipe();
    FileActions actions;
    actions.redirect(STDIN_FILENO, in.read);
    actions.redirect(STDOUT_FILENO, out.write);
    actions.redirect(STDERR_FILENO, err.write);
    Reaper child(spawn(argv, actions));
    in.read.reset();
    out.write.reset();
    err.write.reset();
    ::fcntl(in.write.get(), F_SETFL, O_NONBLOCK);

    const auto deadline = Clock::now() + timeout;
    const auto timed_out = [&] { return std::runtime_error(argv[0] + ": timed out"); };
    ProcessResult result;
    if (input.empty()) in.write.reset();
    while (out.read || err.read || in.write) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
        if (left <= 0) throw timed_out();
        std::array<pollfd, 3> fds{{{out.read.get(), POLLIN, 0}, {err.read.get(), POLLIN, 0}, {in.write.get(), POLLOUT, 0}}};
        if (::poll(fds.data(), fds.size(), static_cast<int>(left)) < 0 && errno != EINTR)
            throw std::runtime_error("poll: " + std::string(std::strerror(errno)));
        if (fds[0].revents && !drain(out.read, result.out)) out.read.reset();
        if (fds[1].revents && !drain(err.read, result.err)) err.read.reset();
        if (fds[2].revents) {
            // SIGPIPE is expected to be ignored by the program; EPIPE just ends the write.
            const ssize_t count = ::write(in.write.get(), input.data(), input.size());
            if (count > 0) input.remove_prefix(static_cast<std::size_t>(count));
            if (input.empty() || (count < 0 && errno != EINTR && errno != EAGAIN)) in.write.reset();
        }
    }
    int status = 0;
    if (!child.wait_until(deadline, status)) throw timed_out();
    result.exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return result;
}

ChildProcess::ChildProcess(const std::vector<std::string>& argv) {
    Pipe in = make_pipe(), out = make_pipe();
    FileActions actions;
    actions.redirect(STDIN_FILENO, in.read);
    actions.redirect(STDOUT_FILENO, out.write);
    actions.discard(STDERR_FILENO, O_WRONLY);
    pid_ = spawn(argv, actions);
    in_ = std::move(in.write);
    out_ = std::move(out.read);
}

ChildProcess::~ChildProcess() {
    if (pid_ <= 0) return;
    in_.reset();  // end of input asks the child to leave; the only way to reach one running as another user
    const bool signalled = ::kill(pid_, SIGTERM) == 0;
    const auto deadline = Clock::now() + std::chrono::seconds(3);
    while (::waitpid(pid_, nullptr, WNOHANG) == 0) {
        if (Clock::now() >= deadline) {
            if (signalled && ::kill(pid_, SIGKILL) == 0) ::waitpid(pid_, nullptr, 0);
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
}

bool ChildProcess::running() {
    if (pid_ > 0 && ::waitpid(pid_, nullptr, WNOHANG) != 0) pid_ = -1;
    return pid_ > 0;
}

}  // namespace cpcoach
