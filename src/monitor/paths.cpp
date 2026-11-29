#include "monitor/paths.hpp"

#include "sys/hash.hpp"

#include <pwd.h>
#include <unistd.h>

#include <cstdlib>

namespace cpcoach {

namespace fs = std::filesystem;

fs::path home_directory() {
    const char* home = std::getenv("HOME");
    if (const passwd* user = (home && *home) ? nullptr : ::getpwuid(::getuid())) home = user->pw_dir;
    return home ? home : "/";
}

MonitorPaths monitor_paths(const fs::path& home, const fs::path& root) {
    const fs::path storage = home / ".local/share/cp-coach";
    fs::create_directories(storage);
    fs::permissions(storage, fs::perms::owner_all);
    const std::string name = "monitor-" + sha256_hex(root.string()).substr(0, 16);
    return {storage / (name + ".lock"), storage / (name + ".json"), storage / (name + ".log")};
}

}  // namespace cpcoach
