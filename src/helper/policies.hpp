#pragma once

#include "helper/policy.hpp"
#include "helper/system.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cpcoach::helper {

struct PolicyTarget {
    std::filesystem::path path;
    Browser browser;
};

// The managed-policy files of the browsers that are (or may be) installed.
std::vector<PolicyTarget> policy_targets(const System& system);

// Writes the CP Coach policy into every target. What each file held before
// is saved first, so that restore_policies() can put it back.
void apply_policies(const System& system, const std::optional<std::vector<std::string>>& allowed);
void restore_policies(const System& system);

// True when every target currently holds the expected policy.
bool policies_active(const System& system, const std::optional<std::vector<std::string>>& allowed = std::nullopt);

}  // namespace cpcoach::helper
