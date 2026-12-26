si_add_module(analytics
    SOURCES src/bucket_aggregator.cpp src/market_quality.cpp
    DEPS si::engine si::feed)
