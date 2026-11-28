#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cpcoach {

struct Url {
    std::string scheme;    // lower case, without the colon
    std::string netloc;    // as written: [user[:password]@]host[:port]
    std::string username;  // empty when there is none
    std::string host;      // lower case, without port or brackets
    std::string path;
    std::string query;     // without the question mark
};

// Splits a URL into its parts. Nothing is returned when the host has unbalanced brackets.
std::optional<Url> parse_url(std::string_view text);

// Decoded values of `key` in a query string. Empty values are left out.
std::vector<std::string> query_values(std::string_view query, std::string_view key);

// True when visiting this address counts as using an AI service.
bool is_ai_url(std::string_view url);

// The registrable domain a visit is grouped under in the session report.
std::string history_domain(std::string_view url);

// Browser name for a history source label such as "Chromium: /home/u/.config/BraveSoftware/...".
std::string browser_family(std::string_view browser);

}  // namespace cpcoach
