#include "core/domains.hpp"

#include <gtest/gtest.h>

#include <algorithm>

namespace domains = cpcoach::domains;

namespace {
bool has(const auto& list, std::string_view host) { return std::ranges::find(list, host) != std::end(list); }
}  // namespace

TEST(Domains, SubdomainMatchNeedsALabelBoundary) {
    EXPECT_TRUE(domains::within("claude.ai", "claude.ai"));
    EXPECT_TRUE(domains::within("a.b.claude.ai", "claude.ai"));
    EXPECT_FALSE(domains::within("notclaude.ai", "claude.ai"));
    EXPECT_FALSE(domains::within("ai", "claude.ai"));
}

TEST(Domains, EveryAiHostAlsoHasItsWwwForm) {
    const auto& all = domains::ai_domains();
    EXPECT_TRUE(std::ranges::is_sorted(all));
    EXPECT_EQ(std::ranges::adjacent_find(all), all.end());
    for (const std::string_view host : {"chatgpt.com", "www.chatgpt.com", "claude.ai", "www.devin.ai", "duck.ai"})
        EXPECT_TRUE(has(all, host)) << host;
}

TEST(Domains, DocumentationHostsAreNotBlocked) {
    const auto& blocked = domains::blocked_domains();
    for (const auto host : domains::non_chat()) EXPECT_FALSE(has(blocked, host)) << host;
    EXPECT_TRUE(has(blocked, "chat.openai.com"));
    EXPECT_FALSE(has(blocked, "openai.com"));
    EXPECT_FALSE(has(blocked, "docs.anthropic.com"));
}

TEST(Domains, SearchEngineAiPaths) {
    const auto& rules = domains::extra_ai_paths();
    EXPECT_EQ(rules.size(), 2u * 5u + 3u * 5u);
    EXPECT_TRUE(std::ranges::any_of(rules, [](const auto& r) { return r.host == "www.bing.com" && r.prefix == "/copilot"; }));
    EXPECT_TRUE(std::ranges::any_of(rules, [](const auto& r) { return r.host == "ya.ru" && r.prefix == "/alice"; }));
}

TEST(Domains, DefaultAllowListCoversTheJudges) {
    for (const std::string_view host : {"*.codeforces.com", "atcoder.jp", "cses.fi"})
        EXPECT_TRUE(has(domains::default_allowed(), host)) << host;
}
