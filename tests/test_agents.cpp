#include "core/agents.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using cpcoach::match_agent;
using Argv = std::vector<std::string>;

TEST(Agents, CommandLineAgentsAreRecognised) {
    const std::pair<std::string, Argv> cases[] = {
        {"/usr/bin/node", {"node", "/usr/lib/node_modules/@anthropic-ai/claude-code/cli.js"}},
        {"/home/u/.local/bin/claude", {"/home/u/.local/bin/claude"}},
        {"/usr/bin/devin", {"devin"}},
        {"/usr/bin/codex", {"codex"}},
        {"/usr/bin/node", {"node", "/x/@openai/codex/bin/codex.js"}},
        {"/usr/bin/node", {"node", "/x/@google/gemini-cli/index.js"}},
        {"/usr/bin/node", {"node", "/x/@github/copilot/index.js"}},
        {"/usr/bin/node", {"node", "/x/@sourcegraph/amp/index.js"}},
        {"/usr/bin/gh", {"gh", "copilot", "suggest"}},
        {"/usr/bin/python3", {"python3", "-m", "aider"}},
        {"/usr/bin/dash", {"/bin/sh", "/tmp/claude"}},
    };
    for (const auto& [executable, argv] : cases) EXPECT_TRUE(match_agent(executable, argv)) << argv.back();
}

TEST(Agents, LookalikesAreNotAgents) {
    const Argv cases[] = {
        {"g++", "claude.cpp"}, {"vim", "devin-notes.txt"}, {"python3", "cp-coach.py"},
        {"node", "/x/@anthropic-ai/claude-code-notes/cli.js"}, {"bash", "-c", "claude"},
        {"python3", "claude.cpp"}, {"gh", "issue"}, {"devin", "serve-web"}, {"devin-remote"}, {"studio"}, {"lm"},
    };
    for (const auto& argv : cases) EXPECT_FALSE(match_agent("/usr/bin/" + argv[0], argv)) << argv[0];
}

TEST(Agents, AppImagesAndNativeBuilds) {
    for (const std::string name : {"Jan_0.8.8_amd64.AppImage", "LM-Studio-0.3.9-x64.AppImage", "GPT4All.AppImage",
                                   "Msty.AppImage", "AnythingLLM.AppImage", "Ollama.AppImage",
                                   "Cherry-Studio-1.0.0.AppImage", "Chatbox.AppImage"})
        EXPECT_TRUE(match_agent("/tmp/.mount_test/AppRun", Argv{"AppRun"}, "/home/u/" + name)) << name;

    EXPECT_TRUE(match_agent("/tmp/.mount_Jan123/Jan", Argv{"Jan"}));
    EXPECT_TRUE(match_agent("/home/u/.local/share/claude/versions/2.1.38", Argv{"claude"}));
    EXPECT_TRUE(match_agent("/x/vendor/x86_64-unknown-linux-musl/codex/codex", Argv{"codex"}));
    EXPECT_TRUE(match_agent("/x/copilot-linux-x64/copilot", Argv{"copilot"}));
    EXPECT_EQ(match_agent("/tmp/.mount_JanX6aB34/AppRun", Argv{"AppRun"}), "AppImage de IA");

    EXPECT_FALSE(match_agent("/tmp/.mount_editor/AppRun", Argv{"AppRun"}, "/home/u/TextEditor.AppImage"));
    EXPECT_FALSE(match_agent("/usr/bin/g++", Argv{"g++", "Jan.AppImage.cpp"}));
    EXPECT_FALSE(match_agent("/tmp/.mount_EditorX6aB34/AppRun", Argv{"AppRun"}));
}

TEST(Agents, ReportsTheAgentName) {
    EXPECT_EQ(match_agent("/usr/bin/node", Argv{"node", "/x/@anthropic-ai/claude-code/cli.js"}), "claude-code");
    EXPECT_EQ(match_agent("/usr/bin/gh", Argv{"gh", "copilot"}), "gh copilot");
    EXPECT_EQ(match_agent("/usr/bin/python3.12", Argv{"python3.12", "-m", "llm"}), "llm");
    EXPECT_EQ(match_agent("/opt/Claude", Argv{}), "claude");
}

TEST(Agents, ProcessWithoutCommandLineUsesExecutableThenAppImage) {
    EXPECT_FALSE(match_agent("", Argv{}));
    EXPECT_EQ(match_agent("", Argv{}, "/home/u/Ollama.AppImage"), "ollama.appimage");
}
