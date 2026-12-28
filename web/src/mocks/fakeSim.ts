// A fake simulation that behaves like the backend from the outside:
// it starts queued, then runs for a few seconds of wall time, and its
// candle/series arrays only ever grow. Prices are a random walk around a
// latent V(t); nothing here models a real order book.

import type {
  AgentStats,
  Candles,
  EngineStats,
  LatencyHistogram,
  MarketQuality,
  Series,
  SimConfig,
  SimResult,
  SimStatus,
} from '../api/types';
import { createRng, type Rng } from './rng';

const QUEUED_MS = 300;
const MIN_RUN_MS = 3_000;
const MAX_RUN_MS = 30_000;
const RUN_MS_PER_SIM_SECOND = 100; // 60 s horizon -> 6 s of wall time

type State = 'queued' | 'running' | 'completed' | 'cancelled';

export class FakeSimulation {
  readonly runId: string;
  readonly config: SimConfig;

  private readonly rng: Rng;
  private readonly createdAt: number;
  private readonly runMs: number;
  private readonly totalBuckets: number;
  private cancelled = false;

  private readonly candles: Candles = { t: [], o: [], h: [], l: [], c: [], v: [], n: [] };
  private readonly series: Series = {
    mid: [],
    fundamental: [],
    spread_ticks: [],
    depth_bid: [],
    depth_ask: [],
    imbalance: [],
  };
  private value: number; // V(t), in ticks, kept fractional
  private mid: number;
  private lastClose: number;
  private summary: { quality: MarketQuality; agents: AgentStats[] } | null = null;

  constructor(runId: string, config: SimConfig, now: number) {
    this.runId = runId;
    this.config = config;
    this.rng = createRng(config.seed);
    this.createdAt = now;
    this.totalBuckets = Math.floor(config.horizon_ns / config.base_interval_ns);
    const horizonSec = config.horizon_ns / 1e9;
    this.runMs = clamp(horizonSec * RUN_MS_PER_SIM_SECOND, MIN_RUN_MS, MAX_RUN_MS);
    this.value = config.instrument.initial_price;
    this.mid = this.value;
    this.lastClose = this.value;
  }

  // No effect once the run has completed
  cancel(now: number): void {
    if (this.state(now) !== 'completed') this.cancelled = true;
  }

  isCancelled(): boolean {
    return this.cancelled;
  }

  status(now: number): SimStatus {
    const state = this.state(now);
    if (state === 'running') {
      return { run_id: this.runId, status: 'running', progress: this.progress(now) };
    }
    return { run_id: this.runId, status: state };
  }

  // `from`: index of the first bucket to return in candles/series.
  result(now: number, from = 0): SimResult {
    const target = Math.floor(this.progress(now) * this.totalBuckets);
    while (this.candles.t.length < target) this.step();

    const complete = this.state(now) === 'completed';
    const wallMs = complete ? Math.round(this.runMs) : null;
    if (complete && !this.summary) {
      this.summary = { quality: this.marketQuality(), agents: this.agentStats() };
    }

    return {
      run_id: this.runId,
      seed: this.config.seed,
      config_hash: `mock-${hashString(JSON.stringify(this.config))}`,
      complete,
      offset: from,
      meta: {
        horizon_ns: this.config.horizon_ns,
        base_interval_ns: this.config.base_interval_ns,
        tick_size: this.config.instrument.tick_size,
        price_scale: 100,
        burn_in_ns: this.config.burn_in_ns,
        sim_wall_ms: wallMs,
      },
      candles: sliceColumns(this.candles, from),
      series: sliceColumns(this.series, from),
      market_quality: this.summary?.quality ?? null,
      agents: this.summary?.agents ?? null,
      engine: this.engineStats(wallMs),
      warnings: [],
    };
  }

  private state(now: number): State {
    if (this.cancelled) return 'cancelled';
    const elapsed = now - this.createdAt;
    if (elapsed < QUEUED_MS) return 'queued';
    return elapsed >= QUEUED_MS + this.runMs ? 'completed' : 'running';
  }

  private progress(now: number): number {
    return clamp((now - this.createdAt - QUEUED_MS) / this.runMs, 0, 1);
  }

  // Appends one base-interval bucket to candles and series.
  private step(): void {
    const { rng, config } = this;
    const i = this.candles.t.length;
    const dtSec = config.base_interval_ns / 1e9;
    const volTicks =
      config.instrument.initial_price * config.fundamental.volatility_per_sec * Math.sqrt(dtSec);

    // V(t): random walk, plus occasional jumps
    this.value += volTicks * rng.normal();
    if (rng.next() < config.fundamental.jump_rate_per_sec * dtSec) {
      this.value += (rng.next() < 0.5 ? -1 : 1) * config.fundamental.jump_size;
    }

    // Mid chases V with noise; trades happen around the mid
    const trades = rng.int(0, 6);
    const open = this.lastClose;
    let high = open;
    let low = open;
    let price = open;
    let volume = 0;
    for (let k = 0; k < trades; k++) {
      this.mid += 0.3 * (this.value - this.mid) + 0.8 * volTicks * rng.normal();
      price = Math.round(this.mid);
      high = Math.max(high, price);
      low = Math.min(low, price);
      volume += rng.int(1, 200);
    }
    if (trades === 0) this.mid += 0.1 * (this.value - this.mid);

    const spread = rng.int(1, 4);
    const depthBid = rng.int(200, 2_000);
    const depthAsk = rng.int(200, 2_000);

    this.candles.t.push(i * config.base_interval_ns);
    this.candles.o.push(open);
    this.candles.h.push(high);
    this.candles.l.push(low);
    this.candles.c.push(price);
    this.candles.v.push(volume);
    this.candles.n.push(trades);
    this.lastClose = price;

    this.series.mid.push(Math.round(this.mid));
    this.series.fundamental.push(Math.round(this.value));
    this.series.spread_ticks.push(spread);
    this.series.depth_bid.push(depthBid);
    this.series.depth_ask.push(depthAsk);
    this.series.imbalance.push((depthBid - depthAsk) / (depthBid + depthAsk));
  }

  private marketQuality(): MarketQuality {
    const { spread_ticks, mid, fundamental } = this.series;
    const avgSpread = mean(spread_ticks);
    const rmse = Math.sqrt(mean(mid.map((m, i) => (m - fundamental[i]) ** 2)));
    return {
      time_weighted_spread_ticks: avgSpread,
      effective_spread_bps: round2(avgSpread * 0.8),
      realized_spread_bps: round2(avgSpread * 0.3),
      price_efficiency_rmse: round2(rmse),
      realized_volatility: this.config.fundamental.volatility_per_sec,
      fill_ratio: 0.42,
      median_time_to_fill_ns: 85_000_000,
    };
  }

  private agentStats(): AgentStats[] {
    const totalVolume = this.candles.v.reduce((a, b) => a + b, 0);
    return this.config.populations.map((pop) => {
      const pnlMean = Math.round(this.rng.normal() * 500);
      return {
        type: pop.type,
        count: pop.count,
        pnl_total: pnlMean * pop.count,
        pnl_mean: pnlMean,
        pnl_std: 250,
        pnl_p5: pnlMean - 400,
        pnl_p95: pnlMean + 400,
        volume: Math.round(totalVolume / this.config.populations.length),
        fill_ratio: 0.4,
        fees_paid: pop.type === 'market_maker' ? -120 : 80,
        markout_1s_ticks: pop.type === 'market_maker' ? -0.4 : 0.2,
      };
    });
  }

  private engineStats(wallMs: number | null): EngineStats {
    const trades = this.candles.n.reduce((a, b) => a + b, 0);
    const orders = trades * 3;
    const cancels = trades * 2;
    const modifies = trades;
    const total = orders + cancels + modifies;
    return {
      total_commands: total,
      orders,
      cancels,
      modifies,
      trades,
      sim_wall_ms: wallMs,
      throughput_ops_sec: wallMs ? Math.round(total / (wallMs / 1000)) : null,
      threading: this.config.engine.threading,
      latency_ns: {
        overall: fakeHistogram(60),
        limit_resting: fakeHistogram(45),
        limit_crossing: fakeHistogram(110),
        cancel: fakeHistogram(30),
        modify: fakeHistogram(40),
      },
      note: 'engine-internal command processing only; excludes agent logic and I/O',
    };
  }
}

// Slices every array column of a columnar object from `from` onward.
function sliceColumns<T extends Record<keyof T, number[]>>(columns: T, from: number): T {
  const out = {} as T;
  for (const key of Object.keys(columns) as (keyof T)[]) {
    out[key] = columns[key].slice(from) as T[keyof T];
  }
  return out;
}

function fakeHistogram(p50: number): LatencyHistogram {
  const width = 10;
  const buckets = Array.from({ length: 40 }, (_, i) => {
    const x = (i * width - p50) / (p50 * 0.5);
    return Math.round(10_000 * Math.exp(-0.5 * x * x));
  });
  return {
    p50,
    p90: Math.round(p50 * 1.6),
    p99: Math.round(p50 * 3),
    p999: Math.round(p50 * 6),
    max: Math.round(p50 * 40),
    bucket_width_ns: width,
    buckets,
  };
}

function clamp(x: number, lo: number, hi: number): number {
  return Math.min(hi, Math.max(lo, x));
}

function mean(xs: number[]): number {
  return xs.length === 0 ? 0 : xs.reduce((a, b) => a + b, 0) / xs.length;
}

function round2(x: number): number {
  return Math.round(x * 100) / 100;
}

function hashString(s: string): string {
  // FNV-1a, enough to tell configs apart in the mock
  let h = 0x811c9dc5;
  for (let i = 0; i < s.length; i++) {
    h ^= s.charCodeAt(i);
    h = Math.imul(h, 0x01000193);
  }
  return (h >>> 0).toString(16).padStart(8, '0');
}
