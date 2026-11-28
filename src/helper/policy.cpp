#include "helper/policy.hpp"

#include "core/domains.hpp"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <set>
#include <stdexcept>

namespace cpcoach {
namespace {

using Strings = std::vector<std::string>;

std::string concat(std::initializer_list<std::string_view> parts) {
    std::string result;
    for (const auto part : parts) result += part;
    return result;
}

void append(Strings& into, Strings items) {
    into.insert(into.end(), std::make_move_iterator(items.begin()), std::make_move_iterator(items.end()));
}

Strings sorted_unique(Strings items) {
    std::ranges::sort(items);
    const auto repeated = std::ranges::unique(items);
    items.erase(repeated.begin(), repeated.end());
    return items;
}

// Chrome patterns are "host/path"; Firefox ones are match patterns ("*://*.host/path*").
Strings google_search_patterns(Browser browser, bool web_only) {
    Strings result;
    for (const auto host : domains::google_search()) {
        if (browser == Browser::chrome) {
            result.push_back(concat({host, "/search", web_only ? "?udm=14" : ""}));
        } else if (web_only) {
            result.push_back(concat({"*://*.", host, "/search?udm=14*"}));
            result.push_back(concat({"*://*.", host, "/search?*&udm=14*"}));
        } else {
            result.push_back(concat({"*://*.", host, "/search*"}));
        }
    }
    return result;
}

Strings google_ai_patterns(Browser browser) {
    constexpr std::array<std::string_view, 3> chrome{"/ai", "/async/fol", "/?udm=50"};
    constexpr std::array<std::string_view, 3> firefox{"/ai*", "/async/fol*", "/*udm=*"};
    Strings result;
    for (const auto host : domains::google_search())
        for (const auto path : browser == Browser::chrome ? chrome : firefox)
            result.push_back(concat({browser == Browser::chrome ? "" : "*://*.", host, path}));
    return result;
}

// Firefox cannot pin the search engine outside a strict session, so searches
// on the other built-in engines are blocked instead.
Strings firefox_engine_search_patterns() {
    struct Route {
        std::string host;
        std::string_view path;
    };
    std::vector<Route> routes{
        {"bing.com", "/search"},     {"search.brave.com", "/search"}, {"search.brave.com", "/ask"},
        {"ecosia.org", "/search"},   {"ecosia.org", "/chat"},         {"search.yahoo.com", "/"},
        {"search.yahoo.co.jp", "/"}, {"startpage.com", "/"},          {"qwant.com", "/"},
        {"qwantjunior.com", "/"},    {"perplexity.ai", "/"},          {"you.com", "/"},
        {"kagi.com", "/"},           {"baidu.com", "/s"},             {"search.naver.com", "/"},
        {"search.daum.net", "/"},    {"m.search.daum.net", "/"},      {"coccoc.com", "/search"},
        {"search.seznam.cz", "/"}};
    for (const std::string_view host : {"yandex.ru", "yandex.com", "yandex.by", "yandex.kz", "yandex.com.tr", "ya.ru"})
        routes.push_back({std::string(host), "/search"});
    for (const std::string_view suffix : {"com", "co.uk", "de", "fr", "it", "es", "co.jp"})
        for (const std::string_view path : {"/s", "/gp/search"}) routes.push_back({concat({"amazon.", suffix}), path});
    for (const std::string_view suffix :
         {"com", "at", "ca", "ch", "co.uk", "com.au", "de", "es", "fr", "ie", "it", "nl", "pl", "be"})
        routes.push_back({concat({"ebay.", suffix}), "/sch"});
    Strings result;
    for (const auto& route : routes) result.push_back(concat({"*://*.", route.host, route.path, "*"}));
    result.emplace_back("*://*.wikipedia.org/*search=*");
    result.emplace_back("*://*.wikipedia.org/wiki/*:*");
    return result;
}

// The blocked hosts, without a "www." form whose bare host is also listed.
Strings policy_domains() {
    const auto& blocked = domains::blocked_domains();
    const std::set<std::string_view> listed(blocked.begin(), blocked.end());
    Strings result;
    for (const auto& host : blocked)
        if (!(host.starts_with("www.") && listed.contains(std::string_view(host).substr(4)))) result.push_back(host);
    return result;
}

// Documentation and account hosts that stay reachable although their parent domain is blocked.
Strings policy_exceptions() {
    constexpr std::array<std::string_view, 6> partly_blocked{"platform.openai.com", "platform.deepseek.com", "openai.com",
                                                            "www.openai.com",      "anthropic.com",         "www.anthropic.com"};
    Strings result;
    for (const auto host : domains::non_chat())
        if (std::ranges::find(partly_blocked, host) == partly_blocked.end()) result.emplace_back(host);
    std::ranges::sort(result);
    return result;
}

constexpr std::array<std::string_view, 3> kDeepseekDocs{"docs", "api-docs", "documentation"};

void chrome_policy(Json& policy, const std::optional<Strings>& allowed) {
    policy["DnsOverHttpsMode"] = "off";
    policy["QuicAllowed"] = false;
    policy["AIModeSettings"] = 1;
    policy["GeminiSettings"] = 1;
    policy["HelpMeWriteSettings"] = 2;
    policy["TabCompareSettings"] = 2;
    policy["HistorySearchSettings"] = 2;
    policy["DevToolsGenAiSettings"] = 2;
    policy["CreateThemesSettings"] = 2;
    policy["SearchContentSharingSettings"] = 1;
    policy["DefaultSearchProviderEnabled"] = true;
    policy["DefaultSearchProviderName"] = kGoogleWebName;
    policy["DefaultSearchProviderKeyword"] = "google.com";
    policy["DefaultSearchProviderSearchURL"] = kGoogleWebSearch;
    if (allowed) {
        Strings allow;
        for (const std::string_view host : *allowed)
            allow.push_back(host.starts_with("*.") ? std::string(host.substr(2)) : concat({".", host}));
        append(allow, {".localhost", ".127.0.0.1", "http://[::1]"});
        policy["URLBlocklist"] = Strings{"*"};
        policy["URLAllowlist"] = std::move(allow);
        return;
    }
    Strings block = policy_domains();
    append(block, google_ai_patterns(Browser::chrome));
    append(block, google_search_patterns(Browser::chrome, false));
    append(block, {"duckduckgo.com/duckchat", "duckduckgo.com@ia=chat", "platform.openai.com/playground"});
    block = sorted_unique(std::move(block));
    for (const auto& rule : domains::extra_ai_paths()) block.push_back(concat({rule.host, rule.prefix}));
    Strings allow = policy_exceptions();
    append(allow, google_search_patterns(Browser::chrome, true));
    for (const auto path : kDeepseekDocs) allow.push_back(concat({"platform.deepseek.com/", path}));
    policy["URLBlocklist"] = std::move(block);
    policy["URLAllowlist"] = std::move(allow);
}

Json& child_object(Json& parent, const char* key) {
    Json& child = parent[key];
    if (child.is_null()) child = Json::object();
    if (!child.is_object()) throw std::runtime_error(std::string("browser policy: \"") + key + "\" is not an object");
    return child;
}

void firefox_policy(Json& policy, const std::optional<Strings>& allowed) {
    Json& policies = child_object(policy, "policies");
    policies["DNSOverHTTPS"] = Json{{"Enabled", false}, {"Locked", true}};
    if (allowed)
        policies["SearchEngines"] = Json{
            {"Add", Json::array({Json{{"Name", kGoogleWebName}, {"URLTemplate", kGoogleWebSearch}, {"Method", "GET"}, {"Encoding", "UTF-8"}}})},
            {"Default", kGoogleWebName},
            {"DefaultPrivate", kGoogleWebName}};
    else
        policies["SearchEngines"] = Json{{"PreventInstalls", true}};

    Strings block, exceptions;
    if (allowed) {
        block.emplace_back("<all_urls>");
        for (const auto& host : *allowed) exceptions.push_back(concat({"*://", host, "/*"}));
        append(exceptions, {"*://localhost/*", "*://127.0.0.1/*", "*://[::1]/*"});
    } else {
        for (const auto& host : policy_domains())
            if (host != "duckduckgo.com") block.push_back(concat({"*://*.", host, "/*"}));
        append(block, google_ai_patterns(Browser::firefox));
        append(block, google_search_patterns(Browser::firefox, false));
        block.emplace_back("*://*.duckduckgo.com/*");
        append(block, firefox_engine_search_patterns());
        block.emplace_back("*://platform.openai.com/playground*");
        block = sorted_unique(std::move(block));
        for (const auto& rule : domains::extra_ai_paths()) block.push_back(concat({"*://", rule.host, rule.prefix, "*"}));
        for (const auto& host : policy_exceptions()) exceptions.push_back(concat({"*://", host, "/*"}));
        for (const auto path : kDeepseekDocs) exceptions.push_back(concat({"*://platform.deepseek.com/", path, "*"}));
        append(exceptions, {"https://noai.duckduckgo.com/html/", "https://noai.duckduckgo.com/html/?q=*"});
    }
    // Python wrote "Preferences" after the first "WebsiteFilter"; keep that key order for new files.
    policies["WebsiteFilter"] = Json{{"Block", std::move(block)}, {"Exceptions", std::move(exceptions)}};
    child_object(policies, "Preferences")["network.http.http3.enable"] = Json{{"Value", false}, {"Status", "locked"}};
}

}  // namespace

Json browser_policy(Browser browser, Json original, const std::optional<Strings>& allowed) {
    if (original.is_null()) original = Json::object();
    if (!original.is_object()) throw std::runtime_error("browser policy file is not a JSON object");
    if (browser == Browser::chrome)
        chrome_policy(original, allowed);
    else
        firefox_policy(original, allowed);
    return original;
}

bool policy_includes(const Json& actual, const Json& expected) {
    if (!expected.is_object()) return actual == expected;
    if (!actual.is_object()) return false;
    for (const auto& [key, value] : expected.items()) {
        const auto found = actual.find(key);
        if (found == actual.end() || !policy_includes(*found, value)) return false;
    }
    return true;
}

}  // namespace cpcoach
