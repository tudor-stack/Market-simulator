#include <gtest/gtest.h>
#include <httplib.h>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <thread>

#include "si/api/config_json.hpp"
#include "si/api/job_registry.hpp"
#include "si/api/server.hpp"
#include "si/sim/fundamental.hpp"

using nlohmann::json;

namespace {

// The README example request body
json example_config() {
    return json::parse(R"({
      "seed": 42,
      "horizon_ns": 60000000000,
      "base_interval_ns": 100000000,
      "instrument": { "tick_size": 1, "initial_price": 10000, "lot_size": 1, "price_band_ticks": 5000 },
      "fundamental": { "volatility_per_sec": 0.0002, "jump_rate_per_sec": 0.0, "jump_size": 0.0 },
      "rules": {
        "allocation": "price_time", "maker_fee_bps": -0.2, "taker_fee_bps": 0.5,
        "post_only_enabled": true, "market_order_protection_ticks": 50, "self_trade_prevention": "cancel_oldest"
      },
      "populations": [
        { "type": "noise", "count": 200,
          "params": { "arrival_rate_per_sec": 5.0, "market_order_prob": 0.3,
                      "size_dist": { "kind": "lognormal", "mu": 4.0, "sigma": 1.0 },
                      "depth_dist": { "kind": "geometric", "p": 0.4 } },
          "feed_latency": { "kind": "lognormal", "median_ns": 500000, "sigma": 0.8 },
          "order_latency": { "kind": "lognormal", "median_ns": 300000, "sigma": 0.8 } },
        { "type": "market_maker", "count": 5,
          "params": { "half_spread_ticks": 2, "quote_size": 100, "refresh_ms": 50, "inventory_limit": 1000, "skew_factor": 0.002 },
          "feed_latency": { "kind": "lognormal", "median_ns": 20000, "sigma": 0.5 },
          "order_latency": { "kind": "lognormal", "median_ns": 15000, "sigma": 0.5 } },
        { "type": "informed", "count": 10,
          "params": { "signal_noise": 0.3, "signal_delay_ms": 100, "threshold_ticks": 3, "aggression": 0.5 },
          "feed_latency": { "kind": "lognormal", "median_ns": 50000, "sigma": 0.6 },
          "order_latency": { "kind": "lognormal", "median_ns": 30000, "sigma": 0.6 } },
        { "type": "momentum", "count": 15,
          "params": { "lookback_ms": 500, "aggression": 0.3, "size_dist": { "kind": "lognormal", "mu": 3.0, "sigma": 0.8 } },
          "feed_latency": { "kind": "lognormal", "median_ns": 200000, "sigma": 0.7 },
          "order_latency": { "kind": "lognormal", "median_ns": 150000, "sigma": 0.7 } }
      ],
      "engine": { "threading": "A" }
    })");
}

// Runs complete immediately
constexpr si::gateway::RunPace kInstant{0, 0, 0};

// Expects parse_config to fail on `field` with `code`
void expect_invalid(const json& body, const std::string& field, const std::string& code) {
    try {
        (void)si::api::parse_config(body);
        FAIL() << "expected a validation error on " << field;
    } catch (const si::api::ValidationError& e) {
        EXPECT_EQ(e.field(), field);
        EXPECT_EQ(e.code(), code);
    }
}

// Polls `done` for up to 5 s
template <typename F>
bool eventually(F done) {
    for (int i = 0; i < 500; ++i) {
        if (done()) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    return false;
}

}  // namespace

// --- Config parsing ----------------------------------------------------------

TEST(ConfigJson, ParsesReadmeExample) {
    const auto config = si::api::parse_config(example_config());
    EXPECT_EQ(config.seed, 42U);
    EXPECT_EQ(config.horizon_ns, 60'000'000'000);
    EXPECT_EQ(config.instrument.initial_price, 10'000);
    EXPECT_EQ(config.rules.allocation, si::gateway::Allocation::PriceTime);
    ASSERT_EQ(config.populations.size(), 4U);
    EXPECT_EQ(config.populations[1].type, si::gateway::AgentType::MarketMaker);
    EXPECT_EQ(std::get<si::gateway::MarketMakerParams>(config.populations[1].params).quote_size,
              100);
    EXPECT_EQ(config.threading, si::gateway::Threading::A);
}

TEST(ConfigJson, ReportsMissingFieldWithPath) {
    json body = example_config();
    body["populations"][1]["params"].erase("quote_size");
    expect_invalid(body, "populations[1].params.quote_size", "required");
}

TEST(ConfigJson, ReportsOutOfRange) {
    json body = example_config();
    body["fundamental"]["volatility_per_sec"] = 0.5;
    expect_invalid(body, "fundamental.volatility_per_sec", "out_of_range");

    body = example_config();
    body["horizon_ns"] = 1;
    expect_invalid(body, "horizon_ns", "out_of_range");
}

TEST(ConfigJson, RejectsBaseIntervalNotMultipleOf100ms) {
    json body = example_config();
    body["base_interval_ns"] = 150'000'000;
    expect_invalid(body, "base_interval_ns", "invalid_value");
}

TEST(ConfigJson, RejectsUnknownEnumValues) {
    json body = example_config();
    body["populations"][0]["type"] = "whale";
    expect_invalid(body, "populations[0].type", "invalid_value");

    body = example_config();
    body["populations"][0]["feed_latency"]["kind"] = "pareto";
    expect_invalid(body, "populations[0].feed_latency.kind", "invalid_value");
}

TEST(ConfigJson, RejectsWrongTypes) {
    json body = example_config();
    body["seed"] = "42";
    expect_invalid(body, "seed", "invalid_type");

    body = example_config();
    body["populations"][0]["count"] = 2.5;
    expect_invalid(body, "populations[0].count", "invalid_type");
}

TEST(ConfigJson, RequiresAtLeastOneAgent) {
    json body = example_config();
    for (auto& p : body["populations"]) {
        p["count"] = 0;
    }
    expect_invalid(body, "populations", "required");
}

TEST(ConfigJson, DistributionsBecomeSimDistributions) {
    const auto config = si::api::parse_config(example_config());
    const auto& noise = config.populations[0];

    // Latency lognormal is given by its median: mu = ln(median)
    const auto& feed = std::get<si::sim::Lognormal>(noise.feed_latency);
    EXPECT_NEAR(feed.mu, std::log(500'000.0), 1e-12);
    EXPECT_DOUBLE_EQ(feed.sigma, 0.8);

    const auto& params = std::get<si::gateway::NoiseParams>(noise.params);
    EXPECT_DOUBLE_EQ(std::get<si::sim::Lognormal>(params.size_dist).mu, 4.0);
    EXPECT_DOUBLE_EQ(std::get<si::sim::Geometric>(params.depth_dist).p, 0.4);
}

TEST(ConfigJson, RejectsNonPositiveLatencyMedian) {
    json body = example_config();
    body["populations"][0]["feed_latency"]["median_ns"] = 0;
    expect_invalid(body, "populations[0].feed_latency.median_ns", "out_of_range");
}

// --- Job registry ------------------------------------------------------------

TEST(JobRegistry, RunsToCompletionAndSlicesResults) {
    si::api::JobRegistry jobs(kInstant);
    const json body = example_config();
    const auto id = jobs.submit(si::api::parse_config(body), body);

    ASSERT_TRUE(eventually([&] { return jobs.status(id)->at("status") == "completed"; }));

    const json full = *jobs.result(id, 0);
    EXPECT_TRUE(full["complete"].get<bool>());
    EXPECT_EQ(full["offset"], 0);
    EXPECT_EQ(full["candles"]["t"].size(), 600U);  // 60 s / 100 ms
    EXPECT_EQ(full["series"]["imbalance"].size(), 600U);
    EXPECT_FALSE(full["market_quality"].is_null());
    EXPECT_EQ(full["agents"].size(), 4U);
    EXPECT_FALSE(full["engine"]["sim_wall_ms"].is_null());

    const json tail = *jobs.result(id, 590);
    EXPECT_EQ(tail["offset"], 590);
    EXPECT_EQ(tail["candles"]["c"].size(), 10U);
    EXPECT_EQ(tail["candles"]["c"][0], full["candles"]["c"][590]);

    EXPECT_TRUE((*jobs.result(id, 10'000))["candles"]["t"].empty());
}

TEST(JobRegistry, SameSeedSameCandles) {
    si::api::JobRegistry jobs(kInstant);
    const json body = example_config();
    const auto a = jobs.submit(si::api::parse_config(body), body);
    const auto b = jobs.submit(si::api::parse_config(body), body);
    ASSERT_TRUE(eventually([&] { return jobs.status(b)->at("status") == "completed"; }));

    const json ra = *jobs.result(a, 0);
    const json rb = *jobs.result(b, 0);
    EXPECT_EQ(ra["candles"], rb["candles"]);
    EXPECT_EQ(ra["config_hash"], rb["config_hash"]);
}

TEST(JobRegistry, FundamentalSeriesComesFromSim) {
    si::api::JobRegistry jobs(kInstant);
    json body = example_config();
    body["fundamental"]["jump_rate_per_sec"] = 0.5;
    body["fundamental"]["jump_size"] = 20;
    const auto config = si::api::parse_config(body);
    const auto id = jobs.submit(config, body);
    ASSERT_TRUE(eventually([&] { return jobs.status(id)->at("status") == "completed"; }));

    // Same seed and parameters: the stub's V(t) is sim::FundamentalProcess
    si::sim::FundamentalProcess expected({.initial_ticks = 10'000,
                                          .volatility_per_sec = 0.0002,
                                          .jump_rate_per_sec = 0.5,
                                          .jump_size_ticks = 20},
                                         config.seed);
    const json fundamental = (*jobs.result(id, 0))["series"]["fundamental"];
    ASSERT_EQ(fundamental.size(), 600U);
    for (std::size_t i = 0; i < fundamental.size(); ++i) {
        const auto t = static_cast<std::int64_t>(i + 1) * config.base_interval_ns;
        ASSERT_EQ(fundamental[i].get<std::int64_t>(), std::llround(expected.value_at(t)))
            << "bucket " << i;
    }
}

TEST(JobRegistry, CancelDiscardsResult) {
    si::api::JobRegistry jobs;  // default pace: a 60 s horizon takes seconds
    const json body = example_config();
    const auto id = jobs.submit(si::api::parse_config(body), body);

    EXPECT_TRUE(jobs.cancel(id));
    ASSERT_TRUE(eventually([&] { return jobs.status(id)->at("status") == "cancelled"; }));
    EXPECT_FALSE(jobs.result(id, 0).has_value());
}

TEST(JobRegistry, UnknownIdIsNotFound) {
    si::api::JobRegistry jobs(kInstant);
    EXPECT_FALSE(jobs.status("r_missing").has_value());
    EXPECT_FALSE(jobs.result("r_missing", 0).has_value());
    EXPECT_FALSE(jobs.cancel("r_missing"));
}

// --- HTTP --------------------------------------------------------------------

TEST(ApiServer, ServesTheApiOverHttp) {
    si::api::ApiServer server(kInstant);
    const int port = server.bind_any_port("127.0.0.1");
    ASSERT_GT(port, 0);
    std::thread serving([&] { server.serve(); });

    httplib::Client client("127.0.0.1", port);

    auto schema = client.Get("/api/schema");
    ASSERT_TRUE(schema);
    EXPECT_EQ(schema->status, 200);

    auto submitted = client.Post("/api/simulations", example_config().dump(), "application/json");
    ASSERT_TRUE(submitted);
    EXPECT_EQ(submitted->status, 202);
    const std::string id = json::parse(submitted->body)["run_id"];

    ASSERT_TRUE(eventually([&] {
        auto status = client.Get("/api/simulations/" + id);
        return status && json::parse(status->body)["status"] == "completed";
    }));

    auto result = client.Get("/api/simulations/" + id + "/result?from=100");
    ASSERT_TRUE(result);
    EXPECT_EQ(result->status, 200);
    const json body = json::parse(result->body);
    EXPECT_EQ(body["offset"], 100);
    EXPECT_EQ(body["candles"]["t"].size(), 500U);

    auto bad_from = client.Get("/api/simulations/" + id + "/result?from=-1");
    ASSERT_TRUE(bad_from);
    EXPECT_EQ(bad_from->status, 400);
    EXPECT_EQ(json::parse(bad_from->body)["error"]["field"], "from");

    json invalid = example_config();
    invalid["rules"]["taker_fee_bps"] = 50;
    auto rejected = client.Post("/api/simulations", invalid.dump(), "application/json");
    ASSERT_TRUE(rejected);
    EXPECT_EQ(rejected->status, 400);
    EXPECT_EQ(json::parse(rejected->body)["error"]["field"], "rules.taker_fee_bps");

    auto not_json = client.Post("/api/simulations", "{oops", "application/json");
    ASSERT_TRUE(not_json);
    EXPECT_EQ(json::parse(not_json->body)["error"]["code"], "invalid_json");

    auto missing = client.Get("/api/simulations/r_missing");
    ASSERT_TRUE(missing);
    EXPECT_EQ(missing->status, 404);

    server.stop();
    serving.join();
}
