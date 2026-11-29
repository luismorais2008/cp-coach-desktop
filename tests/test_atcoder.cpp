#include "core/atcoder.hpp"

#include <gtest/gtest.h>

using namespace cpcoach;

namespace {

const char* kPage = R"(<div id="contest-table-daily"><table><tbody>
<tr><td class="text-center"><a href='x'><time class='fixtime fixtime-full'>2020-01-01 21:00:00+0900</time></a></td>
<td ><span title="Algorithm">A</span> <a href="/contests/abc001">Old</a></td><td class="text-center">01:40</td></tr></tbody></table></div>
<div id="contest-table-action"><table><tbody>
<tr><td class="text-center"><a href='x'><time class='fixtime fixtime-full'>2026-11-29 21:00:00+0900</time></a></td>
<td ><span title="Algorithm">A</span> <a href="/contests/arc200">Running</a></td><td class="text-center">02:00</td></tr></tbody></table></div>
<div id="contest-table-upcoming"><h3>Upcoming Contests</h3><table>
<thead><tr><th>Start Time</th><th>Contest Name</th></tr></thead><tbody>
			<tr>
				<td class="text-center"><a href='http://www.timeanddate.com/worldclock/fixedtime.html?iso=20261205T2100&p1=248' target='blank'><time class='fixtime fixtime-full'>2026-12-05 21:00:00+0900</time></a></td>
				<td ><span aria-hidden='true' data-toggle='tooltip' data-placement='top' title="Algorithm">Ⓐ</span><span class="user-blue">◉</span> <a href="/contests/abc487">AtCoder Beginner Contest 487</a></td>
				<td class="text-center">01:40</td>
				<td class="text-center"> - 1999</td>
			</tr>
			<tr>
				<td class="text-center"><a href='x'><time class='fixtime fixtime-full'>2026-12-06 15:00:00+0900</time></a></td>
				<td ><span title="Heuristic">Ⓗ</span> <a href="/contests/ahc070">Heuristic 70</a></td>
				<td class="text-center">04:00</td>
			</tr>
			<tr>
				<td class="text-center"><a href='x'><time class='fixtime fixtime-full'>2026-12-13 12:30:00-0100</time></a></td>
				<td ><span title="Algorithm">Ⓐ</span> <a href="/contests/agc080">Q &amp; A &lt;Grand&gt;</a></td>
				<td class="text-center">100:05</td>
			</tr>
			<tr><td><time>soon</time></td><td><span title="Algorithm"></span><a href="/contests/bad">Bad</a></td><td class="text-center">01:00</td></tr>
</tbody></table></div>
<div id="contest-table-recent"><table><tbody>
<tr><td class="text-center"><time class='fixtime'>2026-11-28 21:00:00+0900</time></td>
<td ><span title="Algorithm">A</span> <a href="/contests/abc486">Recent</a></td><td class="text-center">01:40</td></tr></tbody></table></div>)";

}  // namespace

TEST(AtCoder, ReadsTheUpcomingAlgorithmContests) {
    const Json contests = atcoder_upcoming(kPage);
    ASSERT_EQ(contests.size(), 3u);
    EXPECT_EQ(contests[0], (Json{{"id", "arc200"}, {"name", "Running"}, {"t", 1795953600}, {"d", 7200}}));
    EXPECT_EQ(contests[1], (Json{{"id", "abc487"}, {"name", "AtCoder Beginner Contest 487"}, {"t", 1796472000}, {"d", 6000}}));
    EXPECT_EQ(contests[2], (Json{{"id", "agc080"}, {"name", "Q & A <Grand>"}, {"t", 1797168600}, {"d", 360300}}));
}

TEST(AtCoder, AnUnknownPageGivesNothing) {
    EXPECT_EQ(atcoder_upcoming(""), Json::array());
    EXPECT_EQ(atcoder_upcoming("<html>maintenance</html>"), Json::array());
    EXPECT_EQ(atcoder_upcoming("<div id=\"contest-table-upcoming\"><tr><td><time>2026-12-05 21:00:00+0900</time>"), Json::array());
}
