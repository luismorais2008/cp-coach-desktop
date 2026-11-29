#pragma once

#include "monitor/environment.hpp"
#include "sys/fd.hpp"

#include <array>
#include <chrono>
#include <optional>
#include <set>
#include <vector>

namespace cpcoach {

// Notices changes to what a session relies on: /etc/hosts, the browser policy
// files, the strict-session state and, through the helper, the firewall rules.
class NetworkWatcher {
public:
    explicit NetworkWatcher(const Environment& environment);

    // Waits up to `timeout` and tells whether anything changed since the last call.
    bool wait(std::chrono::milliseconds timeout);

private:
    using Signature = std::optional<std::array<std::int64_t, 8>>;  // identity, times, size, mode and owner of a file
    std::vector<Signature> signature() const;

    const Environment& environment_;
    std::vector<std::filesystem::path> paths_;
    std::vector<Signature> previous_;
    Fd inotify_;
    std::set<std::filesystem::path> watched_;
    std::unique_ptr<ChildProcess> firewall_;
    double firewall_retry_ = 0;
};

}  // namespace cpcoach
