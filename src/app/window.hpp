#pragma once

#include "app/instance.hpp"
#include "app/monitor_client.hpp"

#include <stdexcept>

namespace cpcoach {

// No window can be shown here (no display, or built without Qt); the caller falls back to a browser.
struct WindowUnavailable : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// `cp-coach --probe-display` only reports, by leaving with 0, that a window could be opened here.
inline constexpr const char* kProbeArgument = "--probe-display";
bool is_display_probe(int argc, char** argv);
int probe_display(int argc, char** argv);

// Shows the CP Coach window on the monitor's page and returns when it is closed.
// `instance`, if given, brings the window to the front on later launches.
// `root` is the app folder (for the icon).
int run_window(int argc, char** argv, const MonitorClient& monitor, WindowInstance* instance, const std::filesystem::path& root);

}  // namespace cpcoach
