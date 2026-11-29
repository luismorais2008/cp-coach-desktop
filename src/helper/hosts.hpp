#pragma once

#include "helper/system.hpp"

#include <string>
#include <string_view>

namespace cpcoach::helper {

// The block of "0.0.0.0 host" / ":: host" lines added to /etc/hosts.
const std::string& hosts_block();
// `contents` without the CP Coach block and any entry that came from one.
std::string without_block(std::string_view contents);
// A second block that pins noai.duckduckgo.com to its public addresses, so that
// DuckDuckGo without AI keeps working while duckduckgo.com itself is blocked.
std::string noai_block(const System& system);

bool is_ip_address(const std::string& text);
// False for private, loopback, link-local, multicast and reserved ranges.
bool is_public_address(const std::string& text);

}  // namespace cpcoach::helper
