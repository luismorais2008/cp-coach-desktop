#pragma once

#include "core/json.hpp"

#include <optional>
#include <string>
#include <vector>

namespace cpcoach {

enum class Browser { chrome, firefox };

inline constexpr std::string_view kGoogleWebName = "Google Web (CP Coach)";
inline constexpr std::string_view kGoogleWebSearch = "https://www.google.com/search?q={searchTerms}&udm=14";

// The managed policy written for one browser family. Settings already in
// `original` that CP Coach does not manage are kept. With `allowed`, the
// browser may only open those hosts (strict session); without it, only the AI
// sites and the AI features of search engines are blocked.
Json browser_policy(Browser browser, Json original = Json::object(),
                    const std::optional<std::vector<std::string>>& allowed = std::nullopt);

// True when every setting of `expected` is present with the same value in `actual`.
bool policy_includes(const Json& actual, const Json& expected);

}  // namespace cpcoach
