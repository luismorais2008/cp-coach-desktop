#include "core/domains.hpp"

#include <algorithm>
#include <iterator>

namespace cpcoach::domains {
namespace {

// Hosts of AI services. Each is blocked together with its "www." form.
constexpr std::string_view kAiBase[] = {
    "chatgpt.com", "chat.openai.com", "openai.com", "api.openai.com", "claude.ai",
    "anthropic.com", "gemini.google.com", "bard.google.com", "aistudio.google.com",
    "copilot.microsoft.com", "perplexity.ai", "chat.deepseek.com", "deepseek.com", "poe.com",
    "grok.com", "x.ai", "meta.ai", "chat.mistral.ai", "huggingface.co", "phind.com", "you.com",
    "character.ai", "api.githubcopilot.com", "copilot-proxy.githubusercontent.com",
    "codeium.com", "windsurf.com", "cursor.com", "cursor.sh", "tabnine.com", "blackbox.ai",
    "api.anthropic.com", "console.anthropic.com", "statsig.anthropic.com", "claude.com",
    "devin.ai", "app.devin.ai", "api.devin.ai", "cognition.ai", "server.codeium.com",
    "inference.codeium.com", "generativelanguage.googleapis.com", "cloudcode-pa.googleapis.com",
    "api.deepseek.com", "api.mistral.ai", "api.x.ai", "api.groq.com", "groq.com",
    "openrouter.ai", "api.together.xyz", "together.ai", "ollama.com",
    "api.individual.githubcopilot.com", "api.business.githubcopilot.com",
    "api.enterprise.githubcopilot.com", "copilot-telemetry.githubusercontent.com",
    "api2.cursor.sh", "api.cursor.com", "ampcode.com", "opencode.ai", "api.moonshot.ai",
    "dashscope.aliyuncs.com", "z.ai", "chat.z.ai", "chatglm.cn", "kimi.com", "kimi.moonshot.cn",
    "chat.qwen.ai", "qwen.ai", "tongyi.aliyun.com", "doubao.com", "yiyan.baidu.com", "pi.ai",
    "lmarena.ai", "chat.lmsys.org", "genspark.ai", "manus.im", "notebooklm.google.com",
    "t3.chat", "monica.im", "duck.ai", "felo.ai", "chat.minimax.io", "hailuoai.com",
    "duckduckgo.com", "duckchat.com", "qwenlm.ai", "chat.qwenlm.ai", "qianwen.com",
    "chat.qianwen.com", "dashscope-intl.aliyuncs.com", "deepai.org", "search.brave.com",
    "ai-search.brave.com", "ai-chat.bsg.brave.com", "leo.brave.com", "iask.ai",
    "andisearch.com", "komo.ai", "alice.yandex.ru", "alice.yandex.com", "yandexgpt.yandex.ru",
    "aistudio.yandex.ru", "gpt.yandex.ru", "300.ya.ru", "sydney.bing.com",
    "edgeservices.bing.com", "pollinations.ai", "text.pollinations.ai", "image.pollinations.ai",
    "gen.pollinations.ai", "enter.pollinations.ai", "venice.ai", "api.venice.ai", "kagi.com",
    "models.github.ai", "models.inference.ai.azure.com", "router.huggingface.co",
    "api-inference.huggingface.co", "api.cerebras.ai", "inference.cerebras.ai", "cerebras.ai",
    "api.fireworks.ai", "fireworks.ai", "api.deepinfra.com", "deepinfra.com", "api.cohere.ai",
    "api.cohere.com", "cohere.ai", "cohere.com", "api.together.ai", "together.xyz", "duck.com",
    "duck.co", "duckgo.com", "ddg.gg", "ddg.co", "duckduckgo.ca", "duckduckgo.co",
    "duckduckgo.co.uk", "duckduckgo.com.mx", "duckduckgo.com.tw", "duckduckgo.de",
    "duckduckgo.nl", "duckduckgo.org", "duckduckgo.pl", "duckduckgo.se", "duckduckgo.uk",
    "duckduckgo.ai", "safe.duckduckgo.com", "start.duckduckgo.com", "html.duckduckgo.com",
    "lite.duckduckgo.com", "links.duckduckgo.com", "heck.ai", "chat.akash.network", "hf.space",
    "gradio.live", "chatbot.app", "aichatting.net", "unlimitedai.org", "metaso.cn", "exa.ai",
    "morphic.sh", "arena.ai",
};

// Documentation, login and status hosts of AI vendors: never blocked in /etc/hosts.
constexpr std::string_view kNonChat[] = {
    "anthropic.com", "api-docs.deepseek.com", "auth.openai.com", "auth0.openai.com",
    "docs.anthropic.com", "docs.github.com", "help.openai.com", "openai.com",
    "platform.deepseek.com", "platform.openai.com", "status.anthropic.com", "status.openai.com",
    "support.anthropic.com", "www.anthropic.com", "www.openai.com",
};

// Every Google Search country domain.
constexpr std::string_view kGoogleSearch[] = {
    "google.com", "google.ad", "google.ae", "google.com.af", "google.com.ag", "google.al",
    "google.am", "google.co.ao", "google.com.ar", "google.as", "google.at", "google.com.au",
    "google.az", "google.ba", "google.com.bd", "google.be", "google.bf", "google.bg",
    "google.com.bh", "google.bi", "google.bj", "google.com.bn", "google.com.bo",
    "google.com.br", "google.bs", "google.bt", "google.co.bw", "google.by", "google.com.bz",
    "google.ca", "google.cd", "google.cf", "google.cg", "google.ch", "google.ci",
    "google.co.ck", "google.cl", "google.cm", "google.cn", "google.com.co", "google.co.cr",
    "google.com.cu", "google.cv", "google.com.cy", "google.cz", "google.de", "google.dj",
    "google.dk", "google.dm", "google.com.do", "google.dz", "google.com.ec", "google.ee",
    "google.com.eg", "google.es", "google.com.et", "google.fi", "google.com.fj", "google.fm",
    "google.fr", "google.ga", "google.ge", "google.gg", "google.com.gh", "google.com.gi",
    "google.gl", "google.gm", "google.gr", "google.com.gt", "google.gy", "google.com.hk",
    "google.hn", "google.hr", "google.ht", "google.hu", "google.co.id", "google.ie",
    "google.co.il", "google.im", "google.co.in", "google.iq", "google.is", "google.it",
    "google.je", "google.com.jm", "google.jo", "google.co.jp", "google.co.ke", "google.com.kh",
    "google.ki", "google.kg", "google.co.kr", "google.com.kw", "google.kz", "google.la",
    "google.com.lb", "google.li", "google.lk", "google.co.ls", "google.lt", "google.lu",
    "google.lv", "google.com.ly", "google.co.ma", "google.md", "google.me", "google.mg",
    "google.mk", "google.ml", "google.com.mm", "google.mn", "google.com.mt", "google.mu",
    "google.mv", "google.mw", "google.com.mx", "google.com.my", "google.co.mz", "google.com.na",
    "google.com.ng", "google.com.ni", "google.ne", "google.nl", "google.no", "google.com.np",
    "google.nr", "google.nu", "google.co.nz", "google.com.om", "google.com.pa", "google.com.pe",
    "google.com.pg", "google.com.ph", "google.com.pk", "google.pl", "google.pn",
    "google.com.pr", "google.ps", "google.pt", "google.com.py", "google.com.qa", "google.ro",
    "google.ru", "google.rw", "google.com.sa", "google.com.sb", "google.sc", "google.se",
    "google.com.sg", "google.sh", "google.si", "google.sk", "google.com.sl", "google.sn",
    "google.so", "google.sm", "google.sr", "google.st", "google.com.sv", "google.td",
    "google.tg", "google.co.th", "google.com.tj", "google.tl", "google.tm", "google.tn",
    "google.to", "google.com.tr", "google.tt", "google.com.tw", "google.co.tz", "google.com.ua",
    "google.co.ug", "google.co.uk", "google.com.uy", "google.co.uz", "google.com.vc",
    "google.co.ve", "google.co.vi", "google.com.vn", "google.com.vu", "google.ws", "google.rs",
    "google.co.za", "google.co.zm", "google.co.zw", "google.cat",
};

// Domains that redirect to DuckDuckGo.
constexpr std::string_view kDuckAliases[] = {
    "duck.com", "duck.co", "duckgo.com", "ddg.gg", "ddg.co", "duckduckgo.ca", "duckduckgo.co",
    "duckduckgo.co.uk", "duckduckgo.com.mx", "duckduckgo.com.tw", "duckduckgo.de",
    "duckduckgo.nl", "duckduckgo.org", "duckduckgo.pl", "duckduckgo.se", "duckduckgo.uk",
    "duckduckgo.ai",
};

// DuckDuckGo search front ends other than the main site.
constexpr std::string_view kDuckSearchHosts[] = {
    "safe.duckduckgo.com", "start.duckduckgo.com", "html.duckduckgo.com", "lite.duckduckgo.com",
    "links.duckduckgo.com",
};

// DuckDuckGo hosts that get narrow no-AI exceptions in the Firefox policy.
constexpr std::string_view kFirefoxDuckHosts[] = {
    "duckduckgo.com", "www.duckduckgo.com", "html.duckduckgo.com", "lite.duckduckgo.com",
    "start.duckduckgo.com", "safe.duckduckgo.com",
};

// Default allow-list of a strict session.
constexpr std::string_view kDefaultAllowed[] = {
    "*.codeforces.com", "*.codeforces.org", "sta.codeforces.com", "userpic.codeforces.org",
    "*.atcoder.jp", "img.atcoder.jp", "atcoder.jp", "kenkoooo.com", "*.cses.fi", "cses.fi", "*.codechef.com",
    "codechef.com", "www.codechef.com", "cdn.codechef.com", "*.kattis.com", "open.kattis.com",
    "*.vjudge.net", "vjudge.net", "*.leetcode.com", "leetcode.com", "assets.leetcode.com",
    "*.usaco.guide", "usaco.guide", "usaco-guide.firebaseio.com", "*.cp-algorithms.com",
    "cp-algorithms.com", "*.cppreference.com", "en.cppreference.com", "cppreference.com",
    "*.cplusplus.com", "cplusplus.com", "docs.python.org", "raw.githubusercontent.com",
    "api.github.com", "judge.yosupo.jp", "onlinejudge.org", "www.luogu.com.cn",
    "challenges.cloudflare.com", "cdnjs.cloudflare.com", "cdn.jsdelivr.net", "unpkg.com",
    "ajax.googleapis.com", "fonts.googleapis.com", "fonts.gstatic.com", "licensebuttons.net",
};

// Path prefixes of Google AI Mode.
constexpr std::string_view kGoogleAiPaths[] = {
    "/ai", "/async/folif", "/async/folwr", "/async/folsrch",
};

// Search engines whose AI lives under path prefixes.
constexpr std::string_view kBingHosts[] = {
    "bing.com", "www.bing.com",
};
constexpr std::string_view kBingAiPaths[] = {
    "/copilotsearch", "/chat", "/copilot", "/turing", "/sydney",
};
constexpr std::string_view kYandexHosts[] = {
    "ya.ru", "yandex.ru", "yandex.com",
};
constexpr std::string_view kYandexAiPaths[] = {
    "/ai", "/alice", "/chat", "/neuro", "/gpt",
};

std::vector<std::string> with_www(List base) {
    std::vector<std::string> all;
    all.reserve(2 * base.size());
    for (const auto host : base) {
        all.emplace_back(host);
        all.push_back("www." + std::string(host));
    }
    std::ranges::sort(all);
    const auto repeated = std::ranges::unique(all);
    all.erase(repeated.begin(), repeated.end());
    return all;
}

}  // namespace

bool within(std::string_view host, std::string_view domain) {
    if (host == domain) return true;
    return host.size() > domain.size() && host.ends_with(domain) &&
           host[host.size() - domain.size() - 1] == '.';
}

const std::vector<std::string>& ai_domains() {
    static const std::vector<std::string> all = with_www(kAiBase);
    return all;
}

const std::vector<std::string>& blocked_domains() {
    static const std::vector<std::string> blocked = [] {
        std::vector<std::string> result;
        std::ranges::copy_if(ai_domains(), std::back_inserter(result), [](const std::string& host) {
            return std::ranges::find(kNonChat, host) == std::end(kNonChat);
        });
        return result;
    }();
    return blocked;
}

List non_chat() { return kNonChat; }
List google_search() { return kGoogleSearch; }
List google_ai_paths() { return kGoogleAiPaths; }
List duck_aliases() { return kDuckAliases; }
List duck_search_hosts() { return kDuckSearchHosts; }
List firefox_duck_hosts() { return kFirefoxDuckHosts; }
List default_allowed() { return kDefaultAllowed; }

const std::vector<PathRule>& extra_ai_paths() {
    static const std::vector<PathRule> rules = [] {
        std::vector<PathRule> result;
        for (const auto host : kBingHosts)
            for (const auto prefix : kBingAiPaths) result.push_back({host, prefix});
        for (const auto host : kYandexHosts)
            for (const auto prefix : kYandexAiPaths) result.push_back({host, prefix});
        return result;
    }();
    return rules;
}

}  // namespace cpcoach::domains
