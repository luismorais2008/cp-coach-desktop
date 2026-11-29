#include "core/atcoder.hpp"

#include "core/text.hpp"

#include <cstdio>
#include <ctime>
#include <optional>
#include <string>

namespace cpcoach {
namespace {

// The text between `open` and `close` after `from`; `from` moves past it.
std::optional<std::string_view> between(std::string_view text, std::size_t& from, std::string_view open, std::string_view close) {
    const auto start = text.find(open, from);
    if (start == std::string_view::npos) return std::nullopt;
    const auto end = text.find(close, start + open.size());
    if (end == std::string_view::npos) return std::nullopt;
    from = end + close.size();
    return text.substr(start + open.size(), end - start - open.size());
}

// "2026-12-05 21:00:00+0900" as Unix seconds.
std::optional<long long> start_time(std::string_view text) {
    std::tm tm{};
    int zone_hours = 0, zone_minutes = 0;
    char sign = 0;
    const std::string copy(text);
    if (std::sscanf(copy.c_str(), "%d-%d-%d %d:%d:%d%c%2d%2d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday, &tm.tm_hour, &tm.tm_min, &tm.tm_sec, &sign,
                    &zone_hours, &zone_minutes) != 9 ||
        (sign != '+' && sign != '-'))
        return std::nullopt;
    tm.tm_year -= 1900;
    tm.tm_mon -= 1;
    const long long offset = (zone_hours * 60 + zone_minutes) * 60;
    return static_cast<long long>(::timegm(&tm)) - (sign == '+' ? offset : -offset);
}

std::string unescape(std::string_view text) {
    std::string result(text);
    for (const auto& [from, to] : {std::pair<std::string_view, std::string_view>{"&lt;", "<"}, {"&gt;", ">"}, {"&#34;", "\""}, {"&quot;", "\""}, {"&#39;", "'"}, {"&amp;", "&"}})
        for (std::size_t at = 0; (at = result.find(from, at)) != std::string::npos; at += to.size()) result.replace(at, from.size(), to);
    return result;
}

}  // namespace

Json atcoder_upcoming(std::string_view html) {
    Json contests = Json::array();
    // "action" holds the contests going on (not on the page when there is none), "upcoming" the ones to come
    for (const std::string_view table_id : {"id=\"contest-table-action\"", "id=\"contest-table-upcoming\""}) {
        const auto table = html.find(table_id);
        if (table == std::string_view::npos) continue;
        const auto end = html.find("id=\"contest-table-", table + 1);
        const std::string_view row = html.substr(table, end == std::string_view::npos ? end : end - table);
        std::size_t at = 0;
        for (;;) {
            const auto row_start = row.find("<tr>", at);
            if (row_start == std::string_view::npos) break;
            const auto row_end = row.find("</tr>", row_start);
            if (row_end == std::string_view::npos) break;
            const std::string_view cells = row.substr(row_start, row_end - row_start);
            at = row_end + 5;
            std::size_t in = 0;
            const auto when = between(cells, in, "<time", "</time>");
            if (!when || cells.find("title=\"Algorithm\"") == std::string_view::npos) continue;
            const auto start = start_time(when->substr(std::min(when->size(), when->find('>') + 1)));
            const auto id = between(cells, in, "href=\"/contests/", "\"");
            const auto name = between(cells, in, ">", "</a>");
            const auto length = between(cells, in, "<td class=\"text-center\">", "</td>");
            int hours = 0, minutes = 0;
            if (!start || !id || id->empty() || !name || !length || std::sscanf(std::string(*length).c_str(), "%d:%d", &hours, &minutes) != 2) continue;
            contests.push_back(Json{{"id", std::string(*id)}, {"name", unescape(trim(*name))}, {"t", *start}, {"d", (hours * 60 + minutes) * 60}});
        }
    }
    return contests;
}

}  // namespace cpcoach
