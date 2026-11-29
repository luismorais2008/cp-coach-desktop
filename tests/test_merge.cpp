#include "core/merge.hpp"

#include "core/error.hpp"

#include <gtest/gtest.h>

using namespace cpcoach;

namespace {

Json J(const char* text) { return Json::parse(text); }

struct Merged {
    Json value;
    int conflicts = 0;
};

Merged merge(const char* base, const char* ours, const char* theirs) {
    Merged result;
    if (base) {
        const Json old = J(base);
        result.value = merge3(&old, J(ours), J(theirs), result.conflicts);
    } else {
        result.value = merge3(nullptr, J(ours), J(theirs), result.conflicts);
    }
    return result;
}

std::string file(const Json& data, const char* rev = "r1") {
    return dumps(Json{{"cptools", 1}, {"rev", rev}, {"data", data}});
}

}  // namespace

TEST(Merge3, OneSideChangedTakesThatSide) {
    EXPECT_EQ(merge("1", "2", "1").value, J("2"));
    EXPECT_EQ(merge("1", "1", "3").value, J("3"));
    EXPECT_EQ(merge("1", "2", "2").conflicts, 0);
}

TEST(Merge3, BothChangedAPlainValueKeepsOursAndCounts) {
    const auto merged = merge("1", "2", "3");
    EXPECT_EQ(merged.value, J("2"));
    EXPECT_EQ(merged.conflicts, 1);
}

TEST(Merge3, ObjectsMergeKeyByKeyAndKeepOrder) {
    const auto merged = merge(R"({"a":1,"b":1,"c":1})", R"({"a":2,"b":1,"c":1,"mine":5})", R"({"b":7,"c":1,"theirs":6})");
    EXPECT_EQ(dumps(merged.value), R"({"a":2,"b":7,"c":1,"mine":5,"theirs":6})");  // an edit beats a deletion
    EXPECT_EQ(merged.conflicts, 0);
    EXPECT_EQ(dumps(merge(R"({"a":1})", R"({"a":1,"z":1})", R"({})").value), R"({"z":1})");
}

TEST(Merge3, DeletionSurvivesUnlessTheOtherSideEditedTheValue) {
    EXPECT_EQ(dumps(merge(R"({"a":1,"b":2})", R"({"b":2})", R"({"a":1,"b":3})").value), R"({"b":3})");
    EXPECT_EQ(dumps(merge(R"({"a":1})", R"({})", R"({"a":2})").value), R"({"a":2})");
}

TEST(Merge3, RecordListsMergeById) {
    const auto merged = merge(R"([{"id":1,"v":"a"},{"id":2,"v":"b"}])",
                              R"([{"id":1,"v":"A"},{"id":2,"v":"b"},{"id":3,"v":"mine"}])",
                              R"([{"id":2,"v":"B"},{"id":4,"v":"theirs"}])");
    EXPECT_EQ(dumps(merged.value), R"([{"id":1,"v":"A"},{"id":2,"v":"B"},{"id":3,"v":"mine"},{"id":4,"v":"theirs"}])");
    EXPECT_EQ(merged.conflicts, 0);
}

TEST(Merge3, TimestampedRecordsStayNewestFirst) {
    const auto merged = merge(R"([{"ts":10}])", R"([{"ts":30},{"ts":10}])", R"([{"ts":20},{"ts":10}])");
    EXPECT_EQ(dumps(merged.value), R"([{"ts":30},{"ts":20},{"ts":10}])");
}

TEST(Merge3, ListsWithoutIdentifiersConflict) {
    const auto merged = merge("[1,2]", "[1,2,3]", "[1,2,4]");
    EXPECT_EQ(merged.value, J("[1,2,3]"));
    EXPECT_EQ(merged.conflicts, 1);
}

TEST(Merge3, NoCommonVersionKeepsEverything) {
    const auto merged = merge(nullptr, R"({"a":1,"list":[{"id":1}]})", R"({"b":2,"list":[{"id":2}]})");
    EXPECT_EQ(dumps(merged.value), R"({"a":1,"list":[{"id":1},{"id":2}],"b":2})");
    EXPECT_EQ(merged.conflicts, 0);
}

TEST(MergeFiles, EntriesAreMergedInsideTheirJsonText) {
    const Json base = {{"cards", R"([{"id":1,"q":"a"}])"}, {"goal", R"("x")"}};
    const Json ours = {{"cards", R"([{"id":1,"q":"a"},{"id":2,"q":"b"}])"}, {"goal", R"("x")"}};
    const Json theirs = {{"cards", R"([{"id":1,"q":"A"}])"}, {"goal", R"("y")"}, {"new", "1"}};
    const auto merged = merge_files(file(base), file(ours), file(theirs));
    const Json data = (*parse_json(merged.text))["data"];
    EXPECT_EQ(data["cards"], R"([{"id":1,"q":"A"},{"id":2,"q":"b"}])");
    EXPECT_EQ(data["goal"], R"("y")");
    EXPECT_EQ(data["new"], "1");
    EXPECT_EQ(merged.conflicts, 0);
}

TEST(MergeFiles, ResultIsAFreshRevisionOfTheSameFormat) {
    const auto merged = merge_files("", file({{"a", "1"}}), file({{"a", "1"}}, "r2"));
    const Json result = *parse_json(merged.text);
    EXPECT_EQ(result["cptools"], 1);
    EXPECT_EQ(result["rev"].get<std::string>().size(), 14u);
    EXPECT_NE(result["rev"], "r1");
    EXPECT_EQ(result["saved"].get<std::string>().size(), 24u);
    EXPECT_EQ(dumps(result["data"]), R"({"a":"1"})");
}

TEST(MergeFiles, UnreadableEntryKeepsOursAndCounts) {
    const auto merged = merge_files(file({{"a", "1"}}), file({{"a", "{bad"}}), file({{"a", "2"}}));
    EXPECT_EQ((*parse_json(merged.text))["data"]["a"], "{bad");
    EXPECT_EQ(merged.conflicts, 1);
}

TEST(MergeFiles, InvalidFilesCountAsEmpty) {
    const auto merged = merge_files("not json", "[]", file({{"a", "1"}}));
    EXPECT_EQ(dumps((*parse_json(merged.text))["data"]), R"({"a":"1"})");
}

TEST(FileRevision, ReadsRev) {
    EXPECT_EQ(file_revision(R"({"rev":"abc"})"), "abc");
    EXPECT_FALSE(file_revision(""));
    EXPECT_FALSE(file_revision("nope"));
    EXPECT_FALSE(file_revision("[1]"));
    EXPECT_NE(new_revision(), new_revision());
}

TEST(MergeSessions, UnionOrderedByStartAndOwnerCopyWins) {
    const Json local = J(R"([{"id":"b","start":2,"n":"local"},{"id":"a","start":1,"machine_id":"here","n":"local"}])");
    const Json cloud = J(R"([{"id":"a","start":1,"machine_id":"here","n":"cloud"},
                             {"id":"c","start":3,"machine_id":"other","history_rescans":[5]}])");
    const Json merged = merge_sessions(local, cloud, "laptop", "here");
    ASSERT_EQ(merged.size(), 3u);
    EXPECT_EQ(merged[0]["n"], "local");            // this computer ran "a"
    EXPECT_EQ(merged[1]["machine"], "laptop");     // new local session gets labelled
    EXPECT_EQ(merged[1]["machine_id"], "here");
    EXPECT_EQ(merged[2]["history_rescans"], Json::array());  // not ours to rescan
}

TEST(MergeSessions, AnotherComputersCopyIsNotOverwritten) {
    const Json local = J(R"([{"id":"a","start":1,"machine_id":"other","n":"stale"}])");
    const Json cloud = J(R"([{"id":"a","start":1,"machine_id":"other","n":"cloud"}])");
    EXPECT_EQ(merge_sessions(local, cloud, "laptop", "here")[0]["n"], "cloud");
}

TEST(DatabaseUrl, AcceptsFirebaseAndLocalEmulator) {
    EXPECT_EQ(validate_database_url(" https://p-default-rtdb.firebaseio.com/ "), "https://p-default-rtdb.firebaseio.com");
    EXPECT_EQ(validate_database_url("https://p.europe-west1.firebasedatabase.app"), "https://p.europe-west1.firebasedatabase.app");
    EXPECT_EQ(validate_database_url("http://127.0.0.1:9000"), "http://127.0.0.1:9000");
    EXPECT_EQ(validate_database_url("\u00a0 https://p.firebaseio.com/\u00a0\n"), "https://p.firebaseio.com");
}

TEST(DatabaseUrl, RejectsEverythingElse) {
    for (const char* url : {"", "http://p.firebaseio.com", "https://evil.com/x.firebaseio.com", "https://firebaseio.com",
                            "https://u@p.firebaseio.com", "https://p.firebaseio.com/path", "https://p.firebaseio.com?x=1",
                            "https://localhost", "p.firebaseio.com"})
        EXPECT_THROW(validate_database_url(url), UserError) << url;
}
