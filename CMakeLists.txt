cmake_minimum_required(VERSION 3.22)
project(cp-coach VERSION 11.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(CPCOACH_SANITIZE "Build with AddressSanitizer and UBSan" OFF)
add_compile_options(-Wall -Wextra -Wpedantic -Wconversion -Wshadow)
if(CPCOACH_SANITIZE)
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

find_package(nlohmann_json 3.10 REQUIRED)

add_library(cpcoach-core STATIC
    src/core/agents.cpp
    src/core/atcoder.cpp
    src/core/base64.cpp
    src/core/difficulty.cpp
    src/core/domains.cpp
    src/core/json.cpp
    src/core/merge.cpp
    src/core/url.cpp
)
target_include_directories(cpcoach-core PUBLIC src)
target_link_libraries(cpcoach-core PUBLIC nlohmann_json::nlohmann_json)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(SQLite3 REQUIRED)
# cpp-httplib is header-only on older Ubuntu releases and a shared library on newer ones.
find_path(HTTPLIB_INCLUDE_DIR httplib.h REQUIRED)
find_library(HTTPLIB_LIBRARY NAMES cpp-httplib httplib)
add_library(cpcoach-httplib INTERFACE)
target_include_directories(cpcoach-httplib SYSTEM INTERFACE ${HTTPLIB_INCLUDE_DIR})
target_compile_definitions(cpcoach-httplib INTERFACE CPPHTTPLIB_OPENSSL_SUPPORT)
target_link_libraries(cpcoach-httplib INTERFACE OpenSSL::SSL OpenSSL::Crypto Threads::Threads)
if(HTTPLIB_LIBRARY)
    target_link_libraries(cpcoach-httplib INTERFACE ${HTTPLIB_LIBRARY})
endif()

add_library(cpcoach-sys STATIC src/sys/hash.cpp src/sys/process.cpp)
target_include_directories(cpcoach-sys PUBLIC src)
target_link_libraries(cpcoach-sys PUBLIC OpenSSL::Crypto SQLite::SQLite3)

# What the root helper does, as a library so that the tests can run it
# against a scratch directory. The monitor reuses the policy and host rules.
add_library(cpcoach-helper STATIC
    src/helper/allowed.cpp
    src/helper/files.cpp
    src/helper/firewall.cpp
    src/helper/helper.cpp
    src/helper/hosts.cpp
    src/helper/policies.cpp
    src/helper/policy.cpp
    src/helper/restriction.cpp
)
target_link_libraries(cpcoach-helper PUBLIC cpcoach-core cpcoach-sys Threads::Threads)

add_executable(cp-coach-hosts-helper src/helper/main.cpp)
target_link_libraries(cp-coach-hosts-helper PRIVATE cpcoach-helper)

# The background process: session, scans, sync and the local HTTP API.
add_library(cpcoach-monitor STATIC
    src/monitor/blocker.cpp
    src/monitor/data_file.cpp
    src/monitor/environment.cpp
    src/monitor/firebase.cpp
    src/monitor/history.cpp
    src/monitor/http_api.cpp
    src/monitor/paths.cpp
    src/monitor/processes.cpp
    src/monitor/sync.cpp
    src/monitor/watcher.cpp
)
target_link_libraries(cpcoach-monitor PUBLIC cpcoach-helper cpcoach-httplib)

add_executable(cp-coach-monitor src/monitor/main.cpp)
target_link_libraries(cp-coach-monitor PRIVATE cpcoach-monitor)

# The launcher: one window per user, the monitor behind it, and a browser as fallback.
add_library(cpcoach-app STATIC
    src/app/browser.cpp
    src/app/instance.cpp
    src/app/monitor_client.cpp
)
target_link_libraries(cpcoach-app PUBLIC cpcoach-monitor)

# The window itself is the only part that needs Qt. Without Qt 6 WebEngine the
# launcher is still built and opens the page in a browser.
find_package(Qt6 6.2 QUIET COMPONENTS Widgets WebEngineWidgets)
if(Qt6_FOUND)
    add_executable(cp-coach src/app/main.cpp src/app/window.cpp)
    target_link_libraries(cp-coach PRIVATE cpcoach-app Qt6::Widgets Qt6::WebEngineWidgets)
else()
    message(STATUS "Qt 6 WebEngine not found: cp-coach will open the page in a browser")
    add_executable(cp-coach src/app/main.cpp src/app/window_none.cpp)
    target_link_libraries(cp-coach PRIVATE cpcoach-app)
endif()

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
