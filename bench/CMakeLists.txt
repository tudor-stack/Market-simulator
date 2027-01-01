si_add_module(bench
    SOURCES
        src/latency_histogram.cpp
        src/tsc_clock.cpp)

# Prints the clock calibration and the cost of recording on this machine
add_executable(bench-info src/bench_info.cpp)
target_link_libraries(bench-info PRIVATE si::bench)

# Commands per second and per-command latency of the matching engine, by order mix.
# Build in Release: add_executable(engine-bench ...) numbers from Debug are meaningless.
add_executable(engine-bench src/engine_bench.cpp)
target_link_libraries(engine-bench PRIVATE si::bench si::engine)
