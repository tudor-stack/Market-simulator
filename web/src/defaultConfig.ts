import type { SimConfig } from './api/types';

// The example request body from the README. Used until the config form exists.
export const defaultConfig: SimConfig = {
  seed: 42,
  horizon_ns: 60e9,
  burn_in_ns: 0,
  base_interval_ns: 100e6,
  instrument: { tick_size: 1, initial_price: 10_000, lot_size: 1, price_band_ticks: 5_000 },
  fundamental: {
    volatility_per_sec: 0.0005,
    volatility_variation: 0.5,
    volatility_memory_sec: 60,
    jump_rate_per_sec: 0,
    jump_size: 0,
  },
  rules: {
    allocation: 'price_time',
    maker_fee_bps: -0.2,
    taker_fee_bps: 0.5,
    post_only_enabled: true,
    market_order_protection_ticks: 50,
    self_trade_prevention: 'cancel_oldest',
  },
  populations: [
    {
      type: 'noise',
      count: 200,
      params: {
        arrival_rate_per_sec: 5,
        market_order_prob: 0.3,
        size_dist: { kind: 'lognormal', mu: 4, sigma: 1 },
        depth_dist: { kind: 'geometric', p: 0.4 },
      },
      feed_latency: { kind: 'lognormal', median_ns: 500_000, sigma: 0.8 },
      order_latency: { kind: 'lognormal', median_ns: 300_000, sigma: 0.8 },
    },
    {
      type: 'market_maker',
      count: 5,
      params: {
        half_spread_ticks: 2,
        quote_size: 100,
        refresh_ms: 50,
        inventory_limit: 1_000,
        skew_factor: 0.002,
        fee_passthrough: 0,
      },
      feed_latency: { kind: 'lognormal', median_ns: 20_000, sigma: 0.5 },
      order_latency: { kind: 'lognormal', median_ns: 15_000, sigma: 0.5 },
    },
    {
      type: 'informed',
      count: 10,
      params: { signal_noise: 2.5, signal_delay_ms: 100, threshold_ticks: 3, aggression: 0.5, inventory_limit: 0 },
      feed_latency: { kind: 'lognormal', median_ns: 50_000, sigma: 0.6 },
      order_latency: { kind: 'lognormal', median_ns: 30_000, sigma: 0.6 },
    },
    {
      type: 'momentum',
      count: 15,
      params: {
        lookback_ms: 500,
        aggression: 0.3,
        size_dist: { kind: 'lognormal', mu: 3, sigma: 0.8 },
      },
      feed_latency: { kind: 'lognormal', median_ns: 200_000, sigma: 0.7 },
      order_latency: { kind: 'lognormal', median_ns: 150_000, sigma: 0.7 },
    },
  ],
  engine: { threading: 'A' },
};
