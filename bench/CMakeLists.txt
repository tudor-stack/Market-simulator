si_add_module(bench
    SOURCES
        src/latency_histogram.cpp
        src/tsc_clock.cpp)

# Prints the clock calibration and the cost of recording on this machine
add_executable(bench-info src/bench_info.cpp)
target_link_libraries(bench-info PRIVATE si::bench)
