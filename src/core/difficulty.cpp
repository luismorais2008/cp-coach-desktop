#include "core/difficulty.hpp"

#include "core/text.hpp"

#include <cmath>
#include <iterator>
#include <regex>

namespace cpcoach {
namespace {

constexpr std::size_t kMaxStatement = 8000, kMaxTutorial = 12000;
constexpr const char* kMarks[] = {"idea", "knowledge", "implementation"};

// The first `count` characters of UTF-8 text.
std::string_view head(std::string_view text, std::size_t count) {
    std::size_t at = 0;
    for (; at < text.size(); ++at)
        if ((static_cast<unsigned char>(text[at]) & 0xC0) != 0x80 && count-- == 0) break;
    return text.substr(0, at);
}

// Replaces whole words matching `word`. A letter outside ASCII is part of a word, as in the study's Python.
std::string replace_words(const std::string& text, const std::regex& word, std::string_view with) {
    const auto letter = [&](std::ptrdiff_t at) { return at >= 0 && at < std::ssize(text) && static_cast<unsigned char>(text[static_cast<std::size_t>(at)]) >= 0x80; };
    std::string result;
    std::ptrdiff_t done = 0;
    for (std::sregex_iterator match(text.begin(), text.end(), word), end; match != end; ++match) {
        const std::ptrdiff_t from = match->position(), to = from + match->length();
        if (letter(from - 1) || letter(to)) continue;
        result.append(text, static_cast<std::size_t>(done), static_cast<std::size_t>(from - done)).append(with);
        done = to;
    }
    return result.append(text, static_cast<std::size_t>(done));
}

std::string clean(std::string_view text) {
    static const std::regex label(R"(^\s*\[(?:Hint|Solution|Tutorial|Editorial|Idea|Note|Proof|Answer)[^\]\n]{0,30}\]\s*$)",
                                  std::regex::ECMAScript | std::regex::multiline);
    static const std::regex problem(R"(\b\d{3,4}[A-Z]\d?\b)"), year(R"(\b20[0-2]\d\b)"), blank(R"(\n{3,})");
    std::string result = std::regex_replace(std::string(text), label, "");
    result = replace_words(result, problem, "PROBLEM");
    result = replace_words(result, year, "YEAR");
    for (std::size_t at = 0; (at = result.find("$$$", at)) != std::string::npos; ++at) result.replace(at, 3, "$");
    result = std::regex_replace(result, blank, "\n\n");
    return std::string(trim(result));
}

// A first line like "2249B - Name" is the tutorial's own title.
std::string clean_tutorial(std::string_view text) {
    static const std::regex title(R"(^\s*\d{3,4}[A-Z]\d?\s*(?:[-.:]|\xE2\x80\x94|\xE2\x80\x93))");
    text = trim(text);
    const auto end = text.find('\n');
    const std::string first(text.substr(0, end));
    if (std::regex_search(first, title)) text = end == std::string_view::npos ? std::string_view() : text.substr(end + 1);
    return clean(text);
}

}  // namespace

std::string difficulty_prompt(std::string_view statement, std::string_view editorial) {
    std::string prompt =
        "You are an experienced competitive programming problem setter. "
        "Read the problem and its official solution, then give three marks from 1 to 10, using the whole range:\n"
        "- idea: how hard it is to come up with the key observations (1 = immediate, 10 = several deep, "
        "non-obvious insights that few top contestants find).\n"
        "- knowledge: how advanced the required algorithms, data structures or mathematics are (1 = none, "
        "5 = standard techniques such as binary search, DP, DSU, 10 = rare, specialised theory).\n"
        "- implementation: how long and error-prone the code is (1 = a few lines, 10 = hundreds of lines "
        "with many cases).\n"
        "Judge the solution, not the topic or the length of the text.\n\n";
    prompt += "PROBLEM\n";
    prompt += head(clean(statement), kMaxStatement);
    prompt += "\n\nOFFICIAL SOLUTION\n";
    prompt += head(clean_tutorial(editorial), kMaxTutorial);
    return prompt;
}

Json difficulty_request(const std::string& prompt) {
    Json marks = Json::object();
    for (const char* mark : kMarks) marks[mark] = {{"type", "integer"}, {"minimum", 1}, {"maximum", 10}};
    return {{"model", kDifficultyModel},
            {"prompt", prompt},
            {"stream", false},
            {"think", false},
            {"format", {{"type", "object"}, {"properties", marks}, {"required", kMarks}}},
            {"options", {{"temperature", 0}, {"seed", 0}, {"num_ctx", 8192}, {"num_predict", 60}}}};
}

std::optional<Json> difficulty_marks(std::string_view answer) {
    const auto reply = parse_json(answer);
    if (!reply || !reply->is_object()) return std::nullopt;
    const auto text = reply->find("response");
    if (text == reply->end() || !text->is_string()) return std::nullopt;
    const auto given = parse_json(text->get<std::string>());
    if (!given || !given->is_object()) return std::nullopt;
    Json marks = Json::object();
    for (const char* mark : kMarks) {
        const auto value = given->find(mark);
        if (value == given->end() || !value->is_number_integer()) return std::nullopt;
        const auto number = value->get<long long>();
        if (number < 1 || number > 10) return std::nullopt;
        marks[mark] = number;
    }
    return std::optional<Json>(std::move(marks));
}

int difficulty_rating(const Json& marks) {
    return static_cast<int>(std::lround(208.4 + 102.9 * marks.at("idea").get<double>() + 159.5 * marks.at("knowledge").get<double>() +
                                        113.5 * marks.at("implementation").get<double>()));
}

}  // namespace cpcoach
