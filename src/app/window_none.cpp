// Built in place of window.cpp when Qt 6 WebEngine is not available.
#include "app/window.hpp"

namespace cpcoach {

bool is_display_probe(int, char**) { return false; }
int probe_display(int, char**) { return 1; }

int run_window(int, char**, const MonitorClient&, WindowInstance*, const std::filesystem::path&) {
    throw WindowUnavailable("compilado sem Qt WebEngine");
}

}  // namespace cpcoach
