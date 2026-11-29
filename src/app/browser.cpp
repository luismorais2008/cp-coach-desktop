#include "app/browser.hpp"

#include "core/text.hpp"
#include "sys/process.hpp"

#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <thread>
#include <vector>

extern char** environ;

namespace cpcoach {

namespace {

constexpr const char* kWindowTitle = "CP Coach — CP Tools";

// Starts a program that keeps running on its own (a browser); output discarded.
void start(const std::vector<std::string>& argv) {
    std::vector<char*> arguments;
    for (const std::string& argument : argv) arguments.push_back(const_cast<char*>(argument.c_str()));
    arguments.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    for (const int fd : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) posix_spawn_file_actions_addopen(&actions, fd, "/dev/null", O_RDWR, 0);
    pid_t pid = 0;
    const int error = ::posix_spawn(&pid, arguments[0], &actions, nullptr, arguments.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    if (error != 0) throw std::runtime_error("Não foi possível executar " + argv[0]);
    std::thread([pid] { ::waitpid(pid, nullptr, 0); }).detach();
}

}  // namespace

std::string find_program(const std::string& program) {
    const char* path = std::getenv("PATH");
    std::istringstream folders(path ? path : "/usr/local/bin:/usr/bin:/bin");
    for (std::string folder; std::getline(folders, folder, ':');) {
        const auto candidate = std::filesystem::path(folder.empty() ? "." : folder) / program;
        if (::access(candidate.c_str(), X_OK) == 0 && std::filesystem::is_regular_file(candidate)) return candidate.string();
    }
    return {};
}

void open_externally(const std::string& url) {
    const std::string opener = find_program("xdg-open");
    if (opener.empty()) throw std::runtime_error("xdg-open não está instalado.");
    start({opener, url});
}

void open_browser_window(const std::string& url) {
    for (const char* name : {"chromium", "chromium-browser", "google-chrome", "brave-browser", "brave"}) {
        if (const std::string browser = find_program(name); !browser.empty())
            return start({browser, "--no-first-run", "--no-default-browser-check", "--app=" + url});
    }
    open_externally(url);
}

void activate_browser_window(const std::string& url) {
    using namespace std::chrono_literals;
    const std::string wmctrl = find_program("wmctrl");
    for (int attempt = 0; !wmctrl.empty() && attempt < 50; ++attempt) {
        if (run_process({wmctrl, "-a", kWindowTitle}, {}, 2s).exit_code == 0) return;
        std::this_thread::sleep_for(100ms);
    }
    open_browser_window(url);
}

std::string download_name(const std::string& name) {
    std::string path = name;
    std::ranges::replace(path, '\\', '/');
    std::string file = path.substr(path.rfind('/') + 1);  // npos + 1 == 0
    std::erase_if(file, [](unsigned char c) { return c < 32; });
    file = std::string(trim(file));
    return file.empty() || file == "." || file == ".." ? "download" : file;
}

}  // namespace cpcoach
