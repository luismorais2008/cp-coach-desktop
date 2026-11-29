// cp-coach: opens the CP Coach window. The work behind it is done by
// cp-coach-monitor, which this program starts when it is not running and
// which stays after the window closes while a session is in progress.

#include "app/browser.hpp"
#include "app/instance.hpp"
#include "app/monitor_client.hpp"
#include "app/window.hpp"
#include "helper/files.hpp"

#include <charconv>
#include <csignal>
#include <iostream>
#include <optional>

namespace {

namespace fs = std::filesystem;
using namespace cpcoach;

constexpr const char* kUsage = "Uso: cp-coach [--browser] [--serve-only] [--resume-only] [--port PORTA] [--root PASTA]";

struct Options {
    bool browser = false;      // use a browser window, not the Qt one
    bool serve_only = false;   // only make sure the monitor runs, and print its address
    bool resume_only = false;  // at login: show an open window, or restart the monitor of an unfinished session
    int port = 0;
    fs::path root;     // the app folder: the page and the user's data
    fs::path monitor;  // cp-coach-monitor, installed next to this program
};

Options parse(int argc, char** argv) {
    Options options;
    const fs::path here = fs::read_symlink("/proc/self/exe").parent_path();
    options.monitor = here / "cp-coach-monitor";
    // Installed, the programs sit in the app folder; in a build tree, one level below it.
    options.root = fs::exists(here / "cp-tools.html") ? here : here.parent_path();
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument = argv[i];
        if (argument == "--browser") {
            options.browser = true;
        } else if (argument == "--serve-only") {
            options.serve_only = true;
        } else if (argument == "--resume-only") {
            options.resume_only = true;
        } else if ((argument == "--port" || argument == "--root") && i + 1 < argc) {
            const std::string_view value = argv[++i];
            if (argument == "--root") {
                options.root = fs::canonical(value);
            } else if (std::from_chars(value.data(), value.data() + value.size(), options.port).ptr != value.data() + value.size() ||
                       options.port < 0 || options.port > 65535) {
                throw std::runtime_error("Porta inválida.");
            }
        } else {
            throw std::runtime_error(kUsage);
        }
    }
    return options;
}

bool session_in_progress(const fs::path& root) {
    const auto text = helper::read_file(root / "cp-coach-blocker.json");
    const auto state = text ? parse_json(*text) : std::nullopt;
    return state && state->is_object() && state->contains("current") && !(*state)["current"].is_null();
}

void wait_for_interrupt() {
    sigset_t signals;
    sigemptyset(&signals);
    sigaddset(&signals, SIGINT);
    sigaddset(&signals, SIGTERM);
    sigprocmask(SIG_BLOCK, &signals, nullptr);
    int received = 0;
    sigwait(&signals, &received);
}

int launch(const Options& options, WindowInstance* instance, int argc, char** argv) {
    if (options.resume_only && !session_in_progress(options.root)) return 0;
    const MonitorPaths paths = monitor_paths(home_directory(), options.root);
    const MonitorClient monitor = ensure_monitor(paths, {options.monitor, options.root, options.port});
    std::cout << "CP Coach em " << monitor.url() << std::endl;
    if (options.resume_only) return 0;

    if (!options.browser && !options.serve_only) {
        try {
            return run_window(argc, argv, monitor, instance, options.root);
        } catch (const WindowUnavailable& error) {
            std::cout << "Janela nativa indisponível; a abrir navegador: " << error.what() << std::endl;
        }
    }
    if (!options.serve_only) {
        if (find_program("wmctrl").empty()) throw std::runtime_error("Instala wmctrl para levantar a janela do navegador, ou usa --serve-only.");
        open_browser_window(monitor.url());
        if (instance) instance->on_activate([url = monitor.url()](const Activation&) { activate_browser_window(url); });
    }
    std::cout << "Ctrl+C fecha este lançador; uma sessão ativa continua no monitor." << std::endl;
    wait_for_interrupt();  // the monitor stays while this process, its client, is alive
    return 0;
}

int run(int argc, char** argv) {
    const Options options = parse(argc, argv);
    if (options.serve_only) return launch(options, nullptr, argc, argv);
    WindowInstance instance(runtime_directory(home_directory()));
    if (options.resume_only) return instance.notify() ? 0 : launch(options, nullptr, argc, argv);
    if (!instance.acquire()) return 0;  // the window that is already open came to the front
    return launch(options, &instance, argc, argv);
}

}  // namespace

int main(int argc, char** argv) {
    if (is_display_probe(argc, argv)) return probe_display(argc, argv);
    std::signal(SIGPIPE, SIG_IGN);
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        std::cerr << "cp-coach: " << error.what() << '\n';
        return 1;
    }
}
