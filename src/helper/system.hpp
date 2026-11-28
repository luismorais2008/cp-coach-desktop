#pragma once

#include <sys/types.h>

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace cpcoach::helper {

// Numeric addresses of a host name; empty when it does not resolve.
std::vector<std::string> resolve_host(const std::string& host);
double unix_time();

// Everything outside the process that the helper touches. The defaults are
// the real system; tests point it at a scratch directory, a fake nft and a
// fake resolver. Nothing here is ever taken from the command line or the
// environment.
struct System {
    std::filesystem::path prefix;  // prepended to every absolute path below
    uid_t owner = 0;               // who must own the files and folders the helper trusts
    gid_t group = 0;
    std::filesystem::path nft = "/usr/sbin/nft";
    std::function<std::vector<std::string>(const std::string&)> resolve = resolve_host;
    std::function<double()> now = unix_time;

    std::filesystem::path at(std::string_view absolute) const {
        const std::filesystem::path path(absolute);
        return prefix.empty() ? path : prefix / path.relative_path();
    }
    std::filesystem::path hosts() const { return at("/etc/hosts"); }
    std::filesystem::path lock() const { return at("/run/cp-coach-hosts.lock"); }
    std::filesystem::path strict_state() const { return at("/run/cp-coach-strict.json"); }
    std::filesystem::path policy_state() const { return at("/var/lib/cp-coach/browser-policies.json"); }
    std::filesystem::path restriction_state() const { return at("/var/lib/cp-coach/restriction.json"); }
    std::filesystem::path journal() const { return at("/var/lib/cp-coach/emergency-journal.json"); }
};

}  // namespace cpcoach::helper
