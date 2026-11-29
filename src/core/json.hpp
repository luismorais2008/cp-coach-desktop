#pragma once

#include <nlohmann/json.hpp>

#include <optional>
#include <string>
#include <string_view>

namespace cpcoach {

// Objects keep the key order of the file they were read from, so a value that
// is loaded and saved again does not change.
using Json = nlohmann::ordered_json;

// Compact text with non-ASCII characters left as they are: the form used for
// every file and for every comparison between two values.
std::string dumps(const Json& value);

// Parsed value, or nothing when the text is not valid JSON.
std::optional<Json> parse_json(std::string_view text);

// The value under `key` when `object` is an object that has it and it is not null.
const Json* find_value(const Json& object, std::string_view key);

}  // namespace cpcoach
