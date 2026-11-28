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
    src/core/domains.cpp
    src/core/json.cpp
    src/core/merge.cpp
    src/core/url.cpp
)
target_include_directories(cpcoach-core PUBLIC src)
target_link_libraries(cpcoach-core PUBLIC nlohmann_json::nlohmann_json)

include(CTest)
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
