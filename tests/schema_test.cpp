// Contract tests between api/schema.json (what the web form offers) and
// parse_config (what the server accepts): defaults must be accepted, and every
// min, max and choice in the schema must match the parser.

#include <gtest/gtest.h>

#include <cmath>
#include <cstdint>
#include <nlohmann/json.hpp>
#include <string>
#include <variant>
#include <vector>

#include "si/api/config_json.hpp"
#include "si/api/result_json.hpp"
#include "si/gateway/market_simulation.hpp"

using nlohmann::json;

namespace {

// json_pointer for a dotted path like "rules.taker_fee_bps"
json::json_pointer pointer(const std::string& dotted) {
    std::string out;
    std::size_t start = 0;
    while (start <= dotted.size()) {
        const auto dot = dotted.find('.', start);
        out +=
            "/" + dotted.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (dot == std::string::npos) {
            break;
        }
        start = dot + 1;
    }
    return json::json_pointer(out);
}

const json& schema() {
    static const json s = si::api::schema_json();
    return s;
}

// The config the form starts from: every default in the schema
json default_config() {
    json config = json::object();
    for (const auto& p : schema()["params"]) {
        config[pointer(p["path"])] = p["default"];
    }
    config["populations"] = json::array();
    for (const auto& agent : schema()["agents"]) {
        config["populations"].push_back(agent["default"]);
    }
    return config;
}

// Expects the parser to reject `body` on exactly `field`
void expect_rejected(const json& body, const std::string& field, const std::string& why) {
    try {
        (void)si::api::parse_config(body);
        ADD_FAILURE() << "accepted " << why << " for " << field;
    } catch (const si::api::ValidationError& e) {
        EXPECT_EQ(e.field(), field) << why;
    }
}

// min and max themselves must be accepted, and just below min / just above max
// rejected on `field`: the schema is neither looser nor stricter than the parser
// `min_from` names a sibling field whose value is the minimum (uniform max >= min).
void check_range(const json& base,
                 const json::json_pointer& where,
                 const std::string& field,
                 json spec,
                 const json& siblings = json::object()) {
    if (spec.contains("min_from")) {
        spec["min"] = siblings.at(spec["min_from"].get<std::string>());
    }
    const bool is_int = spec["type"] == "int";
    const double step = is_int ? 1.0 : 1e-6;
    for (const char* bound : {"min", "max"}) {
        if (spec.contains(bound)) {
            json body = base;
            body[where] = spec[bound];
            try {
                (void)si::api::parse_config(body);
            } catch (const si::api::ValidationError& e) {
                ADD_FAILURE() << "rejected " << field << " = " << spec[bound] << " (schema "
                              << bound << "): " << e.field() << " " << e.what();
            }
        }
    }
    if (spec.contains("min")) {
        json body = base;
        const double below =
            spec["min"].get<double>() - std::max(step, std::abs(spec["min"].get<double>()) * 1e-6);
        body[where] = is_int ? json(static_cast<std::int64_t>(std::floor(below))) : json(below);
        expect_rejected(body, field, "a value below min");
    }
    if (spec.contains("max")) {
        json body = base;
        const double above =
            spec["max"].get<double>() + std::max(step, std::abs(spec["max"].get<double>()) * 1e-6);
        body[where] = is_int ? json(static_cast<std::int64_t>(std::ceil(above))) : json(above);
        expect_rejected(body, field, "a value above max");
    }
}

const json& kinds(const std::string& family) {
    return schema()["distributions"][family];
}

}  // namespace

TEST(Schema, IsServedFromSchemaJson) {
    EXPECT_FALSE(schema()["params"].empty());
    EXPECT_EQ(schema()["agents"].size(), 4U);
    EXPECT_EQ(json::parse(std::string(si::api::schema_text())), schema());
}

TEST(Schema, DefaultsAreAccepted) {
    EXPECT_NO_THROW((void)si::api::parse_config(default_config()));
}

TEST(Schema, GlobalRangesMatchTheParser) {
    for (const auto& p : schema()["params"]) {
        if (p["type"] == "int" || p["type"] == "float") {
            json base = default_config();
            if (p["path"] == "burn_in_ns") {  // at most half the duration
                base["horizon_ns"] = 86'400'000'000'000;
            }
            check_range(base, pointer(p["path"]), p["path"], p);
        }
    }
}

TEST(Schema, BurnInIsAtMostHalfTheDuration) {
    json body = default_config();
    body["horizon_ns"] = 300'000'000'000;
    body["burn_in_ns"] = 150'000'000'000;
    EXPECT_EQ(si::api::parse_config(body).burn_in_ns, 150'000'000'000);
    body["burn_in_ns"] = 150'000'000'001;
    expect_rejected(body, "burn_in_ns", "more than half the duration");
}

// Configs saved before the volatility could vary keep the V(t) they had
TEST(Schema, VolatilityIsConstantWhenVariationIsLeftOut) {
    json body = default_config();
    EXPECT_GT(si::api::parse_config(body).fundamental.volatility_variation, 0);
    body["fundamental"].erase("volatility_variation");
    body["fundamental"].erase("volatility_memory_sec");
    EXPECT_EQ(si::api::parse_config(body).fundamental.volatility_variation, 0);
}

// Configs saved before the field existed must still run
TEST(Schema, BurnInCanBeLeftOut) {
    json body = default_config();
    body.erase("burn_in_ns");
    EXPECT_EQ(si::api::parse_config(body).burn_in_ns, 0);
}

TEST(Schema, FeePassthroughCanBeLeftOut) {
    json body = default_config();
    body["populations"][1]["params"]["fee_passthrough"] = 0.5;
    const auto passthrough = [&] {
        const auto config = si::api::parse_config(body);
        return std::get<si::gateway::MarketMakerParams>(config.populations[1].params)
            .fee_passthrough;
    };
    EXPECT_EQ(passthrough(), 0.5);
    body["populations"][1]["params"].erase("fee_passthrough");
    EXPECT_EQ(passthrough(), 0);
}

TEST(Schema, InformedInventoryLimitCanBeLeftOut) {
    json body = default_config();
    body["populations"][2]["params"].erase("inventory_limit");
    const auto config = si::api::parse_config(body);
    EXPECT_EQ(std::get<si::gateway::InformedParams>(config.populations[2].params).inventory_limit,
              0);
}

TEST(Schema, EveryChoiceIsAcceptedAndOthersAreNot) {
    const json base = default_config();
    for (const auto& p : schema()["params"]) {
        if (!p.contains("choices")) {
            continue;
        }
        for (const auto& choice : p["choices"]) {
            json body = base;
            body[pointer(p["path"])] = choice["value"];
            EXPECT_NO_THROW((void)si::api::parse_config(body))
                << p["path"] << " = " << choice["value"];
        }
        if (p["type"] == "enum") {
            json body = base;
            body[pointer(p["path"])] = "not_a_choice";
            expect_rejected(body, p["path"], "an unknown choice");
        }
    }
}

TEST(Schema, AgentParameterRangesMatchTheParser) {
    const json base = default_config();
    const auto& agents = schema()["agents"];
    for (std::size_t i = 0; i < agents.size(); ++i) {
        const std::string prefix = "populations[" + std::to_string(i) + "]";
        for (const auto& p : agents[i]["params"]) {
            if (p["type"] == "distribution") {
                continue;
            }
            const auto where = json::json_pointer("/populations/" + std::to_string(i) + "/params/" +
                                                  p["path"].get<std::string>());
            check_range(base, where, prefix + ".params." + p["path"].get<std::string>(), p);
        }
        for (const auto& p : schema()["population"]) {
            if (p["type"] != "distribution") {
                const auto where = json::json_pointer("/populations/" + std::to_string(i) + "/" +
                                                      p["path"].get<std::string>());
                check_range(base, where, prefix + "." + p["path"].get<std::string>(), p);
            }
        }
    }
}

// A number without a maximum can overflow once it is multiplied or summed
TEST(Schema, EveryNumberHasAMaximum) {
    const auto check = [](const json& specs, const std::string& where) {
        for (const auto& p : specs) {
            if ((p["type"] == "int" || p["type"] == "float") && p["path"] != "seed" &&
                p["path"] != "base_interval_ns") {  // bounded by the duration
                EXPECT_TRUE(p.contains("max")) << where << p["path"];
            }
        }
    };
    check(schema()["params"], "");
    check(schema()["population"], "population ");
    for (const auto& agent : schema()["agents"]) {
        check(agent["params"], agent["type"].get<std::string>() + " ");
    }
    for (const auto& [family, family_kinds] : schema()["distributions"].items()) {
        for (const auto& kind : family_kinds) {
            check(kind["params"], family + " ");
        }
    }
}

TEST(Schema, DistributionKindsMatchTheParser) {
    const json base = default_config();
    // Where each family appears in the default config: (population index, path)
    const std::vector<std::pair<std::string, std::string>> uses = {
        {"latency", "/populations/0/feed_latency"},
        {"size", "/populations/0/params/size_dist"},
        {"depth", "/populations/0/params/depth_dist"},
    };
    for (const auto& [family, path] : uses) {
        const std::string field =
            "populations[0]" + std::string(path).substr(std::string("/populations/0").size());
        std::string dotted = field;
        for (auto& c : dotted) {
            if (c == '/') {
                c = '.';
            }
        }
        for (const auto& kind : kinds(family)) {
            // Each kind with its default parameters is accepted
            json dist = {{"kind", kind["kind"]}};
            for (const auto& p : kind["params"]) {
                dist[p["path"].get<std::string>()] = p["default"];
            }
            json body = base;
            body[json::json_pointer(path)] = dist;
            EXPECT_NO_THROW((void)si::api::parse_config(body)) << family << " " << kind["kind"];

            // ... and its parameter ranges match
            for (const auto& p : kind["params"]) {
                // Raising a minimum needs room above it (uniform min <= max)
                for (const auto& q : kind["params"]) {
                    if (q.contains("min_from") && q["min_from"] == p["path"]) {
                        body[json::json_pointer(path + "/" + q["path"].get<std::string>())] =
                            q["max"];
                    }
                }
                check_range(body,
                            json::json_pointer(path + "/" + p["path"].get<std::string>()),
                            dotted + "." + p["path"].get<std::string>(),
                            p,
                            dist);
            }
        }
    }
}

// --- The limits are enough ---------------------------------------------------

namespace {

// Sets every number that has `bound` to it. Keeps populations small, so what is
// tested is the size of the values and not the amount of work.
json config_at(const std::string& bound) {
    json config = default_config();
    const auto set_all = [&](json& target, const json& specs) {
        for (const auto& p : specs) {
            if (p.contains(bound) && p["path"] != "horizon_ns") {
                target[pointer(p["path"])] = p[bound];
            }
        }
    };
    set_all(config, schema()["params"]);
    config["base_interval_ns"] = 1'000'000'000;
    if (bound == "max") {
        config["burn_in_ns"] = config["horizon_ns"].get<std::int64_t>() / 2;
    }

    const auto& agents = schema()["agents"];
    for (std::size_t i = 0; i < agents.size(); ++i) {
        json& pop = config["populations"][i];
        set_all(pop["params"], agents[i]["params"]);
        pop["count"] = 2;
        for (const char* key : {"feed_latency", "order_latency"}) {
            set_all(pop[key], kinds("latency")[0]["params"]);
        }
        if (pop["params"].contains("size_dist")) {
            set_all(pop["params"]["size_dist"], kinds("size")[0]["params"]);
        }
    }
    return config;
}

// Runs it and fails on numbers that didn't fit: a double too large for an int64
// comes out as its minimum. UBSan catches the integer overflows.
void expect_runs_cleanly(const json& body) {
    const auto config = si::api::parse_config(body);
    si::gateway::MarketSimulation simulation(config);
    while (!simulation.done()) {
        const si::gateway::Bucket b = simulation.next_bucket();
        ASSERT_LE(b.low, b.high);
        ASSERT_GE(b.low, 1);
        ASSERT_GE(b.mid, 1);
        ASSERT_GE(b.fundamental, 1);
        ASSERT_GE(b.volume, 0);
        ASSERT_GE(b.spread_ticks, 0);
    }
    const auto summary = simulation.summary();
    for (const auto& agent : summary.agents) {
        EXPECT_TRUE(std::isfinite(agent.pnl_total));
    }
}

}  // namespace

TEST(Limits, EverythingAtItsMaximum) {
    expect_runs_cleanly(config_at("max"));
}

TEST(Limits, EverythingAtItsMinimum) {
    expect_runs_cleanly(config_at("min"));
}

// Large values, but fast timers, so that every agent keeps trading
TEST(Limits, LargeValuesWithFastTimers) {
    json body = config_at("max");
    body["instrument"]["initial_price"] = 1'000'000'000;
    body["populations"][0]["params"]["market_order_prob"] = 0.5;
    body["populations"][0]["params"]["arrival_rate_per_sec"] = 100;
    body["populations"][0]["params"]["depth_dist"] = {{"kind", "geometric"}, {"p", 0.001}};
    body["populations"][1]["params"]["refresh_ms"] = 100;
    body["populations"][1]["params"]["half_spread_ticks"] = 2;
    body["populations"][2]["params"]["signal_delay_ms"] = 100;
    body["populations"][2]["params"]["threshold_ticks"] = 0;
    body["populations"][3]["params"]["lookback_ms"] = 100;
    for (auto& pop : body["populations"]) {
        pop["feed_latency"] = {{"kind", "lognormal"}, {"median_ns", 100'000}, {"sigma", 3}};
        pop["order_latency"] = pop["feed_latency"];
    }
    expect_runs_cleanly(body);
}
