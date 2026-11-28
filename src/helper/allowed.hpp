#pragma once

#include "core/json.hpp"

#include <string>
#include <vector>

namespace cpcoach {

// Checks the list of hosts a strict session may reach: a JSON array of names
// or one text with a name per line, each optionally starting with "*.".
// Returns the names lower-cased, sorted and without repeats; throws UserError.
std::vector<std::string> validate_allowed(const Json& value);

}  // namespace cpcoach
