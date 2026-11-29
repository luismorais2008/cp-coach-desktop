#pragma once

#include "monitor/processes.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace cpcoach {

// A browser history database and the label it is reported under,
// e.g. {"/home/u/.config/chromium/Default/History", "Chromium: /home/u/.config/chromium/Default"}.
struct HistorySource {
    std::string path;
    std::string browser;
    auto operator<=>(const HistorySource&) const = default;
};

struct Visit {
    std::string url;
    double time = 0;  // seconds since the epoch
};

// The history databases of every Chromium-family and Firefox profile found
// under `home`, plus the profiles of running Firefox processes. Sorted.
std::vector<HistorySource> history_sources(const std::filesystem::path& home, const ProcessTable& processes);

// Visits to AI services between `start` and `end`, read from a private copy
// of the database (the browser keeps the original locked).
// Throws SqliteError or std::filesystem::filesystem_error.
std::vector<Visit> ai_visits(const std::filesystem::path& database, double start, double end);

}  // namespace cpcoach
