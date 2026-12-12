import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { defaultConfig } from '../defaultConfig';
import { checkRange, countPath, toRunConfig, validateConfig } from './validate';

const withCounts = (counts: number[]): SimConfig => ({
  ...defaultConfig,
  populations: defaultConfig.populations.map((p, i) => ({ ...p, count: counts[i] })),
});

describe('checkRange', () => {
  const range = { min: 0, max: 10, integer: true };

  it('accepts values inside the range', () => {
    expect(checkRange(0, range)).toBeNull();
    expect(checkRange(10, range)).toBeNull();
  });

  it('rejects empty or unparseable input', () => {
    expect(checkRange(NaN, range)).toBe('enter a number');
  });

  it('rejects fractions for integer fields', () => {
    expect(checkRange(1.5, range)).toBe('must be a whole number');
  });

  it('rejects values outside the range', () => {
    expect(checkRange(11, range)).toBe('must be between 0 and 10');
    expect(checkRange(-1, range)).toBe('must be between 0 and 10');
  });
});

describe('validateConfig', () => {
  it('accepts the default config', () => {
    expect(validateConfig(defaultConfig)).toEqual({});
  });

  it('reports errors under the API field path', () => {
    const errors = validateConfig({
      ...defaultConfig,
      seed: NaN,
      fundamental: { ...defaultConfig.fundamental, volatility_per_sec: 0.5 },
      rules: { ...defaultConfig.rules, taker_fee_bps: 20 },
    });
    expect(Object.keys(errors).sort()).toEqual([
      'fundamental.volatility_per_sec',
      'rules.taker_fee_bps',
      'seed',
    ]);
  });

  it('checks each population count', () => {
    const errors = validateConfig(withCounts([200, 2.5, 10, -1]));
    expect(errors[countPath('market_maker')]).toBe('must be a whole number');
    expect(errors[countPath('momentum')]).toMatch(/between/);
  });

  it('requires at least one agent', () => {
    expect(validateConfig(withCounts([0, 0, 0, 0])).populations).toBe('add at least one agent');
  });
});

describe('toRunConfig', () => {
  it('leaves out populations with no agents', () => {
    const run = toRunConfig(withCounts([200, 0, 10, 0]));
    expect(run.populations.map((p) => p.type)).toEqual(['noise', 'informed']);
  });

  it('keeps everything else unchanged', () => {
    expect(toRunConfig(defaultConfig)).toEqual(defaultConfig);
  });
});
