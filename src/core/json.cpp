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

std::optional<std::string> json_utf8(std::string_view bytes) {
    // JSON starts with two ASCII characters (or one, for a lone digit), so the
    // zero bytes among the first four tell the encoding when there is no mark.
    const auto byte = [&](std::size_t i) { return i < bytes.size() ? static_cast<unsigned char>(bytes[i]) : 0xffu; };
    int width = 1;
    bool big_endian = false;
    if (bytes.starts_with("\xef\xbb\xbf")) return std::string(bytes.substr(3));
    if (bytes.starts_with(std::string_view("\xff\xfe\0\0", 4))) width = 4, bytes.remove_prefix(4);
    else if (bytes.starts_with(std::string_view("\0\0\xfe\xff", 4))) width = 4, big_endian = true, bytes.remove_prefix(4);
    else if (bytes.starts_with("\xff\xfe")) width = 2, bytes.remove_prefix(2);
    else if (bytes.starts_with("\xfe\xff")) width = 2, big_endian = true, bytes.remove_prefix(2);
    else if (bytes.size() >= 4 && byte(0) == 0 && byte(1) == 0) width = 4, big_endian = true;
    else if (bytes.size() >= 4 && byte(1) == 0 && byte(2) == 0 && byte(3) == 0) width = 4;
    else if (bytes.size() >= 2 && byte(0) == 0) width = 2, big_endian = true;
    else if (bytes.size() >= 2 && byte(1) == 0) width = 2;
    if (width == 1) return std::string(bytes);
    if (bytes.size() % static_cast<std::size_t>(width)) return std::nullopt;

    std::string utf8;
    const auto unit = [&](std::size_t at) {
        char32_t value = 0;
        for (int i = 0; i < width; ++i) value |= static_cast<char32_t>(byte(at + static_cast<std::size_t>(big_endian ? width - 1 - i : i))) << (8 * i);
        return value;
    };
    for (std::size_t at = 0; at < bytes.size(); at += static_cast<std::size_t>(width)) {
        char32_t code = unit(at);
        if (width == 2 && code >= 0xd800 && code < 0xdc00) {  // surrogate pair
            if (at + 4 > bytes.size()) return std::nullopt;
            const char32_t low = unit(at += 2);
            if (low < 0xdc00 || low > 0xdfff) return std::nullopt;
            code = 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00);
        } else if ((code >= 0xd800 && code <= 0xdfff) || code > 0x10ffff) {
            return std::nullopt;
        }
        if (code < 0x80) utf8 += static_cast<char>(code);
        else if (code < 0x800) utf8 += {static_cast<char>(0xc0 | (code >> 6)), static_cast<char>(0x80 | (code & 0x3f))};
        else if (code < 0x10000) utf8 += {static_cast<char>(0xe0 | (code >> 12)), static_cast<char>(0x80 | ((code >> 6) & 0x3f)), static_cast<char>(0x80 | (code & 0x3f))};
        else utf8 += {static_cast<char>(0xf0 | (code >> 18)), static_cast<char>(0x80 | ((code >> 12) & 0x3f)), static_cast<char>(0x80 | ((code >> 6) & 0x3f)), static_cast<char>(0x80 | (code & 0x3f))};
    }
    return utf8;
}

const Json* find_value(const Json& object, std::string_view key) {
    if (!object.is_object()) return nullptr;
    const auto found = object.find(std::string(key));  // nlohmann 3.10 has no string_view lookup
    if (found == object.end() || found->is_null()) return nullptr;
    return &*found;
}

}  // namespace cpcoach
