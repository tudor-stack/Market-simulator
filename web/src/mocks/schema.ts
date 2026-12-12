import type { ApiSchema, ParamSpec } from '../api/types';

const latencyKinds = ['lognormal', 'uniform', 'constant'];

const params: ParamSpec[] = [
  { path: 'seed', type: 'int', default: 42, min: 0 },
  { path: 'horizon_ns', type: 'int', default: 60e9, min: 60e9, max: 86_400e9, unit: 'ns' },
  { path: 'base_interval_ns', type: 'int', default: 100e6, min: 100e6, unit: 'ns' },

  { path: 'instrument.tick_size', type: 'int', default: 1, min: 1 },
  { path: 'instrument.initial_price', type: 'int', default: 10_000, min: 1, unit: 'ticks' },
  { path: 'instrument.lot_size', type: 'int', default: 1, min: 1 },
  { path: 'instrument.price_band_ticks', type: 'int', default: 5_000, min: 100, unit: 'ticks' },

  { path: 'fundamental.volatility_per_sec', type: 'float', default: 0.0002, min: 0, max: 0.01 },
  { path: 'fundamental.jump_rate_per_sec', type: 'float', default: 0, min: 0, max: 10 },
  { path: 'fundamental.jump_size', type: 'float', default: 0, min: 0, unit: 'ticks' },

  {
    path: 'rules.allocation',
    type: 'enum',
    default: 'price_time',
    values: ['price_time', 'pro_rata'],
  },
  { path: 'rules.maker_fee_bps', type: 'float', default: -0.2, min: -10, max: 10, unit: 'bps' },
  { path: 'rules.taker_fee_bps', type: 'float', default: 0.5, min: -10, max: 10, unit: 'bps' },
  { path: 'rules.post_only_enabled', type: 'bool', default: true },
  {
    path: 'rules.market_order_protection_ticks',
    type: 'int',
    default: 50,
    min: 0,
    unit: 'ticks',
  },
  {
    path: 'rules.self_trade_prevention',
    type: 'enum',
    default: 'cancel_oldest',
    values: ['none', 'cancel_oldest', 'cancel_newest', 'cancel_both'],
  },

  { path: 'populations[].count', type: 'int', default: 10, min: 0, max: 100_000 },
  { path: 'populations[].feed_latency', type: 'distribution', default: null, values: latencyKinds },
  { path: 'populations[].order_latency', type: 'distribution', default: null, values: latencyKinds },

  { path: 'engine.threading', type: 'enum', default: 'A', values: ['A', 'B', 'C', 'D'] },
];

export const mockSchema: ApiSchema = { params };
