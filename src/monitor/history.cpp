#include "monitor/history.hpp"

#include "core/text.hpp"
#include "core/url.hpp"
#include "helper/files.hpp"
#include "sys/sqlite.hpp"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <set>

namespace cpcoach {
namespace {

namespace fs = std::filesystem;

constexpr double kWindowsEpoch = 11644473600.0;  // Chromium counts microseconds from 1601

bool is_file(const fs::path& path) {
    std::error_code error;
    return fs::is_regular_file(path, error);
}

// A scratch directory removed with everything in it.
class TemporaryDirectory {
public:
    TemporaryDirectory() {
        std::string name = (fs::temp_directory_path() / "cp-coach-history-XXXXXX").string();
        if (!::mkdtemp(name.data())) throw fs::filesystem_error("mkdtemp", std::error_code(errno, std::generic_category()));
        path_ = name;
    }
    ~TemporaryDirectory() {
        std::error_code error;
        fs::remove_all(path_, error);
    }
    TemporaryDirectory(const TemporaryDirectory&) = delete;
    TemporaryDirectory& operator=(const TemporaryDirectory&) = delete;
    const fs::path& path() const { return path_; }

private:
    fs::path path_;
};

// Profile folders named by the Path= and Default= keys of profiles.ini or installs.ini.
std::vector<fs::path> ini_profiles(const fs::path& file, const fs::path& home) {
    std::vector<fs::path> profiles;
    std::optional<std::string> text;
    try {
        text = helper::read_file(file);
    } catch (const std::system_error&) {  // unreadable: as if it were not there, the other profiles are still found
    }
    if (!text) return profiles;
    std::string path, fallback;
    const auto flush = [&] {
        const std::string& value = path.empty() ? fallback : path;
        if (!value.empty()) profiles.push_back(value.starts_with("~/") ? home / value.substr(2) : fs::path(value));
        path.clear(), fallback.clear();
    };
    for (std::string_view line : split(*text, '\n')) {
        line = trim(line);
        if (line.starts_with('[')) flush();
        const auto separator = line.find_first_of("=:");
        if (line.empty() || line.starts_with('#') || line.starts_with(';') || separator == std::string_view::npos) continue;
        const std::string key = to_lower(trim(line.substr(0, separator)));
        const std::string_view value = trim(line.substr(separator + 1));
        if (key == "path") path = value;
        if (key == "default") fallback = value;
    }
    flush();
    return profiles;
}

}  // namespace

std::vector<HistorySource> history_sources(const fs::path& home, const ProcessTable& processes) {
    std::set<HistorySource> found;
    std::error_code error;

    static constexpr std::array<std::string_view, 6> chromium{"google-chrome", "chromium", "bravesoftware", "microsoft-edge", "vivaldi", "opera"};
    for (const fs::path& root : {home / ".config", home / "snap/chromium/common/chromium", home / "snap/brave/common", home / ".var/app"}) {
        const auto options = fs::directory_options::skip_permission_denied;
        for (fs::recursive_directory_iterator entry(root, options, error), end; !error && entry != end; entry.increment(error)) {
            if (entry->path().filename() != "History") continue;
            const std::string lower = to_lower(entry->path().string());
            if (std::ranges::any_of(chromium, [&](std::string_view name) { return lower.find(name) != std::string::npos; }) && is_file(entry->path()))
                found.insert({entry->path().string(), "Chromium: " + entry->path().parent_path().string()});
        }
        error.clear();
    }

    std::set<fs::path> profiles;
    for (const fs::path& root : {home / ".mozilla/firefox", home / ".config/mozilla/firefox", home / "snap/firefox/common/.mozilla/firefox",
                                 home / "snap/firefox/common/.config/mozilla/firefox", home / ".var/app/org.mozilla.firefox/.mozilla/firefox",
                                 home / ".var/app/org.mozilla.firefox/.config/mozilla/firefox"}) {
        for (const auto& entry : fs::directory_iterator(root, error))
            if (is_file(entry.path() / "places.sqlite")) profiles.insert(entry.path());
        error.clear();
        for (const char* name : {"profiles.ini", "installs.ini"})
            for (const fs::path& profile : ini_profiles(root / name, home)) profiles.insert(profile.is_absolute() ? profile : root / profile);
    }
    // A running Firefox may use a profile that no .ini file mentions.
    for (const ProcessRecord& process : processes.all()) {
        const std::string program = to_lower(fs::path(process.argv.front()).filename().string());
        if (program != "firefox" && program != "firefox-bin" && program != "firefox-esr") continue;
        const auto add = [&](const fs::path& profile) {
            if (profile.is_absolute()) return void(profiles.insert(profile));
            const fs::path cwd = fs::canonical(processes.root() / std::to_string(process.pid) / "cwd", error);
            if (!error) profiles.insert(cwd / profile);
            error.clear();
        };
        for (std::size_t i = 0; i < process.argv.size(); ++i) {
            const std::string argument = to_lower(process.argv[i]);
            if ((argument == "-profile" || argument == "--profile") && i + 1 < process.argv.size())
                add(process.argv[i + 1]);
            else if (argument.starts_with("-profile=") || argument.starts_with("--profile="))
                add(process.argv[i].substr(process.argv[i].find('=') + 1));
        }
    }
    for (const fs::path& profile : profiles) {
        const fs::path database = profile / "places.sqlite";
        if (!is_file(database)) continue;
        const fs::path resolved = fs::canonical(database, error);
        found.insert({(error ? database : resolved).string(), "Firefox: " + profile.filename().string()});
        error.clear();
    }
    return {found.begin(), found.end()};
}

std::vector<Visit> ai_visits(const fs::path& database, double start, double end) {
    const TemporaryDirectory scratch;
    const fs::path copy = scratch.path() / database.filename();
    fs::copy_file(database, copy);
    for (const char* suffix : {"-wal", "-shm"})  // changes not yet folded into the main file
        if (fs::path extra = database.string() + suffix; fs::exists(extra)) fs::copy_file(extra, copy.string() + suffix);

    const bool firefox = database.filename() == "places.sqlite";
    const double offset = firefox ? 0 : kWindowsEpoch;
    const Database db(copy);
    Statement rows(db, firefox ? "SELECT p.url, v.visit_date / 1000000.0 FROM moz_places p JOIN moz_historyvisits v ON p.id=v.place_id "
                                 "WHERE v.visit_date BETWEEN ? AND ?"
                               : "SELECT u.url, v.visit_time / 1000000.0 - 11644473600 FROM urls u JOIN visits v ON u.id=v.url "
                                 "WHERE v.visit_time BETWEEN ? AND ?");
    rows.bind(1, static_cast<std::int64_t>((start + offset) * 1e6));
    rows.bind(2, static_cast<std::int64_t>((end + offset) * 1e6));
    std::vector<Visit> visits;
    while (rows.step())
        if (Visit visit{rows.text(0), rows.number(1)}; is_ai_url(visit.url)) visits.push_back(std::move(visit));
    return visits;
}

}  // namespace cpcoach
