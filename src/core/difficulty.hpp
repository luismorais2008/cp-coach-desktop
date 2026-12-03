#pragma once

#include "core/json.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace cpcoach {

// The difficulty of a problem estimated from its text by a local model, as in the
// rating-drift study: three marks from 1 to 10 (idea, knowledge, implementation),
// asked of gemma4:12b through Ollama with the study's prompt and settings, and
// turned into a Codeforces rating by the study's fit on 2024-2026 problems.

inline constexpr std::string_view kDifficultyModel = "gemma4:12b";
inline constexpr std::string_view kDifficultyModelId = "6114515d63c1";  // the digest the study's marks came from

// The study's prompt for one problem. The texts are cleaned as the study cleaned them
// (problem ids and years hidden, "[Hint]"-like lines dropped) and cut to 8000 and
// 12000 characters.
std::string difficulty_prompt(std::string_view statement, std::string_view editorial);

// The body of Ollama's POST /api/generate for that prompt.
Json difficulty_request(const std::string& prompt);

// {"idea", "knowledge", "implementation"} from Ollama's answer; nothing when the
// answer does not carry three integers from 1 to 10.
std::optional<Json> difficulty_marks(std::string_view answer);

// 208 + 103 idea + 159 knowledge + 113 implementation, rounded.
int difficulty_rating(const Json& marks);

}  // namespace cpcoach
