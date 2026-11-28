#pragma once

#include "core/json.hpp"
#include "monitor/paths.hpp"

#include <chrono>
#include <optional>
#include <string>

namespace cpcoach {

// The window's side of the monitor's HTTP API.
class MonitorClient {
public:
    // `url` as written in the address file: "http://localhost:<port>/".
    explicit MonitorClient(std::string url);

    const std::string& url() const { return url_; }

    // GET /blocker/status. Throws std::runtime_error if the monitor does not answer properly.
    Json status(std::chrono::seconds timeout) const;

    // Tells the monitor that process `pid` has a window open; it stays alive while that process does.
    Json foreground(pid_t pid, std::chrono::seconds timeout) const;

    // Records in the running session that the window was closed.
    void background(std::chrono::seconds timeout) const;

private:
    Json request(const char* method, const std::string& path, const std::string& body, std::chrono::seconds timeout) const;

    std::string url_;
    std::string host_;
    int port_ = 0;
};

struct MonitorLaunch {
    std::filesystem::path executable;  // cp-coach-monitor
    std::filesystem::path root;        // the app folder
    int port = 0;                      // 0: any free port
};

// The monitor that is serving `paths`, registered with this process as a client, if there is one.
std::optional<MonitorClient> running_monitor(const MonitorPaths& paths);

// As running_monitor, starting a detached monitor first when none answers.
// Throws std::runtime_error naming the log file if it does not come up.
MonitorClient ensure_monitor(const MonitorPaths& paths, const MonitorLaunch& launch);

}  // namespace cpcoach
