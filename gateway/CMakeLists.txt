si_add_module(gateway
    SOURCES
        src/market_simulation.cpp
        src/run_simulation.cpp
    DEPS si::engine si::sim si::analytics si::bench)
