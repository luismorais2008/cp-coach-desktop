#include "helper/firewall.hpp"

#include "core/json.hpp"
#include "core/text.hpp"
#include "sys/process.hpp"

#include <arpa/inet.h>

#include <array>
#include <set>
#include <stdexcept>

namespace cpcoach::helper {
namespace {

// The address in its canonical spelling, or empty if it is not of that family.
std::string canonical(int family, const std::string& text) {
    in6_addr binary{};
    std::array<char, INET6_ADDRSTRLEN> buffer{};
    if (::inet_pton(family, text.c_str(), &binary) != 1) return {};
    return ::inet_ntop(family, &binary, buffer.data(), buffer.size()) ? buffer.data() : std::string();
}

std::string address_set(int version, const std::vector<std::string>& addresses) {
    std::set<std::string> values;
    for (const auto& address : addresses)
        if (auto value = canonical(version == 4 ? AF_INET : AF_INET6, address); !value.empty()) values.insert(std::move(value));
    std::string elements;
    for (const auto& value : values) elements += (elements.empty() ? "" : ", ") + value;
    if (!elements.empty()) elements = "elements = { " + elements + " };";
    const std::string v = std::to_string(version);
    return "set allowed" + v + " { type ipv" + v + "_addr; " + elements + " }";
}

Json without_handles(const Json& value) {
    if (value.is_object()) {
        Json result = Json::object();
        for (const auto& [key, item] : value.items())
            if (key != "handle") result[key] = without_handles(item);
        return result;
    }
    if (value.is_array()) {
        Json result = Json::array();
        for (const auto& item : value) result.push_back(without_handles(item));
        return result;
    }
    return value;
}

Json parse_listing(const std::string& text) {
    auto listing = parse_json(text);
    if (!listing || !listing->is_object() || !listing->contains("nftables") || !(*listing)["nftables"].is_array())
        throw std::runtime_error("Resposta inesperada do nftables");
    return std::move((*listing)["nftables"]);
}

}  // namespace

std::string firewall_rules(uid_t uid, const std::vector<std::string>& addresses, bool replace) {
    std::string rules = replace ? "delete table inet cp_coach\n" : "";
    rules += "table inet cp_coach {\n" + address_set(4, addresses) + "\n" + address_set(6, addresses) + "\n";
    rules += "chain output {\n"
             " type filter hook output priority -10; policy accept;\n"
             " meta skuid != " + std::to_string(uid) + " return\n"
             " oifname \"lo\" accept\n"
             " ip daddr { 127.0.0.0/8, 10.0.0.0/8, 172.16.0.0/12, 192.168.0.0/16, 169.254.0.0/16, 224.0.0.0/24, 239.255.0.0/16, 255.255.255.255/32 } accept\n"
             " ip6 daddr { ::1/128, fc00::/7, fe80::/10, ff02::/16, ff12::/16 } accept\n"
             " ip daddr @allowed4 accept\n"
             " ip6 daddr @allowed6 accept\n"
             " reject with icmpx type admin-prohibited\n"
             "}\n"
             "}\n";
    return rules;
}

std::string Firewall::nft(const std::vector<std::string>& arguments, std::string_view input) const {
    std::vector<std::string> command{system_.nft.string()};
    command.insert(command.end(), arguments.begin(), arguments.end());
    auto result = run_process(command, input);
    if (result.exit_code != 0) {
        const std::string_view message = trim(result.err);
        throw std::runtime_error(message.empty() ? "Falha do nftables" : std::string(message));
    }
    return std::move(result.out);
}

bool Firewall::exists() const {
    if (!std::filesystem::exists(system_.nft)) return false;
    for (const auto& item : parse_listing(nft({"-j", "list", "tables"}))) {
        const Json* table = find_value(item, "table");
        if (table && table->is_object() && table->value("family", Json()) == "inet" && table->value("name", Json()) == "cp_coach")
            return true;
    }
    return false;
}

void Firewall::load(uid_t uid, const std::vector<std::string>& addresses) const {
    nft({"-f", "-"}, firewall_rules(uid, addresses, exists()));
}

void Firewall::remove() const {
    if (exists()) nft({"delete", "table", "inet", "cp_coach"});
}

std::string Firewall::fingerprint() const {
    Json rules = Json::array();
    for (const auto& item : parse_listing(nft({"-j", "list", "table", "inet", "cp_coach"})))
        if (!item.is_object() || !item.contains("metainfo")) rules.push_back(without_handles(item));
    return nlohmann::json(rules).dump();  // nlohmann::json sorts object keys
}

}  // namespace cpcoach::helper
