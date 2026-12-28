include(FetchContent)

FetchContent_Declare(
    googletest
    GIT_REPOSITORY https://github.com/google/googletest.git
    GIT_TAG        v1.15.2
)

set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)

FetchContent_MakeAvailable(googletest)

add_executable(engine_tests
    engine_test.cpp
)

target_link_libraries(engine_tests PRIVATE GTest::gtest_main si::engine)

add_executable(api_tests
    api_test.cpp
    schema_test.cpp
)

target_link_libraries(api_tests PRIVATE GTest::gtest_main si::api)
target_compile_definitions(api_tests PRIVATE SI_CONFIG_DIR="${CMAKE_SOURCE_DIR}/configs")

add_executable(sim_tests
    sim_test.cpp
    agents_test.cpp
)

target_link_libraries(sim_tests PRIVATE GTest::gtest_main si::sim)

add_executable(bench_tests
    bench_test.cpp
    replay_test.cpp
)

target_link_libraries(bench_tests PRIVATE GTest::gtest_main si::bench)

add_executable(analytics_tests
    analytics_test.cpp
)

target_link_libraries(analytics_tests PRIVATE GTest::gtest_main si::analytics)

add_executable(gateway_tests
    simulation_test.cpp
)

target_link_libraries(gateway_tests PRIVATE GTest::gtest_main si::gateway)

include(GoogleTest)
gtest_discover_tests(engine_tests)
gtest_discover_tests(api_tests)
gtest_discover_tests(sim_tests)
gtest_discover_tests(bench_tests)
gtest_discover_tests(analytics_tests)
gtest_discover_tests(gateway_tests)
