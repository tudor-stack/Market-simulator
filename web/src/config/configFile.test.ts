import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import { configFromJson, configToJson, listPaths } from './configFile';
import { applyPreset, PRESETS } from './presets';
import { setPath, validateConfig } from './schema';

function load(data: unknown) {
  const result = configFromJson(schema, JSON.stringify(data));
  if (!result.ok) throw new Error(result.error);
  return result;
}
const error = (text: string) => {
  const result = configFromJson(schema, text);
  return result.ok ? null : result.error;
};

// The default config without the field at `keys`
function without(...keys: (string | number)[]): SimConfig {
  const copy = structuredClone(defaultConfig);
  const parent = keys.slice(0, -1).reduce<unknown>((o, k) => (o as Record<string, unknown>)[k], copy);
  delete (parent as Record<string, unknown>)[keys.at(-1)!];
  return copy;
}

describe('export then import', () => {
  it.each(PRESETS.map((p) => [p.id, applyPreset(schema, p, defaultConfig)] as const))('gives %s back', (_, config) => {
    expect(configFromJson(schema, configToJson(config))).toEqual({ ok: true, config, missing: [], unknown: [] });
  });

  it('keeps other distribution kinds and repeated populations', () => {
    let config = setPath(defaultConfig, 'populations[0].feed_latency', { kind: 'constant', value_ns: 5 });
    config = { ...config, populations: [...config.populations, config.populations[1]] };
    expect(load(config).config).toEqual(config);
  });
});

describe('files that cannot be used', () => {
  it('says what is wrong', () => {
    expect(error('{')).toBe('The file is not valid JSON');
    expect(error('[]')).toBe('The file does not contain a config');
    expect(error('null')).toBe('The file does not contain a config');
    expect(error('{}')).toMatch(/^populations: /);
    expect(error('{"populations": [{"type": "whale"}]}')).toMatch(/^populations\[0\]\.type: must be one of noise/);
    expect(error('{"populations": [null]}')).toMatch(/^populations\[0\]\.type/);
  });
});

describe('files with problems', () => {
  it('keeps invalid values so their fields show the error', () => {
    let bad = setPath(defaultConfig, 'rules.taker_fee_bps', 50);
    bad = setPath(bad, 'seed', 'abc');
    bad = setPath(bad, 'populations[1].params.quote_size', 0);
    bad = setPath(bad, 'populations[0].order_latency', { kind: 'gamma' });
    bad = setPath(bad, 'base_interval_ns', 150e6);
    expect(Object.keys(validateConfig(schema, load(bad).config)).sort()).toEqual([
      'base_interval_ns',
      'populations[0].order_latency.kind',
      'populations[1].params.quote_size',
      'rules.taker_fee_bps',
      'seed',
    ]);
  });

  it('fills missing fields with their default and lists them', () => {
    const fee = load(without('rules', 'maker_fee_bps'));
    expect(fee.missing).toEqual(['rules.maker_fee_bps']);
    expect(fee.config).toEqual(defaultConfig);

    const latency = load(without('populations', 0, 'feed_latency'));
    expect(latency.missing).toEqual(['populations[0].feed_latency']);
    expect(latency.config).toEqual(defaultConfig);

    // Only the type is given: everything else is the default population
    const bare = load({ ...defaultConfig, populations: [{ type: 'informed' }] });
    expect(bare.config.populations).toEqual([defaultConfig.populations[2]]);
  });

  it('lists fields that are not parameters', () => {
    const extra = { ...defaultConfig, rules: { ...defaultConfig.rules, taker_fee: 1 }, note: 'x' };
    const result = load(extra);
    expect(result.unknown).toEqual(['rules.taker_fee', 'note']);
    expect(result.config).toEqual(defaultConfig);
  });
});

describe('listPaths', () => {
  it('shortens long lists', () => {
    expect(listPaths(['a', 'b'])).toBe('a, b');
    expect(listPaths(['a', 'b', 'c', 'd', 'e'])).toBe('a, b, c and 2 more');
  });

  it('keeps the volatility constant in a file from before it could vary', () => {
    const old = JSON.parse(configToJson(defaultConfig));
    delete old.fundamental.volatility_variation;
    delete old.fundamental.volatility_memory_sec;
    const result = configFromJson(schema, JSON.stringify(old));
    if (!result.ok) throw new Error(result.error);
    expect(result.config.fundamental.volatility_variation).toBe(0);
    expect(result.missing).toEqual(['fundamental.volatility_memory_sec']);
  });
});
