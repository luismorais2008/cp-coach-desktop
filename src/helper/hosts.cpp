#include "helper/hosts.hpp"

#include "core/domains.hpp"
#include "core/error.hpp"
#include "core/text.hpp"

#include <arpa/inet.h>

#include <array>
#include <set>
#include <sstream>
#include <unordered_set>

namespace cpcoach::helper {
namespace {

constexpr std::string_view kBegin = "# BEGIN cp-coach";
constexpr std::string_view kEnd = "# END cp-coach";
constexpr std::string_view kNoai = "noai.duckduckgo.com";
constexpr std::array<std::string_view, 2> kSinks{"0.0.0.0", "::"};

std::string framed(std::string_view lines) {
    std::string block;
    block.append(kBegin).append("\n").append(lines).append(kEnd).append("\n");
    return block;
}

// Every line a CP Coach block has ever contained, including for the "www." forms.
const std::unordered_set<std::string>& known_entries() {
    static const std::unordered_set<std::string> entries = [] {
        std::unordered_set<std::string> result;
        for (const auto& domain : domains::ai_domains())
            for (const auto sink : kSinks) result.insert(std::string(sink) + ' ' + domain);
        return result;
    }();
    return entries;
}

bool is_noai_entry(std::string_view line) {
    std::istringstream fields{std::string(line)};
    std::string address, name, extra;
    return fields >> address >> name && !(fields >> extra) && name == kNoai && is_ip_address(address);
}

struct Ipv4Range {
    std::uint32_t base;
    int bits;
};

constexpr std::uint32_t ip(std::uint32_t a, std::uint32_t b, std::uint32_t c, std::uint32_t d) {
    return a << 24 | b << 16 | c << 8 | d;
}

constexpr std::array<Ipv4Range, 14> kNotPublic{{{ip(0, 0, 0, 0), 8},      {ip(10, 0, 0, 0), 8},     {ip(100, 64, 0, 0), 10},
                                                {ip(127, 0, 0, 0), 8},    {ip(169, 254, 0, 0), 16}, {ip(172, 16, 0, 0), 12},
                                                {ip(192, 0, 0, 0), 24},   {ip(192, 0, 2, 0), 24},   {ip(192, 168, 0, 0), 16},
                                                {ip(198, 18, 0, 0), 15},  {ip(198, 51, 100, 0), 24}, {ip(203, 0, 113, 0), 24},
                                                {ip(224, 0, 0, 0), 4},    {ip(240, 0, 0, 0), 4}}};

}  // namespace

const std::string& hosts_block() {
    static const std::string block = [] {
        std::string lines;
        for (const auto& domain : domains::blocked_domains())
            for (const auto sink : kSinks) lines.append(sink).append(" ").append(domain).append("\n");
        return framed(lines);
    }();
    return block;
}

std::string without_block(std::string_view contents) {
    std::string result;
    bool inside = false;
    while (!contents.empty()) {
        const auto end = contents.find('\n');
        const std::string_view line = contents.substr(0, end == std::string_view::npos ? end : end + 1);
        contents.remove_prefix(line.size());
        const std::string_view text = trim(line);
        if (text == kBegin)
            inside = true;
        else if (text == kEnd)
            inside = false;
        else if (!inside || (!known_entries().contains(std::string(text)) && !is_noai_entry(line)))
            result += line;
    }
    return result;
}

std::string noai_block(const System& system) {
    const auto found = system.resolve(std::string(kNoai));
    if (found.empty()) throw UserError("Não foi possível resolver DuckDuckGo noai.");
    std::set<std::string> addresses;
    for (const auto& address : found)
        if (is_public_address(address)) addresses.insert(address);
    if (addresses.empty()) throw UserError("DuckDuckGo noai não tem endereços públicos disponíveis.");
    std::string lines;
    for (const auto& address : addresses) lines.append(address).append(" ").append(kNoai).append("\n");
    return framed(lines);
}

bool is_ip_address(const std::string& text) {
    in6_addr buffer{};
    return ::inet_pton(AF_INET, text.c_str(), &buffer) == 1 || ::inet_pton(AF_INET6, text.c_str(), &buffer) == 1;
}

bool is_public_address(const std::string& text) {
    in_addr v4{};
    if (::inet_pton(AF_INET, text.c_str(), &v4) == 1) {
        const std::uint32_t value = ntohl(v4.s_addr);
        for (const auto& range : kNotPublic)
            if ((value ^ range.base) >> (32 - range.bits) == 0) return false;
        return true;
    }
    in6_addr v6{};
    if (::inet_pton(AF_INET6, text.c_str(), &v6) != 1) return false;
    // Global unicast is 2000::/3; 2001:db8::/32 is for documentation and 2002::/16 is 6to4.
    const auto* bytes = v6.s6_addr;
    if ((bytes[0] & 0xe0) != 0x20) return false;
    if (bytes[0] == 0x20 && bytes[1] == 0x01 && bytes[2] == 0x0d && bytes[3] == 0xb8) return false;
    return !(bytes[0] == 0x20 && bytes[1] == 0x02);
}

}  // namespace cpcoach::helper
