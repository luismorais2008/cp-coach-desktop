// cp-coach-hosts-helper: the only part of CP Coach that runs as root.
// Installed root-owned and reached through a fixed sudoers rule or pkexec.
#include "helper/helper.hpp"

#include <csignal>
#include <cstdlib>
#include <exception>
#include <iostream>

int main(int argc, char** argv) {
    using namespace cpcoach::helper;
    std::signal(SIGPIPE, SIG_IGN);
    try {
        if (argc != 2) throw std::runtime_error(std::string(kUsage));
        const auto env = [](const char* name) {
            const char* value = std::getenv(name);
            return std::string(value ? value : "");
        };
        Invocation invocation{argv[1], env("SUDO_UID"), STDIN_FILENO};
        if (invocation.caller.empty()) invocation.caller = env("PKEXEC_UID");
        run(System{}, invocation, std::cout);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
