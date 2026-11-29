#pragma once

#include "helper/system.hpp"

#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>

namespace cpcoach::helper {

inline constexpr std::string_view kUsage =
    "Uso: cp-coach-hosts-helper apply|apply-strict|refresh|remove|finish|interrupt|journal|watch|status|strict-status";

struct Invocation {
    std::string verb;
    std::string caller;  // SUDO_UID or PKEXEC_UID: the user who asked
    int input = 0;       // file descriptor the JSON request is read from
};

// Carries out one verb and prints its JSON answer on `out`. Throws on any
// failure; the message is what the user gets to read.
void run(const System& system, const Invocation& invocation, std::ostream& out);

}  // namespace cpcoach::helper
