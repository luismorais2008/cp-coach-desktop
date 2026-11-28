find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(cpcoach-tests
    test_agents.cpp
    test_app.cpp
    test_domains.cpp
    test_helper.cpp
    test_merge.cpp
    test_monitor.cpp
    test_policy.cpp
    test_url.cpp
)
target_link_libraries(cpcoach-tests PRIVATE cpcoach-app GTest::gtest_main)
target_compile_definitions(cpcoach-tests PRIVATE CPCOACH_TEST_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
    CPCOACH_MONITOR_BIN="$<TARGET_FILE:cp-coach-monitor>")
add_dependencies(cpcoach-tests cp-coach-monitor)
gtest_discover_tests(cpcoach-tests)

# While the Python implementation is still in the repository, the same inputs
# are fed to both and the answers compared.
add_executable(cpcoach-probe probe.cpp)
target_link_libraries(cpcoach-probe PRIVATE cpcoach-helper)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND AND EXISTS ${PROJECT_SOURCE_DIR}/cp-coach.py)
    add_test(NAME python-parity
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/parity.py $<TARGET_FILE:cpcoach-probe>
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endif()
