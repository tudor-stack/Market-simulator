import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import {
  configFromSchema,
  defaultDistribution,
  defaultPopulation,
  getPath,
  setPath,
  toRunConfig,
  validateConfig,
} from './schema';

const withCounts = (counts: number[]): SimConfig => ({
  ...defaultConfig,
  populations: defaultConfig.populations.map((p, i) => ({ ...p, count: counts[i] })),
});

describe('getPath / setPath', () => {
  it('reads and writes nested fields and array items', () => {
    expect(getPath(defaultConfig, 'rules.taker_fee_bps')).toBe(0.5);
    expect(getPath(defaultConfig, 'populations[1].params.quote_size')).toBe(100);
    expect(getPath(defaultConfig, 'populations[9].count')).toBeUndefined();

    const next = setPath(defaultConfig, 'populations[1].params.quote_size', 7);
    expect(getPath(next, 'populations[1].params.quote_size')).toBe(7);
    expect(Array.isArray(next.populations)).toBe(true);
  });

  it('leaves the original untouched and shares unchanged branches', () => {
    const next = setPath(defaultConfig, 'rules.taker_fee_bps', 1);
    expect(defaultConfig.rules.taker_fee_bps).toBe(0.5);
    expect(next.populations).toBe(defaultConfig.populations);
    expect(next.instrument).toBe(defaultConfig.instrument);
  });
});

describe('configFromSchema', () => {
  it('equals the README example config', () => {
    expect(configFromSchema(schema)).toEqual(defaultConfig);
  });

  it('builds new populations and distributions from their defaults', () => {
    expect(defaultPopulation(schema, 'informed')).toEqual(defaultConfig.populations[2]);
    expect(defaultDistribution(schema, 'latency', 'uniform')).toEqual({
      kind: 'uniform',
      min_ns: expect.any(Number),
      max_ns: expect.any(Number),
    });
  });
});

describe('validateConfig', () => {
  it('accepts the default config', () => {
    expect(validateConfig(schema, defaultConfig)).toEqual({});
  });

  it('reports errors under the API field path', () => {
    let config = setPath(defaultConfig, 'seed', NaN);
    config = setPath(config, 'fundamental.volatility_per_sec', 0.5);
    config = setPath(config, 'rules.taker_fee_bps', 20);
    config = setPath(config, 'populations[1].params.quote_size', 0);
    config = setPath(config, 'populations[0].feed_latency.median_ns', 0);
    expect(Object.keys(validateConfig(schema, config)).sort()).toEqual([
      'fundamental.volatility_per_sec',
      'populations[0].feed_latency.median_ns',
      'populations[1].params.quote_size',
      'rules.taker_fee_bps',
      'seed',
    ]);
  });

  it('checks counts, enums and distribution kinds', () => {
    let config = withCounts([200, 2.5, 10, -1]);
    config = setPath(config, 'engine.threading', 'Z');
    config = setPath(config, 'populations[2].order_latency', { kind: 'gamma' });
    const errors = validateConfig(schema, config);
    expect(errors['populations[1].count']).toBe('must be a whole number');
    expect(errors['populations[3].count']).toMatch(/between/);
    expect(errors['engine.threading']).toBe('pick one of the options');
    expect(errors['populations[2].order_latency.kind']).toBe('pick one of the options');
  });

  it('checks a uniform max against its min', () => {
    const config = setPath(defaultConfig, 'populations[0].feed_latency', {
      kind: 'uniform',
      min_ns: 500,
      max_ns: 100,
    });
    expect(validateConfig(schema, config)['populations[0].feed_latency.max_ns']).toMatch(/^must be between 500 and /);
  });

  it('keeps the base candle within the duration', () => {
    const config = { ...defaultConfig, base_interval_ns: 1e9, horizon_ns: 60e9 };
    expect(validateConfig(schema, config)).toEqual({});
    expect(validateConfig(schema, { ...config, base_interval_ns: 120e9 }).base_interval_ns).toBeDefined();
  });

  it('keeps the burn-in within half the duration', () => {
    expect(validateConfig(schema, { ...defaultConfig, burn_in_ns: 30e9 })).toEqual({});
    expect(validateConfig(schema, { ...defaultConfig, burn_in_ns: 31e9 })).toEqual({
      burn_in_ns: 'must be at most half the duration',
    });
  });

  it('requires at least one agent', () => {
    expect(validateConfig(schema, withCounts([0, 0, 0, 0])).populations).toBe('add at least one agent');
  });
});

describe('toRunConfig', () => {
  it('drops empty populations', () => {
    const run = toRunConfig(withCounts([200, 0, 10, 0]));
    expect(run.populations.map((p) => p.type)).toEqual(['noise', 'informed']);
  });
});
