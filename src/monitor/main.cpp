// cp-coach-monitor: the background process behind the CP Coach window.
// It serves the page on 127.0.0.1, runs the AI-control session and the sync,
// and leaves a few seconds after the last window closes with no session running.

#include "monitor/http_api.hpp"
#include "monitor/paths.hpp"
#include "sys/fd.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <charconv>
#include <csignal>
#include <iostream>
#include <thread>

namespace {

namespace fs = std::filesystem;
using namespace cpcoach;
using namespace std::chrono_literals;

std::atomic<bool> interrupted = false;

struct Options {
    fs::path root;
    int port = 0;
};

Options parse(int argc, char** argv) {
    Options options;
    std::error_code error;
    options.root = fs::read_symlink("/proc/self/exe", error).parent_path();
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--monitor") continue;  // accepted so the launcher's command line stays the same
        if (i + 1 >= argc) throw std::runtime_error("Uso: cp-coach-monitor [--root PASTA] [--port PORTA]");
        const std::string_view value = argv[++i];
        if (argument == "--root") {
            options.root = fs::canonical(value);
        } else if (argument == "--port") {
            const auto [end, bad] = std::from_chars(value.data(), value.data() + value.size(), options.port);
            if (bad != std::errc() || end != value.data() + value.size() || options.port < 0 || options.port > 65535)
                throw std::runtime_error("Porta inválida.");
        } else {
            throw std::runtime_error("Uso: cp-coach-monitor [--root PASTA] [--port PORTA]");
        }
    }
    return options;
}

// Removes the address file when the monitor leaves, however it leaves.
class AddressFile {
public:
    AddressFile(fs::path path, int port) : path_(std::move(path)) {
        write_private(path_, dumps(Json{{"url", "http://localhost:" + std::to_string(port) + "/"}, {"pid", ::getpid()}}));
    }
    ~AddressFile() {
        std::error_code ignored;
        fs::remove(path_, ignored);
    }
    AddressFile(const AddressFile&) = delete;
    AddressFile& operator=(const AddressFile&) = delete;

private:
    fs::path path_;
};

int run(const Options& options) {
    Environment environment = user_environment(options.root);

    // One monitor per app folder: the window finds it through the address file next to this lock.
    const MonitorPaths paths = monitor_paths(environment.home, options.root);
    const Fd lock(::open(paths.lock.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600));
    if (!lock) throw std::system_error(errno, std::generic_category(), "lock");
    if (::flock(lock.get(), LOCK_EX | LOCK_NB) != 0) return 0;  // already running

    try {
        if (keep_first_run_copy(options.root)) std::cout << "Cópia dos dados em backups/antes-do-cpp" << std::endl;
    } catch (const fs::filesystem_error& error) {
        throw std::runtime_error(std::string("Não foi possível guardar a cópia inicial dos dados; nada foi alterado: ") + error.what());
    }
    DataFile data(environment.data_file());
    Blocker blocker(environment);
    Sync sync(data, &blocker, environment.config);
    HttpApi api(options.root, data, blocker, &sync);
    const int port = api.bind(options.port);
    const AddressFile address(paths.address, port);
    std::cout << "CP Coach em http://localhost:" << port << "/" << std::endl;

    {
        std::jthread server([&] { api.serve(); });
        std::jthread syncing([&](std::stop_token stop) { sync.run(stop); });
        std::jthread monitoring([&](std::stop_token stop) { blocker.run(stop); });
        auto idle = std::chrono::steady_clock::now();
        while (!interrupted) {
            std::this_thread::sleep_for(1s);
            if (blocker.busy())
                idle = std::chrono::steady_clock::now();
            else if (std::chrono::steady_clock::now() - idle > 8s)
                break;
        }
        api.stop();
    }  // the threads are asked to stop and joined here
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    std::signal(SIGPIPE, SIG_IGN);
    for (const int signal_number : {SIGINT, SIGTERM}) std::signal(signal_number, [](int) { interrupted = true; });
    try {
        return run(parse(argc, argv));
    } catch (const std::exception& error) {
        std::cerr << "cp-coach-monitor: " << error.what() << '\n';
        return 1;
    }
}
