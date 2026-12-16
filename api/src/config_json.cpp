#include "si/api/config_json.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <nlohmann/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace si::api {
namespace {

using nlohmann::json;
namespace gw = si::gateway;
namespace sim = si::sim;

constexpr std::int64_t kMinHorizonNs = 60'000'000'000;      // 1 minute
constexpr std::int64_t kMaxHorizonNs = 86'400'000'000'000;  // 24 hours
constexpr std::int64_t kBaseIntervalStepNs = 100'000'000;   // 100 ms
constexpr std::int64_t kMaxPopulationCount = 100'000;
constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr auto kMaxInt = std::numeric_limits<std::int64_t>::max();

std::string format_number(double x) {
    if (x == std::floor(x) && std::abs(x) < 1e15) {
        return std::to_string(static_cast<std::int64_t>(x));
    }
    return json(x).dump();
}

// Walks one JSON object and reports errors with the full field path,
// e.g. "populations[1].params.quote_size".
class Reader {
public:
    Reader(const json& value, std::string path) : value_(value), path_(std::move(path)) {
        if (!value_.is_object()) {
            fail("invalid_type", path_, "must be an object");
        }
    }

    [[nodiscard]] Reader object(std::string_view key) const { return {at(key), field(key)}; }

    [[nodiscard]] const json& array(std::string_view key) const {
        const json& v = at(key);
        if (!v.is_array()) {
            fail("invalid_type", field(key), "must be an array");
        }
        return v;
    }

    [[nodiscard]] double number(std::string_view key, double min = -kInf, double max = kInf) const {
        const json& v = at(key);
        if (!v.is_number()) {
            fail("invalid_type", field(key), "must be a number");
        }
        const double x = v.get<double>();
        check_range(key, x, min, max);
        return x;
    }

    [[nodiscard]] std::int64_t integer(std::string_view key,
                                       std::int64_t min = 0,
                                       std::int64_t max = kMaxInt) const {
        const json& v = at(key);
        if (!v.is_number_integer() && !(v.is_number_float() && is_whole(v.get<double>()))) {
            fail("invalid_type", field(key), "must be a whole number");
        }
        const double x = v.get<double>();
        check_range(key, x, static_cast<double>(min), static_cast<double>(max));
        return v.is_number_integer() ? v.get<std::int64_t>() : static_cast<std::int64_t>(x);
    }

    [[nodiscard]] bool boolean(std::string_view key) const {
        const json& v = at(key);
        if (!v.is_boolean()) {
            fail("invalid_type", field(key), "must be true or false");
        }
        return v.get<bool>();
    }

    // Maps a string field onto one of `options` (pairs of name and value).
    template <typename T>
    [[nodiscard]] T choice(std::string_view key,
                           const std::vector<std::pair<std::string_view, T>>& options) const {
        const json& v = at(key);
        if (v.is_string()) {
            const auto s = v.get<std::string>();
            for (const auto& [name, value] : options) {
                if (s == name) {
                    return value;
                }
            }
        }
        std::string allowed;
        for (const auto& [name, value] : options) {
            allowed += (allowed.empty() ? "" : ", ") + std::string(name);
        }
        fail("invalid_value", field(key), "must be one of: " + allowed);
    }

    [[nodiscard]] std::string field(std::string_view key) const {
        return path_.empty() ? std::string(key) : path_ + "." + std::string(key);
    }

    [[noreturn]] static void fail(const std::string& code,
                                  const std::string& field,
                                  const std::string& message) {
        throw ValidationError(code, field, message);
    }

private:
    [[nodiscard]] const json& at(std::string_view key) const {
        const auto it = value_.find(key);
        if (it == value_.end()) {
            fail("required", field(key), "is required");
        }
        return *it;
    }

    void check_range(std::string_view key, double x, double min, double max) const {
        if (x < min || x > max) {
            std::string message = "must be ";
            if (max == kInf || max == static_cast<double>(kMaxInt)) {
                message += "at least " + format_number(min);
            } else if (min == -kInf) {
                message += "at most " + format_number(max);
            } else {
                message += "between " + format_number(min) + " and " + format_number(max);
            }
            fail("out_of_range", field(key), message);
        }
    }

    static bool is_whole(double x) { return std::isfinite(x) && x == std::floor(x); }

    const json& value_;
    std::string path_;
};

gw::LatencyDistribution parse_latency(const Reader& r) {
    const auto kind = r.choice<int>("kind", {{"lognormal", 0}, {"uniform", 1}, {"constant", 2}});
    switch (kind) {
        case 0: {
            // Read in field order; function arguments have no defined evaluation order
            const double median = r.number("median_ns", 1);
            return sim::Lognormal::from_median(median, r.number("sigma", 0));
        }
        case 1: {
            const double min = r.number("min_ns", 0);
            return sim::Uniform{min, r.number("max_ns", min)};
        }
        default:
            return sim::Constant{r.number("value_ns", 0)};
    }
}

gw::SizeDistribution parse_size(const Reader& r) {
    const auto kind = r.choice<int>("kind", {{"lognormal", 0}, {"uniform", 1}, {"constant", 2}});
    switch (kind) {
        case 0:
            return sim::Lognormal{r.number("mu"), r.number("sigma", 0)};
        case 1: {
            const double min = r.number("min", 1);
            return sim::Uniform{min, r.number("max", min)};
        }
        default:
            return sim::Constant{r.number("value", 1)};
    }
}

gw::DepthDistribution parse_depth(const Reader& r) {
    const auto kind = r.choice<int>("kind", {{"geometric", 0}, {"constant", 1}});
    if (kind == 0) {
        return sim::Geometric{r.number("p", 0, 1)};
    }
    return sim::Constant{r.number("value", 0)};
}

gw::StrategyParams parse_params(gw::AgentType type, const Reader& p) {
    switch (type) {
        case gw::AgentType::Noise:
            return gw::NoiseParams{
                .arrival_rate_per_sec = p.number("arrival_rate_per_sec", 0),
                .market_order_prob = p.number("market_order_prob", 0, 1),
                .size_dist = parse_size(p.object("size_dist")),
                .depth_dist = parse_depth(p.object("depth_dist")),
            };
        case gw::AgentType::MarketMaker:
            return gw::MarketMakerParams{
                .half_spread_ticks = p.integer("half_spread_ticks", 1),
                .quote_size = p.integer("quote_size", 1),
                .refresh_ms = p.integer("refresh_ms", 1),
                .inventory_limit = p.integer("inventory_limit", 0),
                .skew_factor = p.number("skew_factor", 0),
            };
        case gw::AgentType::Informed:
            return gw::InformedParams{
                .signal_noise = p.number("signal_noise", 0),
                .signal_delay_ms = p.integer("signal_delay_ms", 0),
                .threshold_ticks = p.integer("threshold_ticks", 0),
                .aggression = p.number("aggression", 0, 1),
            };
        case gw::AgentType::Momentum:
            return gw::MomentumParams{
                .lookback_ms = p.integer("lookback_ms", 1),
                .aggression = p.number("aggression", 0, 1),
                .size_dist = parse_size(p.object("size_dist")),
            };
    }
    Reader::fail("invalid_value", "type", "unknown agent type");
}

gw::Population parse_population(const json& value, const std::string& path) {
    const Reader r(value, path);
    const auto type = r.choice<gw::AgentType>("type",
                                              {
                                                  {"noise", gw::AgentType::Noise},
                                                  {"market_maker", gw::AgentType::MarketMaker},
                                                  {"informed", gw::AgentType::Informed},
                                                  {"momentum", gw::AgentType::Momentum},
                                              });
    return gw::Population{
        .type = type,
        .count = r.integer("count", 0, kMaxPopulationCount),
        .feed_latency = parse_latency(r.object("feed_latency")),
        .order_latency = parse_latency(r.object("order_latency")),
        .params = parse_params(type, r.object("params")),
    };
}

}  // namespace

gateway::SimConfig parse_config(const json& body) {
    const Reader r(body, "");

    gw::SimConfig config{};
    config.seed = static_cast<std::uint64_t>(r.integer("seed", 0));
    config.horizon_ns = r.integer("horizon_ns", kMinHorizonNs, kMaxHorizonNs);
    config.base_interval_ns = r.integer("base_interval_ns", kBaseIntervalStepNs, config.horizon_ns);
    if (config.base_interval_ns % kBaseIntervalStepNs != 0) {
        Reader::fail("invalid_value", "base_interval_ns", "must be a multiple of 100ms");
    }

    const Reader instrument = r.object("instrument");
    config.instrument = gw::Instrument{
        .tick_size = instrument.integer("tick_size", 1),
        .initial_price = instrument.integer("initial_price", 1),
        .lot_size = instrument.integer("lot_size", 1),
        .price_band_ticks = instrument.integer("price_band_ticks", 1),
    };

    const Reader fundamental = r.object("fundamental");
    config.fundamental = gw::Fundamental{
        .volatility_per_sec = fundamental.number("volatility_per_sec", 0, 0.01),
        .jump_rate_per_sec = fundamental.number("jump_rate_per_sec", 0, 10),
        .jump_size = fundamental.number("jump_size", 0),
    };

    const Reader rules = r.object("rules");
    config.rules = gw::Rules{
        .allocation = rules.choice<gw::Allocation>(
            "allocation",
            {{"price_time", gw::Allocation::PriceTime}, {"pro_rata", gw::Allocation::ProRata}}),
        .maker_fee_bps = rules.number("maker_fee_bps", -10, 10),
        .taker_fee_bps = rules.number("taker_fee_bps", -10, 10),
        .post_only_enabled = rules.boolean("post_only_enabled"),
        .market_order_protection_ticks = rules.integer("market_order_protection_ticks", 0),
        .self_trade_prevention = rules.choice<gw::SelfTradePrevention>(
            "self_trade_prevention",
            {
                {"none", gw::SelfTradePrevention::None},
                {"cancel_oldest", gw::SelfTradePrevention::CancelOldest},
                {"cancel_newest", gw::SelfTradePrevention::CancelNewest},
                {"cancel_both", gw::SelfTradePrevention::CancelBoth},
            }),
    };

    const json& populations = r.array("populations");
    std::int64_t agents = 0;
    for (std::size_t i = 0; i < populations.size(); ++i) {
        config.populations.push_back(
            parse_population(populations[i], "populations[" + std::to_string(i) + "]"));
        agents += config.populations.back().count;
    }
    if (agents == 0) {
        Reader::fail("required", "populations", "add at least one agent");
    }

    const Reader engine = r.object("engine");
    config.threading = engine.choice<gw::Threading>("threading",
                                                    {{"A", gw::Threading::A},
                                                     {"B", gw::Threading::B},
                                                     {"C", gw::Threading::C},
                                                     {"D", gw::Threading::D}});

    return config;
}

}  // namespace si::api
