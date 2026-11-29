#pragma once

#include <span>
#include <string>
#include <string_view>
#include <vector>

// The lists of hosts that the blocker, the history scan and the root helper share.
namespace cpcoach::domains {

using List = std::span<const std::string_view>;

struct PathRule {
    std::string_view host;
    std::string_view prefix;
};

// True when `host` is `domain` or one of its subdomains.
bool within(std::string_view host, std::string_view domain);

// Every AI host, each with its "www." form, sorted.
const std::vector<std::string>& ai_domains();
// ai_domains() without the hosts in non_chat(): what goes into /etc/hosts.
const std::vector<std::string>& blocked_domains();

List non_chat();
List google_search();
List google_ai_paths();
List duck_aliases();
List duck_search_hosts();
List firefox_duck_hosts();
List default_allowed();
// Search engines whose AI lives under a path prefix of the normal site.
const std::vector<PathRule>& extra_ai_paths();

}  // namespace cpcoach::domains
