find_package(GTest REQUIRED)
include(GoogleTest)

add_executable(cpcoach-tests
    test_agents.cpp
    test_domains.cpp
    test_merge.cpp
    test_url.cpp
)
target_link_libraries(cpcoach-tests PRIVATE cpcoach-core GTest::gtest_main)
gtest_discover_tests(cpcoach-tests)

# While the Python implementation is still in the repository, the same inputs
# are fed to both and the answers compared.
add_executable(cpcoach-probe probe.cpp)
target_link_libraries(cpcoach-probe PRIVATE cpcoach-core)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND AND EXISTS ${PROJECT_SOURCE_DIR}/cp-coach.py)
    add_test(NAME python-parity
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/parity.py $<TARGET_FILE:cpcoach-probe>
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR})
endif()
