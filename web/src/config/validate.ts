import type { AgentType, SimConfig } from '../api/types';

// Field path (as used by the API, e.g. "rules.taker_fee_bps") -> message.
export type ConfigErrors = Record<string, string>;

const MAX_COUNT = 100_000;

interface Range {
  min: number;
  max: number;
  integer?: boolean;
}

// Client-side checks for the fields the form edits. Ranges match the
// parameter schema; the backend validates everything again.
export const RANGES = {
  seed: { min: 0, max: Number.MAX_SAFE_INTEGER, integer: true },
  initialPrice: { min: 100, max: 1_000_000, integer: true },
  volatility: { min: 0, max: 0.01 },
  jumpRate: { min: 0, max: 10 },
  jumpSize: { min: 0, max: 1_000 },
  fee: { min: -10, max: 10 },
  count: { min: 0, max: MAX_COUNT, integer: true },
} satisfies Record<string, Range>;

export function checkRange(value: number, range: Range): string | null {
  if (!Number.isFinite(value)) return 'enter a number';
  if (range.integer && !Number.isInteger(value)) return 'must be a whole number';
  if (value < range.min || value > range.max) return `must be between ${range.min} and ${range.max}`;
  return null;
}

export function validateConfig(config: SimConfig): ConfigErrors {
  const errors: ConfigErrors = {};
  const check = (path: string, value: number, range: Range) => {
    const message = checkRange(value, range);
    if (message) errors[path] = message;
  };

  check('seed', config.seed, RANGES.seed);
  check('instrument.initial_price', config.instrument.initial_price, RANGES.initialPrice);
  check('fundamental.volatility_per_sec', config.fundamental.volatility_per_sec, RANGES.volatility);
  check('fundamental.jump_rate_per_sec', config.fundamental.jump_rate_per_sec, RANGES.jumpRate);
  check('fundamental.jump_size', config.fundamental.jump_size, RANGES.jumpSize);
  check('rules.maker_fee_bps', config.rules.maker_fee_bps, RANGES.fee);
  check('rules.taker_fee_bps', config.rules.taker_fee_bps, RANGES.fee);

  config.populations.forEach((p) => check(countPath(p.type), p.count, RANGES.count));
  if (config.populations.every((p) => p.count === 0)) {
    errors.populations = 'add at least one agent';
  }
  return errors;
}

export function countPath(type: AgentType): string {
  return `populations.${type}.count`;
}

// What gets submitted: populations with zero agents are left out.
export function toRunConfig(config: SimConfig): SimConfig {
  return { ...config, populations: config.populations.filter((p) => p.count > 0) };
}
