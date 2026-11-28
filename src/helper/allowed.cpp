#include "helper/allowed.hpp"

#include "core/error.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <set>

namespace cpcoach {
namespace {

bool is_alnum(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

bool valid_label(std::string_view label) {
    return !label.empty() && label.size() <= 63 && is_alnum(label.front()) && is_alnum(label.back()) &&
           std::ranges::all_of(label, [](char c) { return is_alnum(c) || c == '-'; });
}

// A top-level label that starts with a letter rules out IP addresses.
bool valid_host(std::string_view host) {
    if (host.empty() || host.size() > 253 || host.find('.') == std::string_view::npos) return false;
    const auto labels = split(host, '.');
    const char first = labels.back().empty() ? '0' : labels.back().front();
    return first >= 'a' && first <= 'z' && std::ranges::all_of(labels, valid_label);
}

}  // namespace

std::vector<std::string> validate_allowed(const Json& value) {
    std::vector<std::string> entries;
    if (value.is_string()) {
        for (const auto line : split(value.get_ref<const std::string&>(), '\n')) entries.emplace_back(line);
        if (!entries.empty() && entries.back().empty()) entries.pop_back();
    } else if (value.is_array()) {
        for (const auto& entry : value) {
            if (!entry.is_string()) throw UserError("Cada entrada tem de ser um nome de host.");
            entries.push_back(entry.get<std::string>());
        }
    }
    if (entries.empty() || entries.size() > 128)
        throw UserError("Lista permitida: entre 1 e 128 nomes de hosts, um por linha.");
    std::set<std::string> result;
    for (const auto& raw : entries) {
        std::string entry = to_lower(trim(raw));
        const std::string_view host = entry.starts_with("*.") ? std::string_view(entry).substr(2) : entry;
        if (!valid_host(host))
            throw UserError("Host inválido: " + entry +
                            ". Usa só nomes, com *. opcional no início; sem IPs, protocolos ou caminhos.");
        result.insert(std::move(entry));
    }
    return {result.begin(), result.end()};
}

}  // namespace cpcoach
