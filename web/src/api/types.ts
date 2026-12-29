// Types for the backend API, mirroring the contract in README.md.
// Units: times are nanoseconds (`_ns`), prices are integer ticks.
// int64 values arrive as JSON numbers; the largest ones (1 day in ns,
// about 8.64e13) stay well below Number.MAX_SAFE_INTEGER.

// ---------------------------------------------------------------------------
// Distributions: tagged unions keyed by `kind`
// ---------------------------------------------------------------------------

export type LatencyDistribution =
  | { kind: 'lognormal'; median_ns: number; sigma: number }
  | { kind: 'uniform'; min_ns: number; max_ns: number }
  | { kind: 'constant'; value_ns: number };

export type SizeDistribution =
  | { kind: 'lognormal'; mu: number; sigma: number }
  | { kind: 'uniform'; min: number; max: number }
  | { kind: 'constant'; value: number };

export type DepthDistribution =
  | { kind: 'geometric'; p: number }
  | { kind: 'constant'; value: number };

// ---------------------------------------------------------------------------
// Simulation config (POST /api/simulations)
// ---------------------------------------------------------------------------

export interface InstrumentConfig {
  tick_size: number;
  initial_price: number; // ticks
  lot_size: number;
  price_band_ticks: number;
}

export interface FundamentalConfig {
  volatility_per_sec: number;
  volatility_variation: number; // std of log volatility over time, 0 = constant
  volatility_memory_sec: number;
  jump_rate_per_sec: number;
  jump_size: number;
}

export type Allocation = 'price_time' | 'pro_rata';

export type SelfTradePrevention =
  | 'none'
  | 'cancel_oldest'
  | 'cancel_newest'
  | 'cancel_both';

export interface RulesConfig {
  allocation: Allocation;
  maker_fee_bps: number; // negative = rebate
  taker_fee_bps: number;
  post_only_enabled: boolean;
  market_order_protection_ticks: number;
  self_trade_prevention: SelfTradePrevention;
}

export interface NoiseParams {
  arrival_rate_per_sec: number;
  market_order_prob: number;
  size_dist: SizeDistribution;
  depth_dist: DepthDistribution;
}

export interface MarketMakerParams {
  half_spread_ticks: number;
  quote_size: number;
  refresh_ms: number;
  inventory_limit: number;
  skew_factor: number;
  fee_passthrough: number; // 0..1, share of the maker fee that moves the quotes
}

export interface InformedParams {
  signal_noise: number;
  signal_delay_ms: number;
  threshold_ticks: number;
  aggression: number;
  inventory_limit: number; // lots, 0 = no limit
}

export interface MomentumParams {
  lookback_ms: number;
  aggression: number;
  size_dist: SizeDistribution;
}

interface PopulationBase {
  count: number;
  feed_latency: LatencyDistribution;
  order_latency: LatencyDistribution;
}

export type Population =
  | (PopulationBase & { type: 'noise'; params: NoiseParams })
  | (PopulationBase & { type: 'market_maker'; params: MarketMakerParams })
  | (PopulationBase & { type: 'informed'; params: InformedParams })
  | (PopulationBase & { type: 'momentum'; params: MomentumParams });

export type AgentType = Population['type'];

export type Threading = 'A' | 'B' | 'C' | 'D';

export interface SimConfig {
  seed: number;
  horizon_ns: number; // min 1 minute, max 24 hours
  burn_in_ns: number; // before the horizon, max half of it
  base_interval_ns: number; // 100ms = smallest candle
  instrument: InstrumentConfig;
  fundamental: FundamentalConfig;
  rules: RulesConfig;
  populations: Population[];
  engine: { threading: Threading };
}

export interface SubmitResponse {
  run_id: string;
}

// ---------------------------------------------------------------------------
// Errors
// ---------------------------------------------------------------------------

export interface ApiErrorBody {
  code: string;
  message: string;
  field?: string; // set for validation errors (400)
}

// ---------------------------------------------------------------------------
// Run status (GET /api/simulations/{id})
// ---------------------------------------------------------------------------

export type SimStatus =
  | { run_id: string; status: 'queued' }
  | { run_id: string; status: 'running'; progress: number } // 0..1
  | { run_id: string; status: 'completed' }
  | { run_id: string; status: 'failed'; error: ApiErrorBody }
  | { run_id: string; status: 'cancelled' };

export type RunState = SimStatus['status'];

// ---------------------------------------------------------------------------
// Result (GET /api/simulations/{id}/result)
// ---------------------------------------------------------------------------

export interface ResultMeta {
  horizon_ns: number;
  base_interval_ns: number;
  tick_size: number;
  price_scale: number; // ticks / price_scale = display price
  burn_in_ns: number;
  sim_wall_ms: number | null;
}

// Columnar: index i describes the same time bucket in every array.
export interface Candles {
  t: number[]; // bucket start, ns since sim start (after burn-in)
  o: number[];
  h: number[];
  l: number[];
  c: number[];
  v: number[];
  n: number[];
}

// Same time grid as candles, sampled at each candle boundary.
export interface Series {
  mid: number[];
  fundamental: number[]; // V(t)
  spread_ticks: number[];
  depth_bid: number[]; // top 5 levels
  depth_ask: number[];
  imbalance: number[]; // -1..1
}

export interface MarketQuality {
  time_weighted_spread_ticks: number;
  effective_spread_bps: number;
  realized_spread_bps: number;
  price_efficiency_rmse: number;
  realized_volatility: number;
  fill_ratio: number;
  median_time_to_fill_ns: number;
}

export interface AgentStats {
  type: AgentType;
  count: number;
  pnl_total: number;
  pnl_mean: number;
  pnl_std: number;
  pnl_p5: number;
  pnl_p95: number;
  volume: number;
  fill_ratio: number;
  fees_paid: number; // negative = rebate received
  markout_1s_ticks: number;
}

export interface LatencyHistogram {
  p50: number;
  p90: number;
  p99: number;
  p999: number;
  max: number;
  bucket_width_ns: number;
  buckets: number[];
}

export interface EngineLatency {
  overall: LatencyHistogram;
  limit_resting: LatencyHistogram;
  limit_crossing: LatencyHistogram;
  cancel: LatencyHistogram;
  modify: LatencyHistogram;
}

export interface EngineStats {
  total_commands: number;
  orders: number;
  cancels: number;
  modifies: number;
  trades: number;
  sim_wall_ms: number | null;
  throughput_ops_sec: number | null;
  threading: Threading;
  latency_ns: EngineLatency;
  note: string;
}

export interface Warning {
  code: string;
  message: string;
}

// While `complete` is false, candles/series grow between polls and the
// summary fields are null. With `?from=`, candles/series hold only the
// buckets from `offset` onward.
export interface SimResult {
  run_id: string;
  seed: number;
  config_hash: string;
  complete: boolean;
  offset: number; // index of the first bucket in candles/series
  meta: ResultMeta;
  candles: Candles;
  series: Series;
  market_quality: MarketQuality | null;
  agents: AgentStats[] | null;
  engine: EngineStats;
  warnings: Warning[];
}

export interface CancelResponse {
  run_id: string;
  // A run that had already ended keeps its status
  status: 'cancelled' | 'completed' | 'failed';
}

// ---------------------------------------------------------------------------
// Parameter schema (GET /api/schema), served from api/schema.json
// ---------------------------------------------------------------------------

export type ParamType = 'int' | 'float' | 'bool' | 'enum' | 'distribution';

export type DistributionFamily = 'latency' | 'size' | 'depth';

export interface Choice {
  label: string;
  value: number | string;
}

export interface ParamSpec {
  path: string; // dotted path, relative to the config / population / distribution
  label: string;
  type: ParamType;
  default: number | boolean | string | null;
  group?: string; // top-level params: which form section
  min?: number;
  max?: number;
  min_from?: string; // sibling field whose value is the minimum (uniform max >= min)
  unit?: string;
  choices?: Choice[]; // enums, or preset values for numbers
  family?: DistributionFamily; // for type "distribution"
  description?: string;
}

export interface DistributionKindSpec {
  kind: string;
  label: string;
  params: ParamSpec[];
}

export interface AgentSpec {
  type: AgentType;
  label: string;
  description?: string;
  params: ParamSpec[]; // relative to population.params
  default: Population;
}

export interface ApiSchema {
  groups: { id: string; label: string }[];
  params: ParamSpec[]; // top-level config fields
  distributions: Record<DistributionFamily, DistributionKindSpec[]>;
  population: ParamSpec[]; // fields every population has (count, latencies)
  agents: AgentSpec[];
}
