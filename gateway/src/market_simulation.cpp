#include "si/gateway/market_simulation.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <stdexcept>

#include "si/bench/tsc_clock.hpp"

namespace si::gateway {

namespace {

constexpr std::int64_t kMs = 1'000'000;
constexpr std::int64_t kMarkoutHorizonNs = 1'000'000'000;
constexpr std::uint64_t kLatencyStreamBit = std::uint64_t{1} << 62U;

analytics::Side to_analytics(sim::Side side) {
    return side == sim::Side::Buy ? analytics::Side::Buy : analytics::Side::Sell;
}

constexpr std::int64_t kMaxLatencyNs = 86'400'000'000'000;  // 24 h, the longest run

std::int64_t draw_latency(const sim::Distribution& dist, sim::Rng& rng) {
    return sim::sample_int(dist, rng, 0, kMaxLatencyNs);
}

// Calibrated once per process (takes ~20 ms)
const bench::TscClock& clock() {
    static const bench::TscClock instance;
    return instance;
}

// Bar chart range: 40 equal buckets up to a bit past p99
constexpr std::size_t kChartBuckets = 40;

LatencyHistogram report(const bench::LatencyHistogram& h) {
    if (h.count() == 0) {
        return LatencyHistogram{};
    }
    const bench::LatencySummary s = h.summary();
    const std::uint64_t width =
        std::max<std::uint64_t>(1, (s.p99 * 5 / 4 + kChartBuckets - 1) / kChartBuckets);
    LatencyHistogram out{
        .p50 = static_cast<std::int64_t>(s.p50),
        .p90 = static_cast<std::int64_t>(s.p90),
        .p99 = static_cast<std::int64_t>(s.p99),
        .p999 = static_cast<std::int64_t>(s.p999),
        .max = static_cast<std::int64_t>(s.max),
        .bucket_width_ns = static_cast<std::int64_t>(width),
        .buckets = {},
    };
    for (const std::uint64_t c : h.linear_buckets(width, kChartBuckets)) {
        out.buckets.push_back(static_cast<std::int64_t>(c));
    }
    return out;
}

[[noreturn]] void too_many_messages() {
    throw std::runtime_error(
        "too many messages at once: use fewer agents, slower timers or a lower arrival rate");
}

// Nearest-rank percentile of a sorted vector
double percentile(const std::vector<double>& sorted, double p) {
    if (sorted.empty()) {
        return 0.0;
    }
    const auto n = static_cast<double>(sorted.size());
    const auto rank = static_cast<std::size_t>(std::max(1.0, std::ceil(p * n)));
    return sorted[std::min(rank, sorted.size()) - 1];
}

}  // namespace

// --- FundamentalTape -------------------------------------------------------------

FundamentalTape::FundamentalTape(const sim::FundamentalParams& params,
                                 std::uint64_t seed,
                                 std::int64_t window_ns)
    : process_(params, seed), step_ns_(params.step_ns), window_ns_(window_ns) {
    advance(0);
}

void FundamentalTape::advance(std::int64_t now) {
    if (now < next_) {
        return;  // called for every event, but there is a new point only every 1 ms
    }
    while (next_ <= now) {
        points_.push_back({next_, process_.value_at(next_)});
        next_ += step_ns_;
    }
    // Keep one point at or before now - window, so lookups in the window work
    while (points_.size() > 1 && points_[1].t <= now - window_ns_) {
        points_.pop_front();
    }
}

double FundamentalTape::at(std::int64_t t) const {
    const auto it = std::upper_bound(
        points_.begin(), points_.end(), t, [](std::int64_t x, const Point& p) { return x < p.t; });
    return it == points_.begin() ? points_.front().value : std::prev(it)->value;
}

// --- MarketSimulation ------------------------------------------------------------

namespace {

std::int64_t max_signal_delay(const SimConfig& config) {
    std::int64_t delay = 0;
    for (const Population& pop : config.populations) {
        if (const auto* p = std::get_if<sim::InformedParams>(&pop.params)) {
            delay = std::max(delay, p->signal_delay_ms * kMs);
        }
    }
    return delay;
}

}  // namespace

MarketSimulation::MarketSimulation(const SimConfig& config)
    : config_(config),
      end_ns_(config.burn_in_ns + config.horizon_ns),
      bucket_count_(config.horizon_ns / config.base_interval_ns),
      fundamental_(
          sim::FundamentalParams{
              .initial_ticks = static_cast<double>(config.instrument.initial_price),
              .volatility_per_sec = config.fundamental.volatility_per_sec,
              .jump_rate_per_sec = config.fundamental.jump_rate_per_sec,
              .jump_size_ticks = config.fundamental.jump_size,
              .volatility_variation = config.fundamental.volatility_variation,
              .volatility_memory_sec = config.fundamental.volatility_memory_sec,
          },
          config.seed,
          max_signal_delay(config) + kMs),
      buckets_(config.instrument.initial_price),
      quality_(kMarkoutHorizonNs),
      last_trade_price_(config.instrument.initial_price) {
    const std::int64_t initial = config.instrument.initial_price;

    for (std::uint32_t p = 0; p < config.populations.size(); ++p) {
        const Population& pop = config.populations[p];
        markouts_.push_back({analytics::MarkoutTracker(kMarkoutHorizonNs)});
        for (std::int64_t i = 0; i < pop.count; ++i) {
            const std::uint64_t stream = sim::agent_stream(p, static_cast<std::uint64_t>(i));
            const auto index = static_cast<std::uint32_t>(agents_.size());
            AgentSlot slot{
                .agent = sim::make_agent(pop.params,
                                         index,
                                         sim::Rng(config.seed, stream),
                                         initial,
                                         config.rules.maker_fee_bps),
                .population = p,
                .latency_rng = sim::Rng(config.seed, stream | kLatencyStreamBit),
            };
            switch (pop.type) {
                case AgentType::Noise:
                    slot.pull_book = true;
                    break;
                case AgentType::MarketMaker:
                    push_book_.push_back(index);
                    break;
                case AgentType::Informed: {
                    const auto& params = std::get<sim::InformedParams>(pop.params);
                    push_book_.push_back(index);
                    slot.signal_delay_ns = params.signal_delay_ms * kMs;
                    slot.signal_period_ns = std::max(slot.signal_delay_ns, kMs);
                    break;
                }
                case AgentType::Momentum:
                    push_trades_.push_back(index);
                    break;
            }
            agents_.push_back(std::move(slot));
        }
    }
    ledgers_.resize(agents_.size());

    book_history_.push_back(book_.top(0));
    for (std::uint32_t a = 0; a < agents_.size(); ++a) {
        if (const std::int64_t t = sim::start(agents_[a].agent, 0); t < end_ns_) {
            queue_.push(t, {a, Wakeup{}});
        }
        if (agents_[a].signal_period_ns > 0) {
            queue_.push(0, {a, Signal{}});
        }
    }
}

Bucket MarketSimulation::next_bucket() {
    return next_bucket([] { return false; }).value();
}

bool MarketSimulation::run_until(std::int64_t end, const std::function<bool()>& stop) {
    while (!queue_.empty() && queue_.next_time() < end) {
        if (stop()) {
            return false;
        }
        if (queue_.size() + notes_ > kMaxHeld) {
            too_many_messages();
        }
        auto event = queue_.pop();
        fundamental_.advance(event.time_ns);
        handle(event.time_ns, event.seq, event.payload);
    }
    fundamental_.advance(end);
    return true;
}

bool MarketSimulation::burn_in_step(const std::function<bool()>& stop) {
    const std::int64_t end = std::min(burned_in_ns_ + config_.base_interval_ns, config_.burn_in_ns);
    if (!run_until(end, stop)) {
        return false;
    }
    burned_in_ns_ = end;
    if (!in_burn_in()) {
        start_measuring();
    }
    return true;
}

void MarketSimulation::start_measuring() {
    // The metrics that need a mid or a spread start from the current book
    const sim::BookTop top = book_.top(config_.burn_in_ns);
    const analytics::BookSnapshot book{.t = config_.burn_in_ns, .bid = top.bid, .ask = top.ask};

    buckets_ = analytics::BucketAggregator(last_trade_price_);
    buckets_.on_book(book);
    quality_ = analytics::MarketQualityAccumulator(kMarkoutHorizonNs);
    quality_.on_book(book);
    for (PopulationMarkout& m : markouts_) {
        m = PopulationMarkout{analytics::MarkoutTracker(kMarkoutHorizonNs)};
        m.tracker.on_book(book, [](const analytics::ResolvedTrade&) {});
    }

    // Positions too: P&L is that of the trades from here on. Orders already in
    // the book can still trade, but don't count for the fill ratio.
    ledgers_.assign(ledgers_.size(), Ledger{});
    live_limits_.clear();
    times_to_fill_.clear();

    counters_ = {};
    latency_ = {};
    engine_ns_ = 0;
}

std::optional<Bucket> MarketSimulation::next_bucket(const std::function<bool()>& stop) {
    while (in_burn_in()) {
        if (!burn_in_step(stop)) {
            return std::nullopt;
        }
    }

    const std::int64_t start = bucket_ * config_.base_interval_ns;  // as reported
    const std::int64_t end = config_.burn_in_ns + start + config_.base_interval_ns;
    if (!run_until(end, stop)) {
        return std::nullopt;
    }
    const double value = fundamental_.at(end);

    // Depth is only reported at bucket boundaries
    const sim::BookTop top = book_.top(end);
    analytics::BookSnapshot snapshot{.t = end, .bid = top.bid, .ask = top.ask};
    book_.depth(sim::Side::Buy, snapshot.bid_qty);
    book_.depth(sim::Side::Sell, snapshot.ask_qty);
    buckets_.on_book(snapshot);

    const analytics::BucketMetrics m = buckets_.close(start);
    quality_.on_sample(static_cast<double>(m.mid), value);
    ++bucket_;

    return Bucket{
        .t = m.t,
        .open = m.open,
        .high = m.high,
        .low = m.low,
        .close = m.close,
        .volume = m.volume,
        .trades = m.trades,
        .mid = m.mid,
        .fundamental = std::llround(value),
        .spread_ticks = m.spread_ticks,
        .depth_bid = m.depth_bid,
        .depth_ask = m.depth_ask,
        .imbalance = m.imbalance,
    };
}

void MarketSimulation::handle(std::int64_t now, std::uint64_t seq, Event& event) {
    const std::uint32_t a = event.agent;
    AgentSlot& slot = agents_[a];
    if (!std::holds_alternative<Arrive>(event.what)) {  // that is for the book, not the agent
        read_notes(slot, now, seq);
    }

    std::visit(
        [&](auto& what) {
            using T = std::decay_t<decltype(what)>;
            if constexpr (std::is_same_v<T, Wakeup>) {
                if (slot.pull_book) {
                    const std::int64_t seen =
                        now - draw_latency(config_.populations[slot.population].feed_latency,
                                           slot.latency_rng);
                    sim::on_book(slot.agent, book_seen_at(seen), pending_);
                }
                const std::int64_t next = sim::on_wakeup(slot.agent, now, pending_);
                if (next < end_ns_) {
                    queue_.push(next, {a, Wakeup{}});
                }
                send(now, a);
            } else if constexpr (std::is_same_v<T, Signal>) {
                sim::on_signal(slot.agent, fundamental_.at(now - slot.signal_delay_ns), pending_);
                if (now + slot.signal_period_ns < end_ns_) {
                    queue_.push(now + slot.signal_period_ns, {a, Signal{}});
                }
                send(now, a);
            } else if constexpr (std::is_same_v<T, Arrive>) {
                execute(now, what.command);
            } else {
                sim::on_book(slot.agent, what.book, pending_);
                send(now, a);
            }
        },
        event.what);
}

void MarketSimulation::send(std::int64_t now, std::uint32_t a) {
    AgentSlot& slot = agents_[a];
    const sim::Distribution& latency = config_.populations[slot.population].order_latency;
    for (const sim::Command& command : pending_) {
        const std::int64_t at = slot.to_book.arrival(now, draw_latency(latency, slot.latency_rng));
        if (at < end_ns_) {
            queue_.push(at, {a, Arrive{command}});
        }
    }
    pending_.clear();
}

void MarketSimulation::deliver(std::int64_t now, std::uint32_t a, Message what) {
    AgentSlot& slot = agents_[a];
    const sim::Distribution& latency = config_.populations[slot.population].feed_latency;
    const std::int64_t at = slot.to_agent.arrival(now, draw_latency(latency, slot.latency_rng));
    if (at < end_ns_) {
        queue_.push(at, {a, what});
    }
}

void MarketSimulation::note(std::int64_t now,
                            std::uint32_t a,
                            std::variant<sim::Print, sim::Fill> what) {
    AgentSlot& slot = agents_[a];
    const sim::Distribution& latency = config_.populations[slot.population].feed_latency;
    const std::int64_t at = slot.to_agent.arrival(now, draw_latency(latency, slot.latency_rng));
    // Those that have arrived come before anything the agent will act on, so
    // reading them now keeps the inbox to what is still on its way
    const std::uint64_t seq = queue_.take_seq();
    read_notes(slot, now, 0);
    if (at < end_ns_) {
        slot.inbox.push({at, seq, what});
        ++notes_;
    }
}

void MarketSimulation::read_notes(AgentSlot& slot, std::int64_t t, std::uint64_t seq) {
    while (!slot.inbox.empty()) {
        const Note& next = slot.inbox.front();
        if (next.t > t || (next.t == t && next.seq > seq)) {
            break;
        }
        if (const auto* print = std::get_if<sim::Print>(&next.what)) {
            sim::on_print(slot.agent, *print);
        } else {
            sim::on_fill(slot.agent, std::get<sim::Fill>(next.what));
        }
        slot.inbox.pop();
        --notes_;
    }
}

void MarketSimulation::execute(std::int64_t now, const sim::Command& command) {
    if (tape_ != nullptr) {
        tape_->add(now, command);
    }
    const std::uint32_t owner = sim::agent_of(command.id);
    if (command.type == sim::CommandType::Cancel) {
        ++counters_.cancels;
    } else {
        ++counters_.orders;
    }
    if (command.type == sim::CommandType::Limit) {
        ++ledgers_[owner].limits_sent;
        live_limits_.emplace(command.id, LiveLimit{now, false});
    }

    book_events_.clear();
    const std::uint64_t started = bench::TscClock::now();
    book_.execute(now, command, book_events_);
    const std::uint64_t ns = clock().elapsed_ns(started, bench::TscClock::now());

    engine_ns_ += static_cast<std::int64_t>(ns);
    latency_.record(command.type, !book_events_.prints.empty(), ns);

    // Trades first, against the book as it was before them
    for (const sim::Print& print : book_events_.prints) {
        ++counters_.trades;
        last_trade_price_ = print.price;
        const analytics::Trade trade{
            print.t, print.price, print.qty, to_analytics(print.aggressor)};
        buckets_.on_trade(trade);
        quality_.on_trade(trade);
        for (const std::uint32_t a : push_trades_) {
            note(now, a, print);
        }
    }
    for (const sim::Fill& fill : book_events_.fills) {
        record_fill(now, fill);
        note(now, sim::agent_of(fill.id), fill);
    }

    on_book_changed(now);
    check_size();
}

void MarketSimulation::record_fill(std::int64_t now, const sim::Fill& fill) {
    const std::uint32_t owner = sim::agent_of(fill.id);
    Ledger& ledger = ledgers_[owner];

    if (fill.qty > 0) {
        const double notional = static_cast<double>(fill.price) * static_cast<double>(fill.qty);
        ledger.cash -= sim::sign(fill.side) * notional;
        ledger.position += sim::sign(fill.side) * fill.qty;
        ledger.volume += fill.qty;
        const double bps = fill.maker ? config_.rules.maker_fee_bps : config_.rules.taker_fee_bps;
        ledger.fees += bps / 10'000.0 * notional;

        markouts_[agents_[owner].population].tracker.on_trade(
            {now, fill.price, fill.qty, to_analytics(fill.side)});

        if (const auto it = live_limits_.find(fill.id);
            it != live_limits_.end() && !it->second.filled) {
            it->second.filled = true;
            ++ledger.limits_filled;
            times_to_fill_.push_back(now - it->second.arrived);
        }
    }
    if (fill.done) {
        live_limits_.erase(fill.id);
    }
}

void MarketSimulation::on_book_changed(std::int64_t now) {
    // Agents and the metrics only look at the top of the book; most commands
    // (orders behind the touch, their cancels) leave it as it was
    const sim::BookTop top = book_.top(now);
    const sim::BookTop& last = book_history_.back();
    if (top.bid == last.bid && top.ask == last.ask && top.bid_qty == last.bid_qty &&
        top.ask_qty == last.ask_qty) {
        return;
    }

    const analytics::BookSnapshot snapshot{.t = now, .bid = top.bid, .ask = top.ask};
    quality_.on_book(snapshot);
    for (PopulationMarkout& m : markouts_) {
        m.tracker.on_book(snapshot, [&](const analytics::ResolvedTrade& r) {
            const auto qty = static_cast<double>(r.trade.qty);
            m.sum += qty * analytics::markout_ticks(r, r.trade.aggressor);
            m.qty += qty;
        });
    }

    book_history_.push_back(top);
    while (book_history_.size() > 1 && book_history_[1].t <= now - kBookHistoryNs) {
        book_history_.pop_front();
    }

    for (const std::uint32_t a : push_book_) {
        deliver(now, a, BookUpdate{top});
    }
}

void MarketSimulation::check_size() const {
    std::size_t held = queue_.size() + notes_ + book_history_.size();
    for (const PopulationMarkout& m : markouts_) {
        held += m.tracker.pending();
    }
    if (held > kMaxHeld) {
        too_many_messages();
    }
}

sim::BookTop MarketSimulation::book_seen_at(std::int64_t t) const {
    const auto it = std::upper_bound(
        book_history_.begin(), book_history_.end(), t, [](std::int64_t x, const sim::BookTop& b) {
            return x < b.t;
        });
    return it == book_history_.begin() ? book_history_.front() : *std::prev(it);
}

double MarketSimulation::final_mid() const {
    const sim::BookTop top = book_.top(end_ns_);
    return top.two_sided() ? top.mid() : static_cast<double>(last_trade_price_);
}

SimSummary MarketSimulation::summary() {
    const analytics::MarketQualityStats q = quality_.finish(end_ns_);
    for (PopulationMarkout& m : markouts_) {
        m.tracker.finish(end_ns_, [&](const analytics::ResolvedTrade& r) {
            const auto qty = static_cast<double>(r.trade.qty);
            m.sum += qty * analytics::markout_ticks(r, r.trade.aggressor);
            m.qty += qty;
        });
    }

    std::int64_t limits_sent = 0;
    std::int64_t limits_filled = 0;
    for (const Ledger& l : ledgers_) {
        limits_sent += l.limits_sent;
        limits_filled += l.limits_filled;
    }
    std::int64_t median_ttf = 0;
    if (!times_to_fill_.empty()) {
        const auto mid =
            times_to_fill_.begin() + static_cast<std::ptrdiff_t>(times_to_fill_.size() / 2);
        std::nth_element(times_to_fill_.begin(), mid, times_to_fill_.end());
        median_ttf = *mid;
    }

    SimSummary summary{};
    summary.market_quality = MarketQuality{
        .time_weighted_spread_ticks = q.time_weighted_spread_ticks,
        .effective_spread_bps = q.effective_spread_bps,
        .realized_spread_bps = q.realized_spread_bps,
        .price_efficiency_rmse = q.price_efficiency_rmse,
        .realized_volatility = q.realized_volatility,
        .fill_ratio = limits_sent > 0
                          ? static_cast<double>(limits_filled) / static_cast<double>(limits_sent)
                          : 0.0,
        .median_time_to_fill_ns = median_ttf,
    };

    // Mark to market at the final mid, net of fees
    const double mark = final_mid();
    for (std::uint32_t p = 0; p < config_.populations.size(); ++p) {
        std::vector<double> pnl;
        std::int64_t volume = 0;
        double fees = 0.0;
        std::int64_t sent = 0;
        std::int64_t filled = 0;
        for (std::uint32_t a = 0; a < agents_.size(); ++a) {
            if (agents_[a].population != p) {
                continue;
            }
            const Ledger& l = ledgers_[a];
            pnl.push_back(l.cash + static_cast<double>(l.position) * mark - l.fees);
            volume += l.volume;
            fees += l.fees;
            sent += l.limits_sent;
            filled += l.limits_filled;
        }
        std::sort(pnl.begin(), pnl.end());

        double total = 0.0;
        for (const double x : pnl) {
            total += x;
        }
        const double n = std::max<double>(1.0, static_cast<double>(pnl.size()));
        const double mean = total / n;
        double variance = 0.0;
        for (const double x : pnl) {
            variance += (x - mean) * (x - mean);
        }

        const PopulationMarkout& m = markouts_[p];
        summary.agents.push_back(AgentStats{
            .type = config_.populations[p].type,
            .count = config_.populations[p].count,
            .pnl_total = total,
            .pnl_mean = mean,
            .pnl_std = std::sqrt(variance / n),
            .pnl_p5 = percentile(pnl, 0.05),
            .pnl_p95 = percentile(pnl, 0.95),
            .volume = volume,
            .fill_ratio = sent > 0 ? static_cast<double>(filled) / static_cast<double>(sent) : 0.0,
            .fees_paid = fees,
            .markout_1s_ticks = m.qty > 0.0 ? m.sum / m.qty : 0.0,
        });
    }

    summary.latency = EngineLatency{
        .overall = report(latency_.overall),
        .limit_resting = report(latency_.limit_resting),
        .limit_crossing = report(latency_.limit_crossing),
        .cancel = report(latency_.cancel),
        .modify = {},  // no modifies yet
    };
    summary.engine_ns = engine_ns_;
    return summary;
}

}  // namespace si::gateway
