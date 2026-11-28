#pragma once

#include <sys/types.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cpcoach {

// What /proc says about one process of the current user.
struct ProcessRecord {
    pid_t pid = 0;
    pid_t parent = 0;
    std::string start;  // start time in clock ticks: with the pid it names one process for good
    std::string executable;
    std::vector<std::string> argv;
    std::string appimage;

    std::string command_line() const;  // argv joined by spaces, at most 400 bytes
};

// A process the monitor acts on: an AI agent or one of its descendants.
struct TrackedProcess {
    pid_t pid = 0;
    std::string start;
    std::string agent;  // name of the agent whose tree this process belongs to
    std::string command_line;
    bool descendant = false;
};

// Reads a /proc directory. Only processes owned by `uid` are visible, and
// never the calling process itself.
class ProcessTable {
public:
    explicit ProcessTable(std::filesystem::path root = "/proc");
    ProcessTable(std::filesystem::path root, uid_t uid, pid_t self);

    std::optional<ProcessRecord> read(pid_t pid) const;
    std::vector<ProcessRecord> all() const;

    // The record of `pid` as a tracked AI agent, if it is one.
    std::optional<TrackedProcess> agent(pid_t pid) const;
    std::vector<TrackedProcess> agents() const;

    // Every live descendant of `agent`, followed by the agent itself.
    // Empty when the agent is gone or its pid was reused.
    std::vector<TrackedProcess> tree(const TrackedProcess& agent) const;

    // True while the same process (not a later one with the same pid) is running.
    bool alive(const TrackedProcess& process) const;

    // Sends a signal to exactly this process. False when it no longer exists.
    // Throws std::system_error when the signal is refused.
    bool signal(const TrackedProcess& process, int signal_number) const;

    const std::filesystem::path& root() const { return root_; }
    uid_t uid() const { return uid_; }

private:
    std::optional<ProcessRecord> read_unchecked(pid_t pid) const;

    std::filesystem::path root_;
    uid_t uid_;
    pid_t self_;
};

}  // namespace cpcoach
