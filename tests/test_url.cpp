#include "core/url.hpp"

#include <gtest/gtest.h>

using namespace cpcoach;

TEST(Url, SplitsIntoParts) {
    const auto url = parse_url("HTTPS://User:pw@Example.COM:8443/a/b?x=1&y=2#frag");
    ASSERT_TRUE(url);
    EXPECT_EQ(url->scheme, "https");
    EXPECT_EQ(url->netloc, "User:pw@Example.COM:8443");
    EXPECT_EQ(url->username, "User");
    EXPECT_EQ(url->host, "example.com");
    EXPECT_EQ(url->path, "/a/b");
    EXPECT_EQ(url->query, "x=1&y=2");
}

TEST(Url, HandlesOddInput) {
    EXPECT_EQ(parse_url("http://[::1]:80/x")->host, "::1");
    EXPECT_FALSE(parse_url("http://[::1/x"));
    EXPECT_EQ(parse_url(" \n https://claude.ai\t/x")->host, "claude.ai");
    EXPECT_EQ(parse_url("claude.ai/x")->host, "");
    EXPECT_EQ(parse_url("")->path, "");
}

TEST(Url, QueryValuesAreDecodedAndEmptyOnesDropped) {
    EXPECT_EQ(query_values("q=a+b&udm=50&udm=14&udm=", "udm"), (std::vector<std::string>{"50", "14"}));
    EXPECT_EQ(query_values("u%64m=5%30", "udm"), (std::vector<std::string>{"50"}));
    EXPECT_TRUE(query_values("udm", "udm").empty());
}

TEST(AiUrl, ChatbotsAndTheirSubdomains) {
    for (const char* url : {"https://chatgpt.com/", "https://www.claude.ai/chat/1", "http://x.perplexity.ai",
                            "https://CHATGPT.com./c/1", "https://chat.openai.com/", "https://api.anthropic.com/v1"})
        EXPECT_TRUE(is_ai_url(url)) << url;
    for (const char* url : {"https://codeforces.com/", "https://evilchatgpt.com/", "ftp://chatgpt.com/",
                            "chatgpt.com", "https://openai.com/", "https://docs.anthropic.com/x",
                            "https://help.openai.com/", "https://foo.openai.com/", "https://[chatgpt.com/"})
        EXPECT_FALSE(is_ai_url(url)) << url;
}

TEST(AiUrl, GoogleOnlyCountsAiMode) {
    EXPECT_TRUE(is_ai_url("https://www.google.com/search?q=x&udm=50"));
    EXPECT_TRUE(is_ai_url("https://www.google.pt/ai/mode"));
    EXPECT_TRUE(is_ai_url("https://google.co.uk/async/folif?x"));
    EXPECT_FALSE(is_ai_url("https://www.google.com/search?q=x&udm=14"));
    EXPECT_FALSE(is_ai_url("https://www.google.com/maps?udm=50"));
    EXPECT_FALSE(is_ai_url("https://www.google.com/search?q=udm%3D50"));
}

TEST(AiUrl, SearchEnginesWithAiUnderAPath) {
    EXPECT_TRUE(is_ai_url("https://www.bing.com/chat?q=x"));
    EXPECT_FALSE(is_ai_url("https://www.bing.com/search?q=x"));
    EXPECT_TRUE(is_ai_url("https://ya.ru/alice"));
    EXPECT_TRUE(is_ai_url("https://duckduckgo.com/?q=x&ia=chat"));
    EXPECT_TRUE(is_ai_url("https://duckduckgo.com/duckchat/v1/chat"));
    EXPECT_FALSE(is_ai_url("https://duckduckgo.com/?q=x&ia=web"));
}

TEST(AiUrl, VendorPlatformsCountOnlyWhereYouCanChat) {
    EXPECT_TRUE(is_ai_url("https://platform.openai.com/playground/chat"));
    EXPECT_FALSE(is_ai_url("https://platform.openai.com/docs"));
    EXPECT_FALSE(is_ai_url("https://platform.openai.com/playgrounds"));
    EXPECT_FALSE(is_ai_url("https://platform.deepseek.com/api-docs/x"));
    EXPECT_TRUE(is_ai_url("https://platform.deepseek.com/usage"));
}

TEST(History, DomainGrouping) {
    EXPECT_EQ(history_domain("https://www.chatgpt.com/c/1"), "chatgpt.com");
    EXPECT_EQ(history_domain("https://a.b.google.co.uk/"), "google.co.uk");
    EXPECT_EQ(history_domain("https://x.y.com.br./"), "y.com.br");
    EXPECT_EQ(history_domain("https://localhost/"), "localhost");
    EXPECT_EQ(history_domain("nonsense"), "");
}

TEST(History, BrowserFamily) {
    EXPECT_EQ(browser_family("Chromium: /home/u/.config/google-chrome/Default"), "Chrome");
    EXPECT_EQ(browser_family("Chromium: /home/u/.config/BraveSoftware/Brave-Browser/Default"), "Brave");
    EXPECT_EQ(browser_family("Chromium: /home/u/snap/chromium/common/chromium/Default"), "Chromium");
    EXPECT_EQ(browser_family("Firefox: abc.default-release"), "Firefox");
    EXPECT_EQ(browser_family("Other: profile"), "Other");
}
