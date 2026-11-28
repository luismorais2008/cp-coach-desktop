#include "core/agents.hpp"

#include "core/text.hpp"

#include <algorithm>
#include <array>
#include <regex>
#include <vector>

namespace cpcoach {
namespace {

constexpr std::string_view kAgentNames[] = {
    "claude", "devin", "codex", "gemini", "aider", "aider-chat", "copilot", "opencode", "cursor-agent",
    "goose", "crush", "amp", "qwen", "qwen-code", "llm", "ollama", "chatgpt", "lm-studio", "cursor",
    "windsurf", "jan", "jan-desktop", "gpt4all", "gpt4all-chat", "msty", "anythingllm",
    "anythingllm-desktop", "cherry-studio", "cherry-studio-app", "chatbox", "chatbox-ce", "lm studio",
    "cherry studio", "lmstudio", "cherrystudio", "claude-desktop", "chatgpt-desktop",
};

// npm packages of agents that run as "node .../<scope>/<package>/...".
struct Package {
    std::string_view scope, name;
};
constexpr Package kAgentPackages[] = {
    {"@anthropic-ai", "claude-code"}, {"@openai", "codex"},    {"@google", "gemini-cli"},
    {"@github", "copilot"},           {"@sourcegraph", "amp"}, {"@qwen-code", "qwen-code"},
};

constexpr std::string_view kPythonModules[] = {"aider", "llm", "goose"};

// Components of a path, without empty and "." ones.
std::vector<std::string_view> components(std::string_view path) {
    std::vector<std::string_view> parts;
    for (const auto part : split(path, '/'))
        if (!part.empty() && part != ".") parts.push_back(part);
    return parts;
}

std::string_view file_name(std::string_view path) {
    const auto parts = components(path);
    return parts.empty() ? std::string_view() : parts.back();
}

bool adjacent(const std::vector<std::string_view>& parts, std::string_view first, std::string_view second) {
    for (std::size_t i = 0; i + 1 < parts.size(); ++i)
        if (parts[i] == first && parts[i + 1] == second) return true;
    return false;
}

bool matches(std::string_view text, const std::regex& pattern) {
    return std::regex_match(text.begin(), text.end(), pattern);
}

std::optional<std::string> candidate(std::string_view value) {
    static const std::regex appimage(
        R"((jan|lm[- _]?studio|gpt4all|msty|anythingllm|ollama|cherry[- _]?studio|chatbox)(?:[-_ ]v?\d[\w.\-]*)?\.appimage)");
    static const std::regex native_binary(R"((claude|codex|copilot)(?:-linux-(?:x64|arm64)(?:-(?:musl|gnu))?)?)");
    static const std::regex appimage_mount(
        R"(\.mount_(jan|lm[-_]?studio|gpt4all|msty|anythingllm|ollama|cherry[-_]?studio|chatbox)[a-z0-9]{6})");

    const std::string lowered = to_lower(value);
    const auto parts = components(lowered);
    if (parts.empty()) return std::nullopt;
    const std::string_view name = parts.back();
    if (std::ranges::find(kAgentNames, name) != std::end(kAgentNames)) return std::string(name);
    if (matches(name, appimage) || matches(name, native_binary)) return std::string(name);
    if (std::ranges::any_of(parts, [](auto part) { return matches(part, appimage_mount); }))
        return "AppImage de IA";
    if (adjacent(parts, "claude", "versions")) return "claude";
    for (const auto& package : kAgentPackages)
        if (adjacent(parts, package.scope, package.name)) return std::string(package.name);
    return std::nullopt;
}

bool is_interpreter(std::string_view name) {
    static constexpr std::array<std::string_view, 8> interpreters = {
        "node", "nodejs", "bash", "sh", "dash", "zsh", "python", "python3"};
    return std::ranges::find(interpreters, name) != interpreters.end() || name.starts_with("python3.");
}

}  // namespace

std::optional<std::string> match_agent(std::string_view executable, std::span<const std::string> argv,
                                       std::string_view appimage) {
    const auto first_of = [](std::initializer_list<std::string_view> values) -> std::optional<std::string> {
        for (const auto value : values)
            if (auto name = candidate(value)) return name;
        return std::nullopt;
    };
    if (argv.empty()) return first_of({executable, appimage});

    // VS Code's web IDE server is not the Devin CLI agent.
    if (file_name(argv[0]) == "devin" && argv.size() > 1 && argv[1] == "serve-web") return std::nullopt;
    if (auto name = first_of({executable, argv[0], appimage})) return name;

    // A script run by an interpreter: the agent is the script, or the Python module.
    const std::string interpreter = to_lower(file_name(executable.empty() ? std::string_view(argv[0]) : executable));
    if (is_interpreter(interpreter)) {
        if (argv.size() > 1 && !argv[1].starts_with('-')) return candidate(argv[1]);
        if (interpreter.starts_with("python") && argv.size() > 2 && argv[1] == "-m" &&
            std::ranges::find(kPythonModules, argv[2]) != std::end(kPythonModules))
            return argv[2];
    }
    if (file_name(argv[0]) == "gh" && argv.size() > 1 && argv[1] == "copilot") return "gh copilot";
    return std::nullopt;
}

}  // namespace cpcoach
