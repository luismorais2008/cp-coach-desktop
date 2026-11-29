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
    src/core/base64.cpp
    src/core/domains.cpp
    src/core/json.cpp
    src/core/merge.cpp
    src/core/url.cpp
)
target_include_directories(cpcoach-core PUBLIC src)
target_link_libraries(cpcoach-core PUBLIC nlohmann_json::nlohmann_json)

find_package(Threads REQUIRED)

add_library(cpcoach-sys STATIC src/sys/process.cpp)
target_include_directories(cpcoach-sys PUBLIC src)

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

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
