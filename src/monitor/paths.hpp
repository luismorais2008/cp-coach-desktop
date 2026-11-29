#pragma once

#include <filesystem>

namespace cpcoach {

// The user's home directory: $HOME, or the password database without it.
std::filesystem::path home_directory();

// Where a monitor and the windows that use it find each other. There is one
// monitor per app folder, so the names carry a hash of that folder.
struct MonitorPaths {
    std::filesystem::path lock;     // held by the running monitor
    std::filesystem::path address;  // {"url": ..., "pid": ...} while it is serving
    std::filesystem::path log;      // its output when a window started it
};

// Creates ~/.local/share/cp-coach (private to the user) if needed.
MonitorPaths monitor_paths(const std::filesystem::path& home, const std::filesystem::path& root);

}  // namespace cpcoach
