#include "monitor/environment.hpp"

#include "core/text.hpp"

#include <pwd.h>
#include <unistd.h>

#include <cstdlib>

namespace cpcoach {

namespace fs = std::filesystem;

fs::path find_program(std::string_view name) {
    const char* path = std::getenv("PATH");
    for (const std::string_view folder : split(path ? path : "/usr/local/bin:/usr/bin:/bin", ':')) {
        const fs::path candidate = fs::path(folder.empty() ? "." : folder) / name;
        if (::access(candidate.c_str(), X_OK) == 0 && fs::is_regular_file(candidate)) return candidate;
    }
    return {};
}

double monotonic_seconds() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

InstalledHelper::InstalledHelper(fs::path helper) : helper_(std::move(helper)) {}

bool InstalledHelper::installed() const {
    std::error_code error;
    return fs::is_regular_file(helper_, error);
}

bool InstalledHelper::available(Elevation how) const {
    return installed() && !find_program(how == Elevation::sudo ? "sudo" : "pkexec").empty();
}

ProcessResult InstalledHelper::call(Elevation how, std::string_view verb, std::string_view input, std::chrono::milliseconds timeout) {
    std::vector<std::string> command;
    if (how == Elevation::sudo)
        command = {find_program("sudo").string(), "-n", helper_.string(), std::string(verb)};
    else
        command = {find_program("pkexec").string(), helper_.string(), std::string(verb)};
    return run_process(command, input, timeout);
}

std::unique_ptr<ChildProcess> InstalledHelper::watch() {
    return std::make_unique<ChildProcess>(std::vector<std::string>{find_program("sudo").string(), "-n", helper_.string(), "watch"});
}

Environment user_environment(fs::path root) {
    Environment environment;
    environment.root = std::move(root);
    const char* home = std::getenv("HOME");
    if (const passwd* user = (home && *home) ? nullptr : ::getpwuid(::getuid())) home = user->pw_dir;
    environment.home = home ? home : "/";
    const char* config = std::getenv("XDG_CONFIG_HOME");
    environment.config = (config && *config ? fs::path(config) : environment.home / ".config") / "cp-coach";
    return environment;
}

}  // namespace cpcoach
