#include "core/domains.hpp"
#include "helper/policy.hpp"

#include <gtest/gtest.h>

#include <fnmatch.h>

#include <algorithm>

using namespace cpcoach;

namespace {

std::vector<std::string> strings(const Json& list) { return list.get<std::vector<std::string>>(); }

bool has(const Json& list, const std::string& value) {
    const auto values = strings(list);
    return std::ranges::find(values, value) != values.end();
}

bool matches_any(const std::vector<std::string>& patterns, const std::string& url) {
    return std::ranges::any_of(patterns, [&](const std::string& pattern) { return ::fnmatch(pattern.c_str(), url.c_str(), 0) == 0; });
}

TEST(BrowserPolicy, OrdinarySessionBlocksAiAndTheWaysAroundIt) {
    const Json chrome = browser_policy(Browser::chrome);
    EXPECT_EQ(chrome["DnsOverHttpsMode"], "off");
    EXPECT_EQ(chrome["QuicAllowed"], false);
    EXPECT_TRUE(has(chrome["URLBlocklist"], "duckduckgo.com"));
    EXPECT_TRUE(has(chrome["URLBlocklist"], "platform.openai.com/playground"));
    EXPECT_FALSE(has(chrome["URLBlocklist"], "github.com"));

    const Json firefox = browser_policy(Browser::firefox)["policies"];
    EXPECT_EQ(firefox["DNSOverHTTPS"], (Json{{"Enabled", false}, {"Locked", true}}));
    EXPECT_EQ(firefox["SearchEngines"], (Json{{"PreventInstalls", true}}));
    const Json& filter = firefox["WebsiteFilter"];
    for (const char* domain : {"duck.ai", "chat.qwen.ai", "duckduckgo.com"}) EXPECT_TRUE(has(filter["Block"], std::string("*://*.") + domain + "/*")) << domain;
    EXPECT_TRUE(has(filter["Exceptions"], "*://help.openai.com/*"));
    // Firefox ignores a WebsiteFilter list with more than 1000 patterns.
    EXPECT_LE(filter["Block"].size(), 1000u);
    EXPECT_LE(filter["Exceptions"].size(), 1000u);
}

TEST(BrowserPolicy, StrictSessionAllowsOnlyTheListedHosts) {
    const std::vector<std::string> allowed{"example.org", "*.example.com"};
    const Json chrome = browser_policy(Browser::chrome, Json::object(), allowed);
    EXPECT_EQ(chrome["URLBlocklist"], Json::array({"*"}));
    EXPECT_TRUE(has(chrome["URLAllowlist"], ".example.org"));
    EXPECT_TRUE(has(chrome["URLAllowlist"], "example.com"));
    EXPECT_FALSE(has(chrome["URLAllowlist"], "google.com/search?udm=14"));

    const Json firefox = browser_policy(Browser::firefox, Json::object(), allowed)["policies"];
    EXPECT_EQ(firefox["WebsiteFilter"]["Block"], Json::array({"<all_urls>"}));
    EXPECT_TRUE(has(firefox["WebsiteFilter"]["Exceptions"], "*://localhost/*"));
    EXPECT_TRUE(has(firefox["WebsiteFilter"]["Exceptions"], "*://*.example.com/*"));
    EXPECT_FALSE(has(firefox["WebsiteFilter"]["Exceptions"], "*://help.openai.com/*"));
    EXPECT_FALSE(firefox["SearchEngines"].contains("PreventInstalls"));
    EXPECT_FALSE(firefox["SearchEngines"].contains("Remove"));
}

TEST(BrowserPolicy, FirefoxHasNoExceptionThatLetsGoogleAiModeThrough) {
    const Json filter = browser_policy(Browser::firefox)["policies"]["WebsiteFilter"];
    const auto exceptions = strings(filter["Exceptions"]);
    for (const std::string_view host : domains::google_search()) {
        std::vector<std::string> blocks;
        for (const std::string& pattern : strings(filter["Block"]))
            if (pattern.starts_with("*://*." + std::string(host) + "/")) blocks.push_back(pattern);
        EXPECT_EQ(blocks.size(), 4u) << host;
        for (const char* suffix : {"/search?udm=14&udm=50", "/search?udm=50&udm=14", "/search?q=test&udm=50&sei=x", "/search?udm=%35%30&udm=14",
                                   "/search?udm=14&udm=5%30", "/search?udm=%350", "/ai?udm=14", "/async/folif?udm=14", "/async/folwr?udm=14",
                                   "/async/folsrch?udm=14"}) {
            const std::string url = "https://www." + std::string(host) + suffix;
            EXPECT_TRUE(matches_any(blocks, url)) << url;
            EXPECT_FALSE(matches_any(exceptions, url)) << url;
        }
        for (const char* suffix : {"/search?udm=14&q=test&sei=x", "/search?q=test&udm=14&start=10&sei=x", "/search?q=test"})
            EXPECT_TRUE(matches_any(blocks, "https://www." + std::string(host) + suffix)) << host << suffix;
    }
}

}  // namespace
