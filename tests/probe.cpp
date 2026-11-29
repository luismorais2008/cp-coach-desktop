// Answers one request per input line, so that tests/parity.py can compare the
// C++ functions with the Python ones. Each line is {"fn": name, "args": [...]}.
#include "core/agents.hpp"
#include "core/domains.hpp"
#include "core/error.hpp"
#include "core/json.hpp"
#include "core/merge.hpp"
#include "core/url.hpp"
#include "helper/allowed.hpp"
#include "helper/firewall.hpp"
#include "helper/hosts.hpp"
#include "helper/policy.hpp"

#include <iostream>
#include <string>
#include <vector>

using cpcoach::Json;

namespace {

Json optional_text(const std::optional<std::string>& value) { return value ? Json(*value) : Json(); }

Json answer(const std::string& fn, const Json& args) {
    using namespace cpcoach;
    const auto text = [&](std::size_t i) { return args.at(i).get<std::string>(); };
    if (fn == "match_agent")
        return optional_text(match_agent(text(0), args.at(1).get<std::vector<std::string>>(), text(2)));
    if (fn == "is_ai_url") return is_ai_url(text(0));
    if (fn == "history_domain") return history_domain(text(0));
    if (fn == "browser_family") return browser_family(text(0));
    if (fn == "dumps") return dumps(args.at(0));
    if (fn == "file_revision") return optional_text(file_revision(text(0)));
    if (fn == "merge3") {
        int conflicts = 0;
        const Json merged = merge3(args.at(0).is_null() ? nullptr : &args.at(0).at(0), args.at(1), args.at(2), conflicts);
        return Json::array({merged, conflicts});
    }
    if (fn == "merge_files") {
        const auto merged = merge_files(text(0), text(1), text(2));
        return Json::array({(*parse_json(merged.text))["data"], merged.conflicts});
    }
    if (fn == "merge_sessions") return merge_sessions(args.at(0), args.at(1), text(2), text(3));
    if (fn == "validate_database_url") {
        try {
            return validate_database_url(text(0));
        } catch (const UserError&) {
            return nullptr;
        }
    }
    if (fn == "validate_allowed") {
        try {
            return validate_allowed(args.at(0));
        } catch (const UserError& error) {
            return Json{{"error", error.what()}};
        }
    }
    if (fn == "browser_policy") {
        std::optional<std::vector<std::string>> allowed;
        if (!args.at(2).is_null()) allowed = validate_allowed(args.at(2));
        return browser_policy(text(0) == "chrome" ? Browser::chrome : Browser::firefox, args.at(1), allowed).dump(2);
    }
    if (fn == "firewall_rules")
        return helper::firewall_rules(args.at(0).get<uid_t>(), args.at(1).get<std::vector<std::string>>(), args.at(2).get<bool>());
    if (fn == "without_block") return helper::without_block(text(0));
    if (fn == "hosts_block") return helper::hosts_block();
    if (fn == "domains") {
        const auto list = [](const auto& items) {
            Json result = Json::array();
            for (const auto& item : items) result.push_back(std::string(item));
            return result;
        };
        Json paths = Json::array();
        for (const auto& rule : domains::extra_ai_paths())
            paths.push_back(Json::array({std::string(rule.host), std::string(rule.prefix)}));
        return Json{{"ai", list(domains::ai_domains())}, {"blocked", list(domains::blocked_domains())},
                    {"non_chat", list(domains::non_chat())}, {"google", list(domains::google_search())},
                    {"google_ai_paths", list(domains::google_ai_paths())}, {"duck_aliases", list(domains::duck_aliases())},
                    {"duck_search", list(domains::duck_search_hosts())}, {"firefox_duck", list(domains::firefox_duck_hosts())},
                    {"default_allowed", list(domains::default_allowed())}, {"extra_ai_paths", paths}};
    }
    throw std::invalid_argument("unknown function " + fn);
}

}  // namespace

int main() {
    std::string line;
    while (std::getline(std::cin, line)) {
        const Json request = Json::parse(line);
        std::cout << answer(request.at("fn").get<std::string>(), request.at("args")).dump() << '\n';
    }
}
