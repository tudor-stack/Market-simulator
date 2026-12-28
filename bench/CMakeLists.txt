si_add_module(bench
    SOURCES
        src/flow_tape.cpp
        src/latency_histogram.cpp
        src/tsc_clock.cpp
    DEPS si::sim)

# Prints the clock calibration and the cost of recording on this machine
add_executable(bench-info src/bench_info.cpp)
target_link_libraries(bench-info PRIVATE si::bench)

# Measures the book on a recorded order flow
add_executable(bench-replay src/bench_replay.cpp)
target_link_libraries(bench-replay PRIVATE si::bench)
