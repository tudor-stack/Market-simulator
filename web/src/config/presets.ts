// Named scenarios to start from. Each one is the default market with a few
// fields changed, so it only uses fields that exist in api/schema.json.

import type { AgentType, ApiSchema, SimConfig } from '../api/types';
import { configFromSchema, setPath } from './schema';

export interface Preset {
  id: string;
  label: string;
  description: string;
  // Dotted path -> value. Inside a population the path starts with its type:
  // "informed.params.signal_delay_ms".
  set?: Record<string, number | string | boolean>;
  remove?: AgentType[];
}

export const PRESETS: Preset[] = [
  {
    id: 'default',
    label: 'Default market',
    description: 'All four agent types with their default parameters.',
  },
  {
    id: 'no_market_makers',
    label: 'No market makers',
    description: 'Liquidity comes only from resting orders, so the spread is wider.',
    remove: ['market_maker'],
  },
  {
    id: 'slow_informed',
    label: 'Slow informed traders',
    description: 'They see V(t) 2 s late, so the price follows it less closely.',
    set: { 'informed.params.signal_delay_ms': 2_000 },
  },
  {
    id: 'volatile',
    label: 'Volatile, with jumps',
    description: 'V(t) moves five times as much and jumps 25 ticks about every 5 s.',
    set: {
      'fundamental.volatility_per_sec': 0.001,
      'fundamental.jump_rate_per_sec': 0.2,
      'fundamental.jump_size': 25,
    },
  },
  {
    id: 'thin_book',
    label: 'Thin book',
    description: '20 noise traders instead of 200: fewer trades, little depth and a wider spread.',
    set: { 'noise.count': 20 },
  },
];

// Seed, duration, burn-in and base candle describe the run, not the market: a preset
// keeps the current ones, so two scenarios can be compared like for like.
export function applyPreset(schema: ApiSchema, preset: Preset, current: SimConfig): SimConfig {
  let config = configFromSchema(schema);
  for (const [path, value] of Object.entries(preset.set ?? {})) {
    const [head, ...rest] = path.split('.');
    const index = config.populations.findIndex((p) => p.type === head);
    config = setPath(config, index === -1 ? path : `populations[${index}].${rest.join('.')}`, value);
  }
  const { seed, horizon_ns, burn_in_ns, base_interval_ns } = current;
  const populations = config.populations.filter((p) => !preset.remove?.includes(p.type));
  return { ...config, seed, horizon_ns, burn_in_ns, base_interval_ns, populations };
}

// The preset the form currently shows, if it still matches one exactly
export function matchPreset(schema: ApiSchema, config: SimConfig): Preset | undefined {
  return PRESETS.find((preset) => sameValue(applyPreset(schema, preset, config), config));
}

function sameValue(a: unknown, b: unknown): boolean {
  if (Object.is(a, b)) return true;
  if (typeof a !== 'object' || typeof b !== 'object' || a === null || b === null) return false;
  const keys = Object.keys(a);
  return (
    keys.length === Object.keys(b).length &&
    keys.every((k) => sameValue((a as Record<string, unknown>)[k], (b as Record<string, unknown>)[k]))
  );
}
