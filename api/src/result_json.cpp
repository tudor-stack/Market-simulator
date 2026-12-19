#include "si/api/result_json.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace si::api {

namespace gw = si::gateway;
using nlohmann::json;

namespace {

// Price display: ticks / kPriceScale (same as the web mock)
constexpr std::int64_t kPriceScale = 100;

template <typename T>
json slice(const std::vector<T>& column, std::size_t from) {
    const auto start = column.begin() + static_cast<std::ptrdiff_t>(std::min(from, column.size()));
    return json(std::vector<T>(start, column.end()));
}

std::string agent_type_name(gw::AgentType type) {
    switch (type) {
        case gw::AgentType::Noise:
            return "noise";
        case gw::AgentType::MarketMaker:
            return "market_maker";
        case gw::AgentType::Informed:
            return "informed";
        case gw::AgentType::Momentum:
            return "momentum";
    }
    return "unknown";
}

std::string threading_name(gw::Threading threading) {
    switch (threading) {
        case gw::Threading::A:
            return "A";
        case gw::Threading::B:
            return "B";
        case gw::Threading::C:
            return "C";
        case gw::Threading::D:
            return "D";
    }
    return "A";
}

json histogram_json(const gw::LatencyHistogram& h) {
    return {{"p50", h.p50},
            {"p90", h.p90},
            {"p99", h.p99},
            {"p999", h.p999},
            {"max", h.max},
            {"bucket_width_ns", h.bucket_width_ns},
            {"buckets", h.buckets}};
}

// Latency is only known at the end in the stub; zeros until then
json latency_json(const gw::SimSummary* summary) {
    const gw::LatencyHistogram empty{0, 0, 0, 0, 0, 10, {}};
    const auto pick = [&](const gw::LatencyHistogram gw::EngineLatency::*field) {
        return histogram_json((summary != nullptr) ? summary->latency.*field : empty);
    };
    return {
        {"overall", pick(&gw::EngineLatency::overall)},
        {"limit_resting", pick(&gw::EngineLatency::limit_resting)},
        {"limit_crossing", pick(&gw::EngineLatency::limit_crossing)},
        {"cancel", pick(&gw::EngineLatency::cancel)},
        {"modify", pick(&gw::EngineLatency::modify)},
    };
}

json market_quality_json(const gw::MarketQuality& q) {
    return {
        {"time_weighted_spread_ticks", q.time_weighted_spread_ticks},
        {"effective_spread_bps", q.effective_spread_bps},
        {"realized_spread_bps", q.realized_spread_bps},
        {"price_efficiency_rmse", q.price_efficiency_rmse},
        {"realized_volatility", q.realized_volatility},
        {"fill_ratio", q.fill_ratio},
        {"median_time_to_fill_ns", q.median_time_to_fill_ns},
    };
}

json agents_json(const std::vector<gw::AgentStats>& agents) {
    json out = json::array();
    for (const auto& a : agents) {
        out.push_back({
            {"type", agent_type_name(a.type)},
            {"count", a.count},
            {"pnl_total", a.pnl_total},
            {"pnl_mean", a.pnl_mean},
            {"pnl_std", a.pnl_std},
            {"pnl_p5", a.pnl_p5},
            {"pnl_p95", a.pnl_p95},
            {"volume", a.volume},
            {"fill_ratio", a.fill_ratio},
            {"fees_paid", a.fees_paid},
            {"markout_1s_ticks", a.markout_1s_ticks},
        });
    }
    return out;
}

json nullable(const std::optional<std::int64_t>& x) {
    return x ? json(*x) : json(nullptr);
}

}  // namespace

void ResultColumns::push_back(const gw::Bucket& b) {
    t.push_back(b.t);
    o.push_back(b.open);
    h.push_back(b.high);
    l.push_back(b.low);
    c.push_back(b.close);
    v.push_back(b.volume);
    n.push_back(b.trades);
    mid.push_back(b.mid);
    fundamental.push_back(b.fundamental);
    spread_ticks.push_back(b.spread_ticks);
    depth_bid.push_back(b.depth_bid);
    depth_ask.push_back(b.depth_ask);
    imbalance.push_back(b.imbalance);
}

void ResultColumns::clear() {
    *this = ResultColumns{};
}

json status_json(const std::string& run_id, RunState state, double progress) {
    json out = {{"run_id", run_id}};
    switch (state) {
        case RunState::Queued:
            out["status"] = "queued";
            break;
        case RunState::Running:
            out["status"] = "running";
            out["progress"] = progress;
            break;
        case RunState::Completed:
            out["status"] = "completed";
            break;
        case RunState::Cancelled:
            out["status"] = "cancelled";
            break;
    }
    return out;
}

json result_json(const ResultView& r) {
    const auto& cols = r.columns;
    const std::size_t from = r.from;
    const auto& counters = r.counters;

    std::optional<std::int64_t> throughput;
    if (r.wall_ms && *r.wall_ms > 0) {
        throughput = counters.total() * 1000 / *r.wall_ms;
    }

    return {
        {"run_id", r.run_id},
        {"seed", r.config.seed},
        {"config_hash", r.config_hash},
        {"complete", r.complete},
        {"offset", from},
        {"meta",
         {
             {"horizon_ns", r.config.horizon_ns},
             {"base_interval_ns", r.config.base_interval_ns},
             {"tick_size", r.config.instrument.tick_size},
             {"price_scale", kPriceScale},
             {"burn_in_ns", 0},
             {"sim_wall_ms", nullable(r.wall_ms)},
         }},
        {"candles",
         {
             {"t", slice(cols.t, from)},
             {"o", slice(cols.o, from)},
             {"h", slice(cols.h, from)},
             {"l", slice(cols.l, from)},
             {"c", slice(cols.c, from)},
             {"v", slice(cols.v, from)},
             {"n", slice(cols.n, from)},
         }},
        {"series",
         {
             {"mid", slice(cols.mid, from)},
             {"fundamental", slice(cols.fundamental, from)},
             {"spread_ticks", slice(cols.spread_ticks, from)},
             {"depth_bid", slice(cols.depth_bid, from)},
             {"depth_ask", slice(cols.depth_ask, from)},
             {"imbalance", slice(cols.imbalance, from)},
         }},
        {"market_quality",
         (r.summary != nullptr) ? market_quality_json(r.summary->market_quality) : json(nullptr)},
        {"agents", (r.summary != nullptr) ? agents_json(r.summary->agents) : json(nullptr)},
        {"engine",
         {
             {"total_commands", counters.total()},
             {"orders", counters.orders},
             {"cancels", counters.cancels},
             {"modifies", counters.modifies},
             {"trades", counters.trades},
             {"sim_wall_ms", nullable(r.wall_ms)},
             {"throughput_ops_sec", nullable(throughput)},
             {"threading", threading_name(r.config.threading)},
             {"latency_ns", latency_json(r.summary)},
             {"note", "engine-internal command processing only; excludes agent logic and I/O"},
         }},
        {"warnings", json::array()},
    };
}

json error_json(const std::string& code, const std::string& message, const std::string& field) {
    json error = {{"code", code}, {"message", message}};
    if (!field.empty()) {
        error["field"] = field;
    }
    return {{"error", error}};
}

json schema_json() {
    const json latency_kinds = {"lognormal", "uniform", "constant"};
    const auto param = [](const std::string& path, const std::string& type, json default_value) {
        return json{{"path", path}, {"type", type}, {"default", std::move(default_value)}};
    };
    const auto range = [&](const std::string& path,
                           const std::string& type,
                           json default_value,
                           double min,
                           double max,
                           const std::string& unit = "") {
        json p = param(path, type, std::move(default_value));
        p["min"] = min;
        p["max"] = max;
        if (!unit.empty()) {
            p["unit"] = unit;
        }
        return p;
    };
    const auto options =
        [&](const std::string& path, const std::string& type, json default_value, json values) {
            json p = param(path, type, std::move(default_value));
            p["values"] = std::move(values);
            return p;
        };

    json params = json::array({
        range("seed", "int", 42, 0, 9007199254740991.0),
        range("horizon_ns", "int", 60'000'000'000, 60e9, 86'400e9, "ns"),
        range("base_interval_ns", "int", 100'000'000, 100e6, 86'400e9, "ns"),
        range("instrument.tick_size", "int", 1, 1, 1e9),
        range("instrument.initial_price", "int", 10'000, 1, 1e12, "ticks"),
        range("instrument.lot_size", "int", 1, 1, 1e9),
        range("instrument.price_band_ticks", "int", 5'000, 1, 1e12, "ticks"),
        range("fundamental.volatility_per_sec", "float", 0.0002, 0, 0.01),
        range("fundamental.jump_rate_per_sec", "float", 0, 0, 10),
        range("fundamental.jump_size", "float", 0, 0, 1e9, "ticks"),
        options("rules.allocation", "enum", "price_time", {"price_time", "pro_rata"}),
        range("rules.maker_fee_bps", "float", -0.2, -10, 10, "bps"),
        range("rules.taker_fee_bps", "float", 0.5, -10, 10, "bps"),
        param("rules.post_only_enabled", "bool", true),
        range("rules.market_order_protection_ticks", "int", 50, 0, 1e12, "ticks"),
        options("rules.self_trade_prevention",
                "enum",
                "cancel_oldest",
                {"none", "cancel_oldest", "cancel_newest", "cancel_both"}),
        range("populations[].count", "int", 10, 0, 100'000),
        options("populations[].feed_latency", "distribution", nullptr, latency_kinds),
        options("populations[].order_latency", "distribution", nullptr, latency_kinds),
        options("engine.threading", "enum", "A", {"A", "B", "C", "D"}),
    });
    return {{"params", params}};
}

}  // namespace si::api
