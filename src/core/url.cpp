#include "core/url.hpp"

#include "core/domains.hpp"
#include "core/text.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <iterator>

namespace cpcoach {
namespace {

bool is_scheme_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '+' || c == '-' || c == '.';
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

std::string decode_form(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '+') {
            result += ' ';
        } else if (text[i] == '%' && i + 2 < text.size() && hex_digit(text[i + 1]) >= 0 &&
                   hex_digit(text[i + 2]) >= 0) {
            result += static_cast<char>(hex_digit(text[i + 1]) * 16 + hex_digit(text[i + 2]));
            i += 2;
        } else {
            result += text[i];
        }
    }
    return result;
}

bool starts_with_any(std::string_view text, domains::List prefixes) {
    return std::ranges::any_of(prefixes, [&](auto prefix) { return text.starts_with(prefix); });
}

bool within_any(std::string_view host, const auto& list) {
    return std::ranges::any_of(list, [&](const auto& domain) { return domains::within(host, domain); });
}

std::string host_of(std::string_view url) {
    const auto parsed = parse_url(url);
    std::string host = parsed ? parsed->host : std::string();
    while (host.ends_with('.')) host.pop_back();
    return host;
}

}  // namespace

std::optional<Url> parse_url(std::string_view text) {
    // Browsers ignore leading control characters and any tab or line break inside an address.
    while (!text.empty() && static_cast<unsigned char>(text.front()) <= ' ') text.remove_prefix(1);
    std::string cleaned;
    std::ranges::copy_if(text, std::back_inserter(cleaned),
                         [](char c) { return c != '\t' && c != '\r' && c != '\n'; });
    std::string_view rest = cleaned;

    Url url;
    if (const auto colon = rest.find(':');
        colon != std::string_view::npos && colon > 0 &&
        std::isalpha(static_cast<unsigned char>(rest.front())) &&
        std::ranges::all_of(rest.substr(0, colon), is_scheme_char)) {
        url.scheme = to_lower(rest.substr(0, colon));
        rest.remove_prefix(colon + 1);
    }
    if (rest.starts_with("//")) {
        rest.remove_prefix(2);
        const auto end = std::min(rest.find_first_of("/?#"), rest.size());
        url.netloc = rest.substr(0, end);
        rest.remove_prefix(end);
        const bool open = url.netloc.find('[') != std::string::npos;
        const bool close = url.netloc.find(']') != std::string::npos;
        if (open != close) return std::nullopt;
    }
    rest = rest.substr(0, rest.find('#'));
    if (const auto question = rest.find('?'); question != std::string_view::npos) {
        url.query = rest.substr(question + 1);
        rest = rest.substr(0, question);
    }
    url.path = rest;

    std::string_view host = url.netloc;
    if (const auto at = host.rfind('@'); at != std::string_view::npos) {
        const auto user = host.substr(0, at);
        url.username = user.substr(0, user.find(':'));
        host.remove_prefix(at + 1);
    }
    if (host.starts_with('[')) {
        host.remove_prefix(1);
        host = host.substr(0, host.find(']'));
    } else {
        host = host.substr(0, host.find(':'));
    }
    url.host = to_lower(host);
    return url;
}

std::vector<std::string> query_values(std::string_view query, std::string_view key) {
    std::vector<std::string> values;
    for (const auto pair : split(query, '&')) {
        const auto equals = pair.find('=');
        if (equals == std::string_view::npos || equals + 1 == pair.size()) continue;
        if (decode_form(pair.substr(0, equals)) == key) values.push_back(decode_form(pair.substr(equals + 1)));
    }
    return values;
}

bool is_ai_url(std::string_view text) {
    const auto parsed = parse_url(text);
    if (!parsed) return false;
    const Url& url = *parsed;
    std::string host = url.host;
    while (host.ends_with('.')) host.pop_back();
    const std::string path = to_lower(url.path);
    if (url.scheme != "http" && url.scheme != "https") return false;

    // Documentation and login hosts are fine, except the two that also host a playground or API pages.
    const bool special = host == "platform.deepseek.com" || host == "platform.openai.com";
    if (!special && std::ranges::find(domains::non_chat(), host) != domains::non_chat().end()) return false;

    if (within_any(host, domains::google_search())) {
        const auto modes = query_values(url.query, "udm");
        const bool ai_mode = (path == "/" || path == "/search" || path == "/webhp") &&
                             std::ranges::find(modes, "50") != modes.end();
        return ai_mode || starts_with_any(path, domains::google_ai_paths());
    }
    if (std::ranges::any_of(domains::extra_ai_paths(), [&](const domains::PathRule& rule) {
            return domains::within(host, rule.host) && path.starts_with(rule.prefix);
        }))
        return true;
    if (domains::within(host, "duckduckgo.com")) {
        const auto answers = query_values(url.query, "ia");
        return path.starts_with("/duckchat") ||
               std::ranges::any_of(answers, [](const std::string& v) { return v == "chat" || v == "chat-legacy"; });
    }
    if (host == "platform.deepseek.com") {
        for (const std::string_view docs : {"/docs", "/api-docs", "/documentation"})
            if (path == docs || path.starts_with(std::string(docs) + "/")) return false;
    }
    if (host == "platform.openai.com") return path == "/playground" || path.starts_with("/playground/");
    if (host.ends_with(".openai.com") || host.ends_with(".anthropic.com")) {
        static constexpr std::array<std::string_view, 4> services = {
            "chat.openai.com", "api.openai.com", "api.anthropic.com", "console.anthropic.com"};
        return within_any(host, services);
    }
    return within_any(host, domains::ai_domains());
}

std::string history_domain(std::string_view url) {
    const std::string host = host_of(url);
    const auto labels = split(host, '.');
    const auto last = [&](std::size_t count) {
        std::string joined;
        for (std::size_t i = labels.size() - std::min(count, labels.size()); i < labels.size(); ++i) {
            if (!joined.empty()) joined += '.';
            joined += labels[i];
        }
        return joined;
    };
    static constexpr std::array<std::string_view, 8> two_level = {
        "co.uk", "com.cn", "com.au", "co.jp", "com.br", "com.hk", "com.tw", "co.in"};
    const std::string suffix = last(2);
    return std::ranges::find(two_level, suffix) != two_level.end() ? last(3) : suffix;
}

std::string browser_family(std::string_view browser) {
    struct Family {
        std::string_view token, name;
    };
    // "google-chrome" and "chromium" come before the bare "chrome" they both contain.
    static constexpr std::array<Family, 8> families = {{
        {"firefox", "Firefox"}, {"brave", "Brave"}, {"edge", "Edge"}, {"vivaldi", "Vivaldi"},
        {"opera", "Opera"}, {"google-chrome", "Chrome"}, {"chromium", "Chromium"}, {"chrome", "Chrome"},
    }};
    const std::string lowered = to_lower(browser);
    for (const auto& family : families)
        if (lowered.find(family.token) != std::string::npos) return std::string(family.name);
    return std::string(browser.substr(0, browser.find(':')));
}

}  // namespace cpcoach
