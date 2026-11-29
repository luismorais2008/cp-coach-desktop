#pragma once

#include "helper/system.hpp"
#include "monitor/processes.hpp"
#include "sys/process.hpp"

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

namespace cpcoach {

enum class Elevation { sudo, pkexec };

// How the monitor reaches the root helper. The real one runs
// "sudo -n <helper> <verb>" or "pkexec <helper> <verb>"; tests substitute a fake.
class HelperChannel {
public:
    virtual ~HelperChannel() = default;
    virtual bool installed() const = 0;
    virtual bool available(Elevation how) const = 0;  // installed, and sudo or pkexec is on PATH
    // Runs one verb with `input` on its standard input. Throws std::runtime_error
    // when it cannot be started or does not answer in time.
    virtual ProcessResult call(Elevation how, std::string_view verb, std::string_view input, std::chrono::milliseconds timeout) = 0;
    // Starts "watch", which prints a line whenever the firewall rules change.
    virtual std::unique_ptr<ChildProcess> watch() = 0;
};

class InstalledHelper : public HelperChannel {
public:
    explicit InstalledHelper(std::filesystem::path helper = "/usr/local/lib/cp-coach/cp-coach-hosts-helper");
    bool installed() const override;
    bool available(Elevation how) const override;
    ProcessResult call(Elevation how, std::string_view verb, std::string_view input, std::chrono::milliseconds timeout) override;
    std::unique_ptr<ChildProcess> watch() override;

private:
    std::filesystem::path helper_;
};

// Absolute path of a program on $PATH; empty when there is none.
std::filesystem::path find_program(std::string_view name);

double monotonic_seconds();

// Everything outside the monitor that it reads or acts on.
struct Environment {
    std::filesystem::path root;   // the app folder: data files and pages
    std::filesystem::path home;   // whose browser profiles are scanned
    std::filesystem::path config; // the per-user settings folder (sync login)
    helper::System system;        // where /etc/hosts and the policy files are (read only here)
    ProcessTable processes;
    std::shared_ptr<HelperChannel> helper = std::make_shared<InstalledHelper>();
    std::function<double()> now = helper::unix_time;
    std::function<double()> monotonic = monotonic_seconds;

    std::filesystem::path data_file() const { return root / "cp-tools-data.json"; }
    std::filesystem::path blocker_file() const { return root / "cp-coach-blocker.json"; }
};

// The environment of the logged-in user, with the app folder at `root`.
Environment user_environment(std::filesystem::path root);

}  // namespace cpcoach
