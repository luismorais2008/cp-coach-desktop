// Built in place of window.cpp when Qt 6 WebEngine is not available.
#include "app/window.hpp"

namespace cpcoach {

int run_window(int, char**, const MonitorClient&, WindowInstance*, const std::filesystem::path&) {
    throw WindowUnavailable("compilado sem Qt WebEngine");
}

}  // namespace cpcoach
