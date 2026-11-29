#include "core/json.hpp"

namespace cpcoach {

std::string dumps(const Json& value) {
    return value.dump(-1, ' ', false, Json::error_handler_t::replace);
}

std::optional<Json> parse_json(std::string_view text) {
    Json value = Json::parse(text, nullptr, false);
    if (value.is_discarded()) return std::nullopt;
    return std::optional<Json>(std::move(value));
}

const Json* find_value(const Json& object, std::string_view key) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(std::string(key));  // nlohmann 3.10 has no string_view lookup
    if (found == object.end() || found->is_null()) return nullptr;
    return &*found;
}

}  // namespace cpcoach
