#include "core/difficulty.hpp"

#include <gtest/gtest.h>

using namespace cpcoach;

namespace {

const std::string kHead =
    "You are an experienced competitive programming problem setter. Read the problem and its official solution, then give three marks "
    "from 1 to 10, using the whole range:\n- idea: how hard it is to come up with the key observations (1 = immediate, 10 = several deep, "
    "non-obvious insights that few top contestants find).\n- knowledge: how advanced the required algorithms, data structures or "
    "mathematics are (1 = none, 5 = standard techniques such as binary search, DP, DSU, 10 = rare, specialised theory).\n"
    "- implementation: how long and error-prone the code is (1 = a few lines, 10 = hundreds of lines with many cases).\n"
    "Judge the solution, not the topic or the length of the text.\n\n";

// The expected texts come from the study's Python (pilot2.py, "marks") run on the same input.
TEST(Difficulty, PromptIsTheStudys) {
    EXPECT_EQ(difficulty_prompt("  You are given $$$n$$$ numbers, as in 1999B2 and 2249A (2024).\n\n\n\nOutput $$$$$$x$$$$$$ — the answer; 20301 and 12345B stay.\n",
                                "2249B — Title\n[Hint 1]\n\nSort. \n   [Solution]   \n\n\n[not a label] kept\nUse DSU, see 1500C. é2024 ok\n"),
              kHead + "PROBLEM\nYou are given $n$ numbers, as in PROBLEM and PROBLEM (YEAR).\n\nOutput $$x$$ — the answer; 20301 and 12345B stay."
                      "\n\nOFFICIAL SOLUTION\nSort. \n\n[not a label] kept\nUse DSU, see PROBLEM. é2024 ok");
}

TEST(Difficulty, TextsAreCutByCharacters) {
    std::string accents;
    for (int i = 0; i < 9000; ++i) accents += "é";
    const std::string prompt = difficulty_prompt(accents, "No title - 2249B\n[Tutorial]\nx");
    EXPECT_EQ(prompt.size(), kHead.size() + 8049 + 8000);  // 8000 two-byte letters
    EXPECT_TRUE(prompt.ends_with("éé\n\nOFFICIAL SOLUTION\nNo title - PROBLEM\n\nx"));
    EXPECT_TRUE(difficulty_prompt("s", std::string(13000, 'a')).ends_with("OFFICIAL SOLUTION\n" + std::string(12000, 'a')));
}

TEST(Difficulty, RequestIsTheStudys) {
    EXPECT_EQ(dumps(difficulty_request("p")),
              R"({"model":"gemma4:12b","prompt":"p","stream":false,"think":false,"format":{"type":"object","properties":{)"
              R"("idea":{"type":"integer","minimum":1,"maximum":10},"knowledge":{"type":"integer","minimum":1,"maximum":10},)"
              R"("implementation":{"type":"integer","minimum":1,"maximum":10}},"required":["idea","knowledge","implementation"]},)"
              R"("options":{"temperature":0,"seed":0,"num_ctx":8192,"num_predict":60}})");
}

TEST(Difficulty, MarksAndRating) {
    const auto marks = difficulty_marks(R"({"response":"{\"idea\": 5, \"knowledge\": 3, \"implementation\": 2}","done":true})");
    ASSERT_TRUE(marks);
    EXPECT_EQ(dumps(*marks), R"({"idea":5,"knowledge":3,"implementation":2})");
    EXPECT_EQ(difficulty_rating(*marks), 1428);  // 208.4 + 5 * 102.9 + 3 * 159.5 + 2 * 113.5
    EXPECT_EQ(difficulty_rating(Json{{"idea", 1}, {"knowledge", 1}, {"implementation", 1}}), 584);
    for (const char* bad : {"", "[]", R"({"response":5})", R"({"response":"no"})", R"({"response":"{\"idea\":5,\"knowledge\":3}"})",
                            R"({"response":"{\"idea\":5,\"knowledge\":3,\"implementation\":11}"})",
                            R"({"response":"{\"idea\":5,\"knowledge\":3,\"implementation\":\"2\"}"})",
                            R"({"response":"{\"idea\":0,\"knowledge\":3,\"implementation\":2}"})"})
        EXPECT_FALSE(difficulty_marks(bad)) << bad;
}

}  // namespace
