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

add_executable(sim_tests
    sim_test.cpp
)

target_link_libraries(sim_tests PRIVATE GTest::gtest_main si::sim)

include(GoogleTest)
gtest_discover_tests(engine_tests)
gtest_discover_tests(sim_tests)
