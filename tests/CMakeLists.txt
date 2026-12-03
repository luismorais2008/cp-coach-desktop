find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(cpcoach-test-idle idle_process.cpp)

add_executable(cpcoach-tests
    test_agents.cpp
    test_atcoder.cpp
    test_app.cpp
    test_difficulty.cpp
    test_domains.cpp
    test_helper.cpp
    test_merge.cpp
    test_monitor.cpp
    test_policy.cpp
    test_url.cpp
)
target_link_libraries(cpcoach-tests PRIVATE cpcoach-app GTest::gtest_main)
target_compile_definitions(cpcoach-tests PRIVATE CPCOACH_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CPCOACH_MONITOR_BIN="$<TARGET_FILE:cp-coach-monitor>"
    CPCOACH_IDLE_BIN="$<TARGET_FILE:cpcoach-test-idle>")
add_dependencies(cpcoach-tests cp-coach-monitor cpcoach-test-idle)
gtest_discover_tests(cpcoach-tests)
