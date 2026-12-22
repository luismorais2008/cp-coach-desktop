#pragma once

#include <filesystem>
#include <string>

namespace cpcoach {

// The fallback when the Qt window is unavailable or --browser is given.

// The absolute path of `program` in $PATH, or empty.
std::string find_program(const std::string& program);

// Opens `url` as an app window of an installed Chromium-family browser, or with xdg-open.
void open_browser_window(const std::string& url);

// Brings the browser window to the front (wmctrl), opening a new one if it is gone.
void activate_browser_window(const std::string& url);

// Opens `url` in the user's default browser.
void open_externally(const std::string& url);

// The file name a download is offered under: the last path component of `name`
// without control characters, or "download".
std::string download_name(const std::string& name);

// Makes the launcher icon (dock, app grid) the light or the dark one of the app folder `root`.
// Only replaces the two files install.sh put under `icons` (~/.local/share/icons/hicolor);
// returns whether one changed.
bool sync_launcher_icon(const std::filesystem::path& root, const std::filesystem::path& icons, bool light);

}  // namespace cpcoach
