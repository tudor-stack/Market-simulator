# SI — Limit Order Book, Matching Engine, and Market Design Laboratory

A single-instrument limit order book and matching engine in C++, built for latency and measured rigorously, wrapped in an agent-based market simulator that lets you change the rules of the market and observe what happens.

---

## Table of Contents

- [Goal](#goal)
- [What the System Does](#what-the-system-does)
- [Design](#design)
  - [Engine](#engine)
  - [Agents](#agents)
  - [Execution Modes](#execution-modes)
  - [Architecture](#architecture)
  - [Concurrency](#concurrency)
  - [Market Data Feed](#market-data-feed)
- [Benchmark Methodology](#benchmark-methodology)
- [Market Design Laboratory](#market-design-laboratory)
- [API](#api)
- [Setup and Development](#setup-and-development)
  - [Prerequisites](#prerequisites)
  - [Clone and Build](#clone-and-build)
  - [Benchmark the Book](#benchmark-the-book)
  - [Pre-commit Hooks](#pre-commit-hooks)
  - [Workflow: Issues, Branches, and PRs](#workflow-issues-branches-and-prs)
  - [Commit Message Format](#commit-message-format)
  - [Branch Naming Convention](#branch-naming-convention)
  - [What Happens Automatically](#what-happens-automatically)
- [Layout](#layout)
- [Scope and Honesty](#scope-and-honesty)
- [Milestones](#milestones)

---

## Goal

Three claims, each backed by an artifact in this repository:

1. **Exchange-grade matching, done correctly.** Price-time priority, full order type coverage, faithful edge-case behaviour. Evidenced by a differential fuzz harness against a deliberately naive reference implementation.

2. **Latency engineering that is measured, not asserted.** Data structures chosen for cache behaviour, zero allocation on the hot path, and a documented sequence of optimizations each with before/after percentiles and a confirmed mechanism. Evidenced by `BENCHMARKS.md`.

3. **Market microstructure understood, not decorated.** Spread, depth, impact, and adverse selection emerge from agent interaction rather than being hardcoded, and the simulator is used to run controlled experiments on market rules. Evidenced by the experiment results in `docs/`.

The engine's speed is not an end in itself here. It is the enabling constraint: a parameter sweep is hundreds of replications of a market, and an engine fast enough makes that interactive rather than an overnight job.

---

## What the System Does

```
config + seed → agents → orders → [matching engine] → feed → analytics
                  ↑                                     │
                  └─────────────────────────────────────┘
                        (agents react to the book)
```

Nothing about the market is scripted. The only exogenous input is a latent fundamental value `V(t)`: a random walk whose volatility rises and falls over time, as news does. Price, spread, depth, and market impact all emerge from agents reacting to each other and to their own delayed views of the book. Volatility clustering does not: it comes from `V(t)`, and disappears with `volatility_variation` at 0.

---

## Design

### Engine

- Prices are `int64_t` tick counts. No floating point anywhere in the engine.
- Price levels in a flat array over a bounded tick range, indexed arithmetically.
- Best bid/ask tracked incrementally, backed by a bitset over occupied levels for next-level lookup.
- Resting orders in an intrusive doubly-linked FIFO per level, nodes living in a pre-allocated slab with 32-bit index links.
- `order_id → slab index` via an open-addressing hash map, pre-sized, never rehashed on the hot path.
- Cancel is O(1): one hash lookup, one unlink, one free-list push.
- Order types: limit, market (with tick protection), IOC, FOK, post-only, cancel, modify. Size decrease keeps queue position; price change or size increase does not.
- No allocation, no exceptions, no virtual dispatch, no I/O, no logging on the hot path. Cold paths are out-of-line.

The engine has no clock and no sockets, depends on nothing, and does not know whether it is being benchmarked or driven live.

### Agents

Each agent has its own RNG stream seeded from `(global_seed, agent_id)`, its own feed latency, and its own order latency — both drawn from configurable distributions. An agent sees the book as its delayed feed has delivered it, not as it currently is. Adverse selection is not implemented anywhere; it falls out of this.

- **Noise traders** — Poisson (or Hawkes) arrivals, no view, random side and size. The volume that makes market making viable.
- **Market makers** — quote two-sided around their mid estimate, skew against inventory, re-quote on a timer and on large moves. The source of resting depth.
- **Informed traders** — act on a noisy, delayed estimate of `V(t)`. What anchors price to the fundamental, and what makes market making risky.
- **Momentum traders** — react to recent signed trade flow. Source of amplification and instability.

### Execution Modes

| Mode | Clock | Driver | Determinism |
|---|---|---|---|
| Batch / experiment | virtual | live agents | byte-identical per seed |
| Benchmark | none (open loop) | recorded flow tape | byte-identical per seed |

Same engine, same agent code, two harnesses. Benchmarks run against a deterministic tape so that measurement is reproducible; agents are never in the measured path.

### Architecture

The system is split into a C++ backend and a browser frontend, communicating over HTTP/JSON.

The backend is a single C++ binary with an embedded HTTP server. It receives a simulation configuration, runs the engine and agents, and returns results. The core boundary is a function: `SimResult run_simulation(const SimConfig& config)`. Everything above it (HTTP, JSON parsing, job management) is a thin shell; everything below it (engine, agents, analytics) is the project.

The frontend submits configurations, polls for progress, and renders results. During a run, the backend flushes computed data progressively — the chart grows from left to right as the simulation advances. Summary metrics arrive only when the run completes.

No WebSockets. Five stateless HTTP endpoints handle all communication (see [API](#api) below).

Diagrams of the modules, the life of a run and the event loop are in [`docs/design/architecture.md`](docs/design/architecture.md).

### Concurrency

Matching for a single instrument is strictly single-threaded — price-time priority is a total order, and that is the correct design rather than a limitation. Parallelism lives elsewhere, and four configurations are benchmarked against each other:

| | Architecture |
|---|---|
| **A** | Monolithic — decode, match, encode, publish on one thread |
| **B** | Pipelined — decode / match / encode across threads joined by SPSC rings |
| **C** | Sharded — N engine threads over disjoint instrument sets |
| **D** | Shared book behind a mutex, N workers — the deliberate strawman |

SPSC rings use power-of-two masking, locally cached opposite indices, acquire/release ordering, cache-line padding between producer and consumer state, and batched publish. All threads pinned; core placement is treated as a measured variable.

The headline result is **p99 latency against offered load** for all four configurations, not a single number per configuration. Config A is expected to win at low load — a ring handoff costs a cache line transfer that buys nothing when there is no work to overlap — and the crossover point where B takes over is the finding.

Configuration C is also how experiment sweeps are run: independent replications are perfectly parallel.

### Market Data Feed

ITCH-style binary: `AddOrder`, `OrderExecuted`, `OrderCancelled`, `OrderReplaced`, `Trade`, each with a monotonic sequence number, plus periodic snapshots for late joiners. A `reconstruct` tool rebuilds the book from a recorded feed and asserts it matches the engine's final state — both a correctness test and proof that the feed is complete.

---

## Benchmark Methodology

- **Open loop.** Arrival schedule is fixed in advance; if the engine falls behind, the lateness is measured. A closed-loop harness would silently hide queueing delay (coordinated omission).
- **Percentiles, never means.** p50 / p90 / p99 / p99.9 / max, into HDR histograms recorded in pre-allocated storage.
- `rdtscp` with the timer's own overhead measured and subtracted; `constant_tsc` and `nonstop_tsc` verified.
- Threads pinned, turbo and frequency scaling disabled, warmup discarded.
- Run-to-run variance reported across repeated runs. A result that cannot be reproduced is not a result.
- `perf stat` counters captured alongside each optimization to confirm the mechanism matches the hypothesis.

`BENCHMARKS.md` records every change as a commit, a one-line description, before/after percentiles, and the mechanism. Entries where the number got worse and the change was reverted are kept.

---

## Market Design Laboratory

The primary interface is not a trading screen — it is an experiment designer. You choose a baseline market configuration, pick parameters to sweep, run replications, and compare outcomes.

**Rules you can change:** tick size, maker/taker fees and rebates, lot size, price-time vs pro-rata allocation, self-trade prevention, market order protection bands, post-only availability.

**Population you can change:** counts and parameters of each agent type, latency distributions per type, uniform vs stratified latency.

**Environment you can change:** fundamental volatility and jump behaviour, Poisson vs Hawkes arrival clustering.

**Outcomes measured on every run:**

- *Market quality* — time-weighted spread, depth at touch and at N ticks, effective and realized spread, price efficiency against `V`, volatility, fill ratios, time-to-fill.
- *Welfare split* — market maker P&L, informed trader P&L, noise trader costs, fees collected. Most rule changes move value rather than destroying it; showing where is the point.
- *Fragility* — recovery time after a liquidity shock, worst gap, depth resilience.

### Experimental Discipline

- **Common random numbers** across compared configurations, so differences are attributable to the rule change rather than to luck.
- **Replications with confidence intervals.** No single-run results, no bar charts without error bars.
- **Burn-in** (`burn_in_ns`) discarded before measurement, with the length stated.
- **Baseline validation before any experiment.** The baseline must reproduce known stylized facts — fat-tailed returns, volatility clustering, square-root impact, imbalance predicting the next move — before comparative results from it mean anything.

### Preset Experiments

- Tick size sweep: does a smaller tick narrow spreads, or fragment depth and erode queue priority?
- Maker rebate sweep: how much of a rebate reaches the quoted spread? Agents ignore fees unless market makers have `fee_passthrough` above 0, and quotes are whole ticks, so use fees of 1 bps (1 tick at the default price) or more.
- Latency stratification: a market with a fast minority versus one with uniform latency at the same mean.
- Price-time versus pro-rata allocation.
- Informed trader density: spread should widen endogenously. [Done](docs/experiments/informed_traders.md), see below.

### First Result: Informed Traders and the Spread

![Effective spread, adverse selection and market makers' P&L against the number of informed traders](docs/experiments/informed_traders.svg)

*Mean of 10 seeds with its 95% interval.* The textbook expectation is that more informed traders widen the spread and cost market makers money. In this model that is only half right:

- The first informed traders **halve** the spread, because half of their orders rest inside it. When they can only take, the spread widens with every step, as expected.
- Market makers earn **more**, not less. Signals are noisy, so with more traders someone is always wrong enough to trade, and the makers earn from that. With nearly exact signals the gain almost disappears.

Setup, controls and limits are in [the full report](docs/experiments/informed_traders.md).

---

## API

Five endpoints. All JSON, all stateless HTTP.

| # | Trigger | Method | Path | Frontend sends | Backend returns |
|---|---|---|---|---|---|
| 1 | App loads | `GET` | `/api/schema` | nothing | parameter metadata |
| 2 | User hits Run | `POST` | `/api/simulations` | full config | run\_id |
| 3 | Polling loop | `GET` | `/api/simulations/{id}` | nothing | status + progress |
| 4 | During/after run | `GET` | `/api/simulations/{id}/result` | nothing | candles + series + metrics |
| 5 | User hits Cancel | `DELETE` | `/api/simulations/{id}` | nothing | confirmation |

### 1. `GET /api/schema` — parameter metadata

Returns the definition of every configurable parameter: type, min, max, default, unit, allowed values. The frontend builds its config form from this rather than hardcoding fields, so adding a parameter later requires no frontend change.

Covers: instrument settings, fundamental parameters, market rules, per-population-type strategy parameters, latency distribution options, and simulation settings (horizon, burn-in, base interval, threading config).

The schema lives in [`api/schema.json`](api/schema.json). The server embeds it at build time and the mock backend imports the same file, so they can't drift apart. `tests/schema_test.cpp` checks it against the config parser: every default is accepted, every `min`/`max` and choice is accepted, and values just outside them are rejected on the same field.

#### Response body

```jsonc
{
  "groups": [{ "id": "rules", "label": "Rules" }],    // form sections, in order
  "params": [                                         // top-level config fields
    {
      "path": "rules.taker_fee_bps",   // dotted path in the config
      "label": "Taker fee",
      "group": "rules",
      "type": "float",                 // "int" | "float" | "bool" | "enum" | "distribution"
      "default": 0.5,
      "min": -10,
      "max": 10,
      "unit": "bps",
      "description": "Fee charged to the aggressor"
    },
    {
      "path": "rules.allocation",
      "label": "Allocation",
      "group": "rules",
      "type": "enum",
      "default": "price_time",
      "choices": [
        { "label": "Price-time (FIFO)", "value": "price_time" },
        { "label": "Pro-rata", "value": "pro_rata" }
      ]
    }
  ],
  "distributions": {                  // per family: "latency" | "size" | "depth"
    "latency": [
      {
        "kind": "uniform",
        "label": "Uniform",
        "params": [
          { "path": "min_ns", "label": "Min", "type": "float", "default": 100000, "min": 0, "unit": "ns" },
          { "path": "max_ns", "label": "Max", "type": "float", "default": 1000000, "min_from": "min_ns", "unit": "ns" }
        ]
      }
    ]
  },
  "population": [                     // fields every population has
    { "path": "count", "label": "Agents", "type": "int", "default": 10, "min": 0, "max": 100000 },
    { "path": "feed_latency", "label": "Feed latency", "type": "distribution", "family": "latency", "default": null }
  ],
  "agents": [
    {
      "type": "market_maker",
      "label": "Market makers",
      "params": [                     // paths relative to population.params
        { "path": "quote_size", "label": "Quote size", "type": "int", "default": 100, "min": 1, "unit": "lots" }
      ],
      "default": { "type": "market_maker", "count": 5, "params": { "...": "..." } }
    }
  ]
}
```

`min`, `max`, `unit`, `choices` and `description` are optional. For `enum`, `choices` lists the allowed values; on a number it lists preset values (`horizon_ns`, `burn_in_ns`, `base_interval_ns`). `min_from` names a sibling field whose value is the minimum. A `distribution` field takes any kind of its `family`. Each agent's `default` is the population a new one starts from; all defaults together give the example request body below.

### 2. `POST /api/simulations` — submit a run

Accepts the full simulation configuration. Validates every field against the schema. On success, returns `202` with a `run_id` and begins the simulation. On validation failure, returns `400` with a field-level error (`code`, `field`, `message`).

Error body (all non-2xx responses use the same shape; `field` is present only for validation errors):

```json
{ "error": { "code": "out_of_range", "field": "rules.taker_fee_bps", "message": "must be between -10 and 10" } }
```

The backend does not block until the simulation finishes — it returns immediately and the frontend polls for progress.

#### Request body

```jsonc
{
  "seed": 42,
  "horizon_ns": 60000000000,          // 60 simulated seconds; min 1 min, max 24 hours
  "burn_in_ns": 0,                     // simulated before the horizon and discarded; at most half of it, 0 if left out
  "base_interval_ns": 100000000,       // 100ms — the smallest candle

  "instrument": {
    "tick_size": 1,                    // smallest price increment, in price units
    "initial_price": 10000,            // ticks
    "lot_size": 1,                     // minimum order size
    "price_band_ticks": 5000           // bounded tick range for the flat level array
  },

  "fundamental": {
    "volatility_per_sec": 0.0005,      // explicit time unit; the average when it varies
    "volatility_variation": 0.5,       // std of log volatility over time, 0 = constant; 0 if left out
    "volatility_memory_sec": 60,       // about how long a quiet or busy period lasts
    "jump_rate_per_sec": 0.0,
    "jump_size": 0.0
  },

  "rules": {
    "allocation": "price_time",        // "price_time" | "pro_rata"
    "maker_fee_bps": -0.2,             // negative = rebate
    "taker_fee_bps": 0.5,
    "post_only_enabled": true,
    "market_order_protection_ticks": 50,
    "self_trade_prevention": "cancel_oldest"  // "none" | "cancel_oldest" | "cancel_newest" | "cancel_both"
  },

  "populations": [
    {
      "type": "noise",
      "count": 200,
      "params": {
        "arrival_rate_per_sec": 5.0,
        "market_order_prob": 0.3,
        "size_dist":  { "kind": "lognormal", "mu": 4.0, "sigma": 1.0 },
        "depth_dist": { "kind": "geometric", "p": 0.4 }
      },
      "feed_latency":  { "kind": "lognormal", "median_ns": 500000, "sigma": 0.8 },
      "order_latency": { "kind": "lognormal", "median_ns": 300000, "sigma": 0.8 }
    },
    {
      "type": "market_maker",
      "count": 5,
      "params": {
        "half_spread_ticks": 2,
        "quote_size": 100,
        "refresh_ms": 50,
        "inventory_limit": 1000,
        "skew_factor": 0.002,
        "fee_passthrough": 0       // 0..1, share of the maker fee that moves the quotes; 0 if left out
      },
      "feed_latency":  { "kind": "lognormal", "median_ns": 20000, "sigma": 0.5 },
      "order_latency": { "kind": "lognormal", "median_ns": 15000, "sigma": 0.5 }
    },
    {
      "type": "informed",
      "count": 10,
      "params": {
        "signal_noise": 2.5,
        "signal_delay_ms": 100,
        "threshold_ticks": 3,
        "aggression": 0.5,
        "inventory_limit": 0       // lots, long or short; 0 = no limit, also if left out
      },
      "feed_latency":  { "kind": "lognormal", "median_ns": 50000, "sigma": 0.6 },
      "order_latency": { "kind": "lognormal", "median_ns": 30000, "sigma": 0.6 }
    },
    {
      "type": "momentum",
      "count": 15,
      "params": {
        "lookback_ms": 500,
        "aggression": 0.3,
        "size_dist": { "kind": "lognormal", "mu": 3.0, "sigma": 0.8 }
      },
      "feed_latency":  { "kind": "lognormal", "median_ns": 200000, "sigma": 0.7 },
      "order_latency": { "kind": "lognormal", "median_ns": 150000, "sigma": 0.7 }
    }
  ],

  "engine": { "threading": "A" }
}
```

Distributions are tagged unions: `{ "kind": "<name>", ...params }`. Adding a distribution later does not break the schema.

| Used for | Kind | Params |
|---|---|---|
| Latency (`feed_latency`, `order_latency`) | `lognormal` | `median_ns`, `sigma` |
| | `uniform` | `min_ns`, `max_ns` |
| | `constant` | `value_ns` |
| Size (`size_dist`) | `lognormal` | `mu`, `sigma` |
| | `uniform` | `min`, `max` |
| | `constant` | `value` |
| Depth (`depth_dist`) | `geometric` | `p` |
| | `constant` | `value` |

Each population has per-type strategy parameters under `params`, plus `feed_latency` and `order_latency` controlling how stale the agent's view is and how long its orders take to arrive at the engine.

### 3. `GET /api/simulations/{id}` — poll status

Lightweight. Returns the current state of a run.

```jsonc
// queued
{ "run_id": "r_8f3a1b", "status": "queued" }

// running — progress is simulated_time_elapsed / (burn_in + horizon)
{ "run_id": "r_8f3a1b", "status": "running", "progress": 0.42 }

// done
{ "run_id": "r_8f3a1b", "status": "completed" }

// failed — the run stopped with an error; there is no result to fetch
{ "run_id": "r_8f3a1b", "status": "failed",
  "error": { "code": "simulation_failed",
             "message": "too many messages at once: use fewer agents, slower timers or a lower arrival rate" } }
```

Frontend polls every 500ms. Once `status` is `"running"`, it also begins fetching results for progressive rendering.

### 4. `GET /api/simulations/{id}/result` — fetch data

The main payload. While the simulation is running, returns whatever has been computed so far. Arrays grow as the simulation advances; summary metrics are `null` until `complete` is `true`.

#### Query parameters

| Parameter | Type | Default | Description |
|---|---|---|---|
| `from` | int | `0` | Index of the first base bucket to return. `candles` and `series` contain only buckets `from` onward; everything else (meta, summaries, engine stats) is returned in full. A `from` past the end returns empty arrays. Must be a non-negative integer, otherwise `400` with `field: "from"`. |

Polling with `from` set to the number of buckets already received returns only the new ones, so each poll stays small even for a 24 h run (864,000 buckets).

#### Response structure

**Top level:**

| Field | Type | Description |
|---|---|---|
| `run_id` | string | Server-assigned identifier |
| `seed` | int64 | Echoed from request |
| `config_hash` | string | 64-bit FNV-1a of the canonical config JSON (sorted keys), prefixed `fnv64-`; same hash + seed = identical result |
| `complete` | boolean | `false` while computing, `true` when final |
| `offset` | int | Index of the first bucket in `candles` and `series`; equals `from` |

**`meta` — simulation parameters echoed back:**

| Field | Type | Unit | Description |
|---|---|---|---|
| `horizon_ns` | int64 | ns | Measured time requested; the results cover all of it |
| `base_interval_ns` | int64 | ns | Candle width (100,000,000 = 100ms) |
| `tick_size` | int | price units | Smallest price increment |
| `price_scale` | int | | ticks / price\_scale = display price |
| `burn_in_ns` | int64 | ns | Discarded warm-up time before measurement. The agents trade in it, but candles, series, market quality, agent stats and engine stats all start after it, and P&L counts only trades made after it. `sim_wall_ms` includes it |
| `sim_wall_ms` | int64 | ms | Wall-clock time spent simulating, without the pacing waits that make short runs render progressively; `null` while incomplete |

**`candles` — columnar, base resolution (100ms), trade-price based:**

| Field | Type | Description |
|---|---|---|
| `t` | int64[] | Bucket start time, ns since sim start (after burn-in) |
| `o` | int64[] | Open price in ticks |
| `h` | int64[] | High price in ticks |
| `l` | int64[] | Low price in ticks |
| `c` | int64[] | Close price in ticks |
| `v` | int64[] | Total volume traded |
| `n` | int32[] | Number of trades |

All arrays are the same length. Index `i` describes the same time window across all of them. Empty buckets (no trades): `n = 0`, `v = 0`, `o = h = l = c` carried from previous close. Candles aggregate upward losslessly: the client produces 1s, 5s, or any multiple of 100ms candles purely locally — no re-request needed.

**`series` — same time grid as candles, sampled at each candle boundary:**

| Field | Type | Description |
|---|---|---|
| `mid` | int64[] | Mid price in ticks |
| `fundamental` | int64[] | V(t) in ticks — the hidden true value |
| `spread_ticks` | int32[] | Bid-ask spread in ticks |
| `depth_bid` | int64[] | Total resting quantity on bid side, top 5 levels |
| `depth_ask` | int64[] | Total resting quantity on ask side, top 5 levels |
| `imbalance` | float[] | (depth\_bid - depth\_ask) / (depth\_bid + depth\_ask), range -1.0 to 1.0 |

V(t) is the only data in the response that wouldn't exist in a real market. Overlaying it on the mid price chart shows the market discovering value — the unique advantage of a simulation. The frontend provides a toggle to show/hide it.

**`market_quality` — summary statistics over the full run; `null` while incomplete:**

| Field | Type | Description |
|---|---|---|
| `time_weighted_spread_ticks` | float | Spread averaged over time, not over trades |
| `effective_spread_bps` | float | What traders actually paid: `2 * |trade_price - mid| / mid` |
| `realized_spread_bps` | float | What makers earned after adverse selection: uses mid 1s after trade |
| `price_efficiency_rmse` | float | RMSE of |mid - V| in ticks |
| `realized_volatility` | float | Std dev of returns at sampling interval |
| `fill_ratio` | float | Fraction of submitted limit orders that filled |
| `median_time_to_fill_ns` | int64 | Median time from submission to fill for limit orders |

**`agents[]` — per-population results; `null` while incomplete:**

| Field | Type | Description |
|---|---|---|
| `type` | string | `"noise"` \| `"market_maker"` \| `"informed"` \| `"momentum"` |
| `count` | int | Number of agents in this population |
| `pnl_total` | float | Sum P&L across all agents of this type |
| `pnl_mean` | float | Per-agent mean |
| `pnl_std` | float | Per-agent standard deviation |
| `pnl_p5` | float | 5th percentile |
| `pnl_p95` | float | 95th percentile |
| `volume` | int64 | Total quantity traded |
| `fill_ratio` | float | For types that submit limit orders |
| `fees_paid` | float | Positive = paid; negative = rebate received |
| `markout_1s_ticks` | float | Avg mid displacement 1 second after their fills |

Markout is the key signal: negative for market makers means they were adversely selected (sold to informed flow that pushed the price against them). The gap between effective spread and realized spread *is* adverse selection, quantified.

**`engine` — performance report; command counts update during progressive rendering, latency is reported when the run completes (empty until then), throughput is `null` until complete:**

| Field | Type | Description |
|---|---|---|
| `total_commands` | int64 | orders + cancels + modifies |
| `orders` | int64 | |
| `cancels` | int64 | |
| `modifies` | int64 | |
| `trades` | int64 | Fills generated |
| `sim_wall_ms` | int64 | Wall-clock time spent simulating; `null` while incomplete |
| `throughput_ops_sec` | int64 | total\_commands / seconds spent inside the book (engine-internal, like the latencies); `null` while incomplete |
| `threading` | string | `"A"` \| `"B"` \| `"C"` \| `"D"` |
| `latency_ns` | object | Per-command-type histograms (see below) |
| `note` | string | Always: `"engine-internal command processing only; excludes agent logic and I/O"` |

Each entry in `latency_ns` (`overall`, `limit_resting`, `limit_crossing`, `cancel`, `modify`):

| Field | Type | Description |
|---|---|---|
| `p50` | int64 | 50th percentile, nanoseconds |
| `p90` | int64 | 90th percentile |
| `p99` | int64 | 99th percentile |
| `p999` | int64 | 99.9th percentile |
| `max` | int64 | Maximum observed |
| `bucket_width_ns` | int64 | Histogram bucket width |
| `buckets` | int64[] | Counts per bucket, for rendering a histogram chart |

Each command's time inside the book is measured with the TSC (`bench::TscClock`) into a `bench::LatencyHistogram`; `buckets` are 40 equal buckets reaching a bit past p99. `limit_resting` is a limit order that traded nothing, `limit_crossing` one that traded, plus IOC and market orders. A command type that never ran (no modifies yet) has all zeros and no buckets.

**`warnings[]` — non-fatal issues detected during the run:**

| Field | Type | Description |
|---|---|---|
| `code` | string | Machine-readable: `"thin_book"`, `"price_dislocation"`, etc. |
| `message` | string | Human-readable explanation |

#### Progressive rendering

While `complete` is `false`, the frontend polls the result endpoint every 1-2 seconds with `from` set to the number of buckets it already has, and appends what comes back. Candle and series arrays grow — the backend appends but never revises earlier entries, so appending is always correct. The chart extends to the right. Engine stats update cumulatively. `market_quality` and `agents` remain `null` until the run finishes.

The backend writes candles in strict time order. A candle at time `t` is finalized before the simulation advances past `t + base_interval_ns`. No global post-processing is applied to the candle array — everything is computable incrementally.

### 5. `DELETE /api/simulations/{id}` — cancel

Signals the simulation to stop, discards partial results.

```json
{ "run_id": "r_8f3a1b", "status": "cancelled" }
```

A run that has already ended is not changed: the answer is its status, as in `GET /api/simulations/{id}` (`"completed"` or `"failed"`), and a completed run keeps its result.

---

## Setup and Development

### Prerequisites

Install everything before cloning:

| Tool | Windows (`winget`) | Linux / macOS | Why |
|---|---|---|---|
| **Git** | `winget install Git.Git` | `apt install git` / `brew install git` | Version control |
| **CMake** 3.20+ | `winget install Kitware.CMake` | `apt install cmake` / `brew install cmake` | Build system |
| **C++20 compiler** | `winget install LLVM.LLVM` (includes Clang) or install [MSVC via Visual Studio](https://visualstudio.microsoft.com/) | `apt install g++` / `brew install gcc` | Compiler (GCC 12+ or Clang 15+) |
| **LLVM/Clang tools** | Included with `LLVM.LLVM` above | `apt install clang-tidy` / `brew install llvm` | `clang-tidy` (optional locally; `clang-format` is downloaded by pre-commit) |
| **Python** 3.8+ | `winget install Python.Python.3.12` | `apt install python3` / `brew install python` | Runs pre-commit hooks |
| **Node.js** 24 LTS | `winget install OpenJS.NodeJS.LTS` | `apt install nodejs npm` / `brew install node` | Web client (Vite, React) |
| **pre-commit** | `pip install pre-commit` | `pip install pre-commit` | Git hook framework |
| **GitHub CLI** (`gh`) | `winget install GitHub.cli` | `apt install gh` / `brew install gh` | Issue/PR workflow |

After installing, authenticate the GitHub CLI:

```bash
gh auth login
```

> **Windows note:** after installing via `winget`, close and reopen your terminal so the new PATH entries take effect. Verify with `cmake --version`, `node --version`, `gh --version`. If `pre-commit` is not recognized after `pip install`, the Python `Scripts` folder is not on PATH; `python -m pre_commit ...` works the same way.

### Clone and Build

```bash
git clone https://github.com/tudor-stack/Market-simulator.git
cd Market-simulator
cmake -B build
cmake --build build
```

Running `cmake -B build` automatically installs the pre-commit hooks if `pre-commit` is on your PATH. If not, install them manually:

```bash
pre-commit install
pre-commit install --hook-type commit-msg
pre-commit install --hook-type pre-push
```

### Run the Web App

```bash
cd web
npm ci          # installs exact versions from package-lock.json
npm run dev     # http://localhost:5173
```

In dev, the API is served by an in-browser mock (`web/src/mocks`), so no backend is needed. The browser console shows `[MSW] Mocking enabled.` when it is active. To use the C++ server instead, see [Run the API Server](#run-the-api-server).

| Command | What it does |
|---|---|
| `npm run dev` | Dev server with hot reload and the mock API |
| `npm test` | Runs the unit tests once (Vitest) |
| `npm run test:watch` | Re-runs the tests on every save |
| `npm run lint` | Runs ESLint |
| `npm run build` | Type-checks and builds to `web/dist` |
| `npm run preview` | Serves the production build locally |

Use `npm ci`, not `npm install`, after pulling: it installs exactly what is in the lockfile and does not modify it. Web source files must be saved as UTF-8; other encodings break the build.

### Run the API Server

The `market-simulator` binary serves the five API endpoints on `http://127.0.0.1:8080`:

```bash
cmake -B build
cmake --build build
./build/api/market-simulator              # Linux / macOS
build\api\Debug\market-simulator.exe       # Windows (Visual Studio generator)
```

Pass a port as the first argument or set `SI_PORT` to use another one. To point the web app at it, set `VITE_MOCK_API=false` in `web/.env.development` and restart `npm run dev`; the dev server proxies `/api` to port 8080.

> **Status:** `run_simulation` runs the real agents and metrics in virtual time (`gateway/src/market_simulation.cpp`). Until the engine exists the book is a simple price-time `sim::FakeBook`, so the engine latency and throughput in the result are the fake book's; the engine replaces it behind the same loop and the same measurement.

### Benchmark the Book

`flowgen` runs a simulation and records every command it sends to the book. `bench-replay` replays that tape with no agents, so the book is always measured on the same input. Build in Release, otherwise the numbers mean nothing:

```bash
cmake -B build-release -DCMAKE_BUILD_TYPE=Release
cmake --build build-release --config Release
./build-release/tools/flowgen configs/scenarios/default.json default.tape
./build-release/bench/bench-replay default.tape --speed 20 --runs 5
```

With the Visual Studio generator the binaries are in `build-release\tools\Release\` and `build-release\bench\Release\`. The config is the body of `POST /api/simulations`; a file exported from the web app works too.

The replay is open loop: each command is due at its time on the tape, `--speed` times faster than in the simulation, whether or not the book is ready for it.

| Output | Meaning |
|---|---|
| Service time | From handing the command to the book until it is done |
| Response time | From when the command was due, so it includes waiting behind earlier ones. It grows sharply as `--speed` approaches what the book can take |
| Machine | Time an idle loop loses to interrupts and other programs. When it is not close to 0%, the tail of the response times is the machine's, not the book's |
| Checksum | Of every fill. The same tape must give the same one on every replay; `bench-replay` exits with an error if it doesn't |

The file format is described in [`flow_tape.hpp`](bench/include/si/bench/flow_tape.hpp).

### Pre-commit Hooks

The following hooks run automatically on every commit:

| Hook | What it does | When |
|---|---|---|
| `trailing-whitespace` | Removes trailing whitespace | pre-commit |
| `end-of-file-fixer` | Ensures files end with a newline | pre-commit |
| `check-yaml` | Validates YAML syntax | pre-commit |
| `check-json` | Validates JSON syntax | pre-commit |
| `clang-format` | Formats C++ code to project style | pre-commit |
| `commit-msg-format` | Enforces commit message format | commit-msg |
| `branch-name-check` | Enforces branch naming convention | pre-push |

Configuration lives in `.pre-commit-config.yaml`. C++ style is defined in `.clang-format`. Static analysis checks are defined in `.clang-tidy` (used in CI, not as a local hook).

> **Important:** Some hooks (like `clang-format`, `trailing-whitespace`, `end-of-file-fixer`) automatically modify files to fix issues. When this happens, the commit is aborted with the fixes already applied. You need to stage the modified files and commit again:
> ```bash
> git add .
> git commit -m "your message here"
> ```
> The second commit will pass because the files are now correctly formatted.

### Workflow: Issues, Branches, and PRs

All work goes through tickets. No branch exists without an issue.

**1. Create an issue**

Go to Issues → New issue → pick one of the five forms:

| Form | Label | Branch prefix |
|---|---|---|
| Feature | `type:feature` | `feature/` |
| Bug | `type:bug` | `bugfix/` |
| Performance | `type:perf` | `perf/` |
| Experiment | `type:experiment` | `experiment/` |
| Chore | `type:chore` | `chore/` |

Keep the title short — it becomes part of the branch name.

**2. Branch is created automatically**

When you submit the issue, a GitHub Action reads the type label and title, and creates a branch:

```
<type>/<issue-number>_<title_lowercase_underscored>
```

For example, issue #42 "Cancel order by ID" with label `type:feature` becomes `feature/42_cancel_order_by_id`.

The branch is linked to the issue in the Development sidebar. The title is truncated to 50 characters and stripped of punctuation.

**3. Check out and work**

```bash
git fetch
git checkout <branch-name>
```

Commit messages must follow this format:

```
<branch-name>: <description>
```

For example:

```
feature/42_cancel_order_by_id: implement cancel by order ID
```

The commit-msg hook rejects messages that don't match this format.

**4. Open a PR**

```bash
git push origin <branch-name>
gh pr create --title "<branch-name>: <description>" --body "Closes #<issue-number>"
```

The `Closes #N` in the PR body links the PR to the issue and auto-closes it on merge.

**5. Merge**

Squash merge on GitHub. On merge:
- The issue closes (from `Closes #N`)
- The branch is deleted automatically
- The Project board card moves to Done

### Commit Message Format

Every commit message must match:

```
<type>/<number>_<name>: <message>
```

Examples:

```
feature/42_cancel_order_by_id: implement cancel logic
bugfix/15_segfault_on_empty_book: add null check before dequeue
chore/3_project_scaffold: add CMakeLists and stub main
```

The pre-commit hook enforces this. To bypass for infrastructure commits on `main` (rare): `git commit --no-verify`.

### Branch Naming Convention

```
<type>/<issue-number>_<short_title>
```

- `type` is one of: `feature`, `bugfix`, `perf`, `experiment`, `chore`
- `issue-number` is the GitHub issue number
- `short_title` is lowercase, underscores instead of spaces, no punctuation

A repository ruleset blocks creating branches that don't start with one of the five prefixes. Direct pushes to `main` are blocked — all changes go through PRs.

### What Happens Automatically

| Event | What happens |
|---|---|
| Issue created | Branch is auto-created and linked to the issue |
| Issue added to repo | Appears on the Project board (Backlog) |
| PR merged with `Closes #N` | Issue closes, branch deletes, board card moves to Done |
| Issue closed manually | Every branch named `<type>/<issue-number>_...` is deleted |
| Push to `main` (a merge) | CI runs again on the merged code |

---

## Layout

```
engine/       matching core — no I/O, no threads, no dependencies
feed/         binary market data encoding, sequencing, snapshots
sim/          virtual clock, event queue, latency models, agents
concurrency/  SPSC ring, cache-line utilities, thread pinning
analytics/    microstructure metrics over recorded feeds
experiments/  sweep runner, replication, common random numbers, statistics
api/          HTTP server, JSON serialization, job registry
gateway/      simulation driver: wires engine, agents, and analytics
bench/        open-loop benchmark harness and histograms
tools/        flowgen, replay, reconstruct, sweep CLIs
tests/        unit, reference implementation, differential fuzz, determinism
web/          browser client
configs/      baseline, scenarios, experiment definitions
docs/         design notes and experiment results
scripts/      hook scripts, experiment.py (runs experiments through the API)
```

---

## Scope and Honesty

**In scope:** matching engine, full order type set, binary feed, agent-based flow, threading comparison, benchmark harness, microstructure measurement, experiment runner, web interface for market design experiments.

**Out of scope:** multi-venue routing, auctions and halts, cross-asset effects, kernel bypass, anything resembling a real firm's strategies.

**What this is not:** a model of any real market. Results are statements about this model under these parameters. "In this model, pro-rata allocation increased quoted depth by X%" is defensible; "pro-rata allocation increases depth" is not.

---

## Milestones

1. Core book, naive reference implementation, differential fuzz harness — all green before any optimization.
2. Agents and the virtual-time simulator; a market that produces plausible output.
3. Open-loop benchmark harness; establish the config A baseline.
4. Optimization pass — slab, flat levels, bitset, struct layout — each change benchmarked and logged individually.
5. SPSC ring; configs B, C, D; the load sweep and comparison.
6. Feed and reconstructor.
7. Experiment runner, replications, common random numbers.
8. Gateway and web interface.
9. Baseline validation, preset experiments, writeup.

Steps 3 and 4 stay in that order. A baseline measured after optimizing is not a baseline.
