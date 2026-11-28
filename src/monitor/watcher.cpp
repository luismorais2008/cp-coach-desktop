#include "monitor/watcher.hpp"

#include "helper/policies.hpp"

#include <poll.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <thread>

namespace cpcoach {

namespace fs = std::filesystem;

NetworkWatcher::NetworkWatcher(const Environment& environment) : environment_(environment), inotify_(::inotify_init1(IN_NONBLOCK | IN_CLOEXEC)) {
    paths_ = {environment.system.hosts(), environment.system.strict_state()};
    for (const auto& target : helper::policy_targets(environment.system)) paths_.push_back(target.path);
    previous_ = signature();
}

std::vector<NetworkWatcher::Signature> NetworkWatcher::signature() const {
    std::vector<Signature> result;
    for (const fs::path& path : paths_) {
        struct stat info {};
        if (::stat(path.c_str(), &info) != 0) {
            result.emplace_back();
            continue;
        }
        const auto nanoseconds = [](const timespec& time) { return static_cast<std::int64_t>(time.tv_sec) * 1'000'000'000 + time.tv_nsec; };
        result.push_back(std::array<std::int64_t, 8>{static_cast<std::int64_t>(info.st_ino), nanoseconds(info.st_mtim), nanoseconds(info.st_ctim),
                                                     info.st_size, info.st_mode, info.st_uid, info.st_gid, static_cast<std::int64_t>(info.st_dev)});
    }
    return result;
}

bool NetworkWatcher::wait(std::chrono::milliseconds timeout) {
    if (firewall_ && !firewall_->running()) firewall_.reset();
    std::error_code error;
    if (!firewall_ && environment_.monotonic() >= firewall_retry_ && fs::exists(environment_.system.strict_state(), error) &&
        environment_.helper->available(Elevation::sudo)) {
        firewall_retry_ = environment_.monotonic() + 5;
        try {
            firewall_ = environment_.helper->watch();
        } catch (const std::exception&) {
        }
    }
    // Folders are watched, not files: replacing a file gives it a new inode.
    if (inotify_)
        for (const fs::path& path : paths_) {
            const fs::path folder = path.parent_path();
            const std::uint32_t events = IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE | IN_MOVE | IN_CREATE | IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF;
            if (!watched_.contains(folder) && fs::is_directory(folder, error) && ::inotify_add_watch(inotify_.get(), folder.c_str(), events) >= 0)
                watched_.insert(folder);
        }

    std::vector<pollfd> fds;
    if (inotify_) fds.push_back({inotify_.get(), POLLIN, 0});
    if (firewall_) fds.push_back({firewall_->stdout_fd(), POLLIN, 0});
    bool firewall_changed = false;
    if (fds.empty()) {
        std::this_thread::sleep_for(timeout);
    } else if (::poll(fds.data(), fds.size(), static_cast<int>(timeout.count())) > 0) {
        std::array<char, 65536> buffer;
        for (const pollfd& fd : fds) {
            if (!fd.revents) continue;
            if (firewall_ && fd.fd == firewall_->stdout_fd())
                firewall_changed = ::read(fd.fd, buffer.data(), buffer.size()) > 0;
            else
                while (::read(fd.fd, buffer.data(), buffer.size()) > 0) {
                }
        }
    }
    auto current = signature();
    const bool changed = current != previous_;
    previous_ = std::move(current);
    return changed || firewall_changed;
}

}  // namespace cpcoach
