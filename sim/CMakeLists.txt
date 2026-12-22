si_add_module(sim
    SOURCES
        src/distribution.cpp
        src/fundamental.cpp
        src/agents/agent.cpp
        src/agents/fake_book.cpp
        src/agents/informed_trader.cpp
        src/agents/market_maker.cpp
        src/agents/momentum_trader.cpp
        src/agents/noise_trader.cpp
    DEPS si::engine)
