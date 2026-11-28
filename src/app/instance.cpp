#include "app/instance.hpp"

#include "core/json.hpp"

#include <fcntl.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <system_error>

namespace cpcoach {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

constexpr std::size_t kMaxMessage = 4096;
constexpr std::size_t kMaxValue = 1024;

std::system_error os_error(const char* what) { return {errno, std::generic_category(), what}; }

sockaddr_un address_of(const fs::path& path) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.native().size() >= sizeof address.sun_path) throw std::runtime_error("Caminho do socket demasiado longo.");
    std::memcpy(address.sun_path, path.c_str(), path.native().size());
    return address;
}

void set_timeout(int socket, std::chrono::milliseconds timeout) {
    const timeval value{static_cast<time_t>(timeout.count() / 1000), static_cast<suseconds_t>(timeout.count() % 1000 * 1000)};
    ::setsockopt(socket, SOL_SOCKET, SO_RCVTIMEO, &value, sizeof value);
    ::setsockopt(socket, SOL_SOCKET, SO_SNDTIMEO, &value, sizeof value);
}

bool send_all(int socket, std::string_view data) {
    while (!data.empty()) {
        const ssize_t sent = ::send(socket, data.data(), data.size(), MSG_NOSIGNAL);
        if (sent <= 0) return false;
        data.remove_prefix(static_cast<std::size_t>(sent));
    }
    return true;
}

}  // namespace

fs::path runtime_directory(const fs::path& home) {
    const char* configured = std::getenv("XDG_RUNTIME_DIR");
    fs::path runtime = configured && *configured ? fs::path(configured) : fs::path("/run/user") / std::to_string(::getuid());
    if (!(configured && *configured) && !fs::exists(runtime)) {
        runtime = home / ".cache/cp-coach/runtime";
        fs::create_directories(runtime);
        fs::permissions(runtime, fs::perms::owner_all);
    }
    struct stat info {};
    if (!runtime.is_absolute() || ::lstat(runtime.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != ::getuid() || (info.st_mode & 077))
        throw std::runtime_error("XDG_RUNTIME_DIR tem de ser um diretório privado do teu utilizador.");
    return runtime;
}

WindowInstance::WindowInstance(const fs::path& runtime)
    : socket_path_(runtime / "cp-coach-window.sock"),
      lock_(::open((runtime / "cp-coach-window.lock").c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600)) {
    if (!lock_) throw os_error("cp-coach-window.lock");
}

WindowInstance::~WindowInstance() {
    if (!listener_) return;
    thread_.request_stop();
    thread_.join();
    std::error_code ignored;
    fs::remove(socket_path_, ignored);
}

bool WindowInstance::acquire() {
    for (int attempt = 0; attempt < 50; ++attempt) {
        if (::flock(lock_.get(), LOCK_EX | LOCK_NB) == 0) {
            std::error_code ignored;
            fs::remove(socket_path_, ignored);  // left behind by a window that was killed
            Fd listener(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
            const sockaddr_un address = address_of(socket_path_);
            if (!listener || ::bind(listener.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0 ||
                ::chmod(socket_path_.c_str(), 0600) != 0 || ::listen(listener.get(), 4) != 0)
                throw os_error("cp-coach-window.sock");
            listener_ = std::move(listener);
            thread_ = std::jthread([this](std::stop_token stop) { serve(stop); });
            return true;
        }
        if (errno != EWOULDBLOCK) throw os_error("flock");
        if (notify()) return false;
        std::this_thread::sleep_for(100ms);  // the other window is starting or leaving
    }
    throw std::runtime_error("A janela existente não respondeu. Tenta novamente.");
}

bool WindowInstance::notify() const {
    const Fd client(::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0));
    if (!client) return false;
    set_timeout(client.get(), 1s);
    const sockaddr_un address = address_of(socket_path_);
    if (::connect(client.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) return false;
    Json message = Json::object();
    for (const char* key : {"DESKTOP_STARTUP_ID", "XDG_ACTIVATION_TOKEN"}) {
        const char* value = std::getenv(key);
        message[key] = std::string(value ? value : "").substr(0, kMaxValue);
    }
    if (!send_all(client.get(), dumps(message) + "\n")) return false;
    char reply[16];
    const ssize_t count = ::recv(client.get(), reply, sizeof reply, 0);
    return count == 3 && std::string_view(reply, 3) == "ok\n";
}

void WindowInstance::on_activate(std::function<void(const Activation&)> callback) {
    const std::lock_guard lock(mutex_);
    callback_ = std::move(callback);
    if (has_pending_ && callback_) callback_(pending_);
}

void WindowInstance::serve(std::stop_token stop) {
    while (!stop.stop_requested()) {
        pollfd waiting{listener_.get(), POLLIN, 0};
        if (::poll(&waiting, 1, 200) <= 0) continue;
        const Fd client(::accept4(listener_.get(), nullptr, nullptr, SOCK_CLOEXEC));
        if (client) answer(client.get());
    }
}

void WindowInstance::answer(int client) {
    set_timeout(client, 1s);
    std::string data;
    char buffer[1024];
    while (data.find('\n') == std::string::npos && data.size() <= kMaxMessage) {
        const ssize_t count = ::recv(client, buffer, sizeof buffer, 0);
        if (count <= 0) break;
        data.append(buffer, static_cast<std::size_t>(count));
    }
    if (data.size() > kMaxMessage) return;
    const auto message = parse_json(data);
    if (!message || !message->is_object()) return;
    Activation activation;
    for (const auto& [key, value] : message->items()) {
        if (!value.is_string() || value.get_ref<const std::string&>().size() > kMaxValue) return;
        activation[key] = value.get<std::string>();
    }
    {
        const std::lock_guard lock(mutex_);
        pending_ = activation;
        has_pending_ = true;
        if (callback_) callback_(activation);
    }
    send_all(client, "ok\n");
}

}  // namespace cpcoach
