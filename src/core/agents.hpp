#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace cpcoach {

// Name of the AI agent or AI desktop app that a process is, if it is one.
//   executable: target of /proc/<pid>/exe, empty when unreadable
//   argv:       the process command line
//   appimage:   value of $APPIMAGE in the process environment, empty when unset
std::optional<std::string> match_agent(std::string_view executable, std::span<const std::string> argv,
                                       std::string_view appimage = {});

}  // namespace cpcoach
