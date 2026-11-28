#include "app/monitor_client.hpp"

#include "helper/files.hpp"
#include "sys/fd.hpp"

#include <httplib.h>

#include <fcntl.h>
#include <netinet/in.h>
#include <sys/wait.h>

#include <charconv>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <thread>

namespace cpcoach {

using namespace std::chrono_literals;

MonitorClient::MonitorClient(std::string url) : url_(std::move(url)) {
    // Only ever a loopback address written by the monitor itself.
    static constexpr std::string_view scheme = "http://";
    const std::string_view rest = std::string_view(url_).substr(url_.starts_with(scheme) ? scheme.size() : 0);
    const auto colon = rest.find(':');
    const auto end = rest.find('/');
    if (!url_.starts_with(scheme) || colon == std::string_view::npos || end == std::string_view::npos || colon > end)
        throw std::runtime_error("Endereço do monitor inválido.");
    if (rest.substr(0, colon) != "localhost") throw std::runtime_error("Endereço do monitor inválido.");
    const std::string_view port = rest.substr(colon + 1, end - colon - 1);
    if (std::from_chars(port.data(), port.data() + port.size(), port_).ptr != port.data() + port.size() || port_ <= 0)
        throw std::runtime_error("Endereço do monitor inválido.");
}

Json MonitorClient::request(const char* method, const std::string& path, const std::string& body, std::chrono::seconds timeout) const {
    httplib::Client client("127.0.0.1", port_);  // where the monitor listens; "localhost" could also mean ::1
    client.set_connection_timeout(timeout);
    client.set_read_timeout(timeout);
    client.set_write_timeout(timeout);
    const httplib::Headers headers{{"X-CP-Tools", "1"}};
    const auto reply = std::string_view(method) == "GET" ? client.Get(path.c_str(), headers) : client.Post(path.c_str(), headers, body, "application/json");
    if (!reply || reply->status != 200) throw std::runtime_error("O monitor não respondeu.");
    auto value = parse_json(reply->body);
    if (!value || !value->is_object()) throw std::runtime_error("Resposta do monitor inválida.");
    return std::move(*value);
}

Json MonitorClient::status(std::chrono::seconds timeout) const { return request("GET", "/blocker/status", "", timeout); }

Json MonitorClient::foreground(pid_t pid, std::chrono::seconds timeout) const {
    return request("POST", "/blocker/foreground", dumps(Json{{"pid", pid}}), timeout);
}

void MonitorClient::background(std::chrono::seconds timeout) const { request("POST", "/blocker/background", "{}", timeout); }

std::optional<uid_t> loopback_listener_owner(int port) {
    // /proc/net/tcp: sl, local address, remote address, state, queues, timer, retransmits, uid, ...
    std::ifstream sockets("/proc/net/tcp");
    char local[32];
    // The address is printed as the machine holds it in memory: 0100007F on little-endian machines.
    std::snprintf(local, sizeof local, "%08X:%04X", static_cast<unsigned>(htonl(INADDR_LOOPBACK)), static_cast<unsigned>(port));
    for (std::string line; std::getline(sockets, line);) {
        std::istringstream fields(line);
        std::string sl, address, remote, state, queues, timer, retransmits;
        unsigned long uid = 0;
        if (fields >> sl >> address >> remote >> state >> queues >> timer >> retransmits >> uid && address == local && state == "0A")
            return static_cast<uid_t>(uid);
    }
    return std::nullopt;
}

std::optional<MonitorClient> running_monitor(const MonitorPaths& paths) {
    try {
        const auto text = helper::read_file(paths.address);
        const auto address = text ? parse_json(*text) : std::nullopt;
        if (!address || !address->is_object() || !address->contains("url") || !(*address)["url"].is_string()) return std::nullopt;
        MonitorClient client((*address)["url"].get<std::string>());
        // A monitor that crashed leaves its address behind, and the port may since belong to someone else.
        if (loopback_listener_owner(client.port()) != ::getuid()) return std::nullopt;
        client.foreground(::getpid(), 2s);
        return client;
    } catch (const std::exception&) {
        return std::nullopt;  // no monitor, or one that is on its way out
    }
}

namespace {

// Starts the monitor in a session of its own, as a grandchild, so that it
// outlives the window and is never left for this process to reap.
void spawn_detached(const MonitorLaunch& launch, const std::filesystem::path& log_path) {
    const std::string port = std::to_string(launch.port);
    const std::string executable = launch.executable.string(), root = launch.root.string();
    const char* const argv[] = {executable.c_str(), "--root", root.c_str(), "--port", port.c_str(), nullptr};
    const Fd log(::open(log_path.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600));
    const Fd null(::open("/dev/null", O_RDONLY | O_CLOEXEC));
    if (!log || !null) throw std::runtime_error("Não foi possível abrir " + log_path.string());

    const pid_t child = ::fork();
    if (child < 0) throw std::runtime_error("Não foi possível iniciar o monitor.");
    if (child == 0) {  // only async-signal-safe calls from here on
        ::setsid();
        if (::fork() != 0) ::_exit(0);
        ::dup2(null.get(), STDIN_FILENO);
        ::dup2(log.get(), STDOUT_FILENO);
        ::dup2(log.get(), STDERR_FILENO);
        ::execv(argv[0], const_cast<char* const*>(argv));
        ::_exit(127);
    }
    ::waitpid(child, nullptr, 0);
}

}  // namespace

MonitorClient ensure_monitor(const MonitorPaths& paths, const MonitorLaunch& launch) {
    if (auto client = running_monitor(paths)) return std::move(*client);
    spawn_detached(launch, paths.log);
    for (int attempt = 0; attempt < 100; ++attempt) {
        if (auto client = running_monitor(paths)) return std::move(*client);
        std::this_thread::sleep_for(100ms);
    }
    throw std::runtime_error("O monitor não iniciou. Consulta " + paths.log.string());
}

}  // namespace cpcoach
