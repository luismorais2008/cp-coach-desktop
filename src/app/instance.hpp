#pragma once

#include "sys/fd.hpp"

#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>

namespace cpcoach {

// What a second launch hands to the window that is already open, so the
// desktop lets that window come to the front: DESKTOP_STARTUP_ID (X11) and
// XDG_ACTIVATION_TOKEN (Wayland), as found in the second launch's environment.
using Activation = std::map<std::string, std::string>;

// The private directory for the window's lock and socket: $XDG_RUNTIME_DIR,
// /run/user/<uid>, or ~/.cache/cp-coach/runtime. Throws if it is not a
// directory owned by the user and closed to everyone else.
std::filesystem::path runtime_directory(const std::filesystem::path& home);

// One CP Coach window per user. The first launch holds a lock and listens on a
// Unix socket; a later launch sends its activation data there and leaves.
// The socket protocol is one line of JSON answered by "ok\n".
class WindowInstance {
public:
    explicit WindowInstance(const std::filesystem::path& runtime);
    ~WindowInstance();
    WindowInstance(const WindowInstance&) = delete;
    WindowInstance& operator=(const WindowInstance&) = delete;

    // True if this process is now the window; false if another window was told to show itself.
    // Throws when a window holds the lock but does not answer.
    bool acquire();

    // Asks the existing window, if any, to show itself.
    bool notify() const;

    // `callback` runs on the listening thread for every later launch, and at once
    // if one already arrived.
    void on_activate(std::function<void(const Activation&)> callback);

private:
    void serve(std::stop_token stop);
    void answer(int client);

    std::filesystem::path socket_path_;
    Fd lock_;
    Fd listener_;
    std::mutex mutex_;
    std::function<void(const Activation&)> callback_;
    Activation pending_;
    bool has_pending_ = false;
    std::jthread thread_;  // last: joined before the rest goes away
};

}  // namespace cpcoach
