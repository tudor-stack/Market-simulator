import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { setPath } from '../config/schema';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import { describeChange, diffConfigs, summarizeChanges } from './diffConfig';

const ARROW = '\u2192';
const MICRO = '\u00b5';

const change = (path: string, value: unknown): SimConfig => setPath(defaultConfig, path, value);
const lines = (a: SimConfig, b: SimConfig) => diffConfigs(schema, a, b).map(describeChange);

describe('diffConfigs', () => {
  it('finds nothing between equal configs', () => {
    expect(diffConfigs(schema, defaultConfig, structuredClone(defaultConfig))).toEqual([]);
  });

  it('lists every changed field with its path, label and values', () => {
    let next = change('rules.taker_fee_bps', 2);
    next = setPath(next, 'populations[1].params.quote_size', 50);
    expect(diffConfigs(schema, defaultConfig, next)).toEqual([
      { path: 'rules.taker_fee_bps', label: 'Taker fee', from: '0.5 bps', to: '2 bps' },
      {
        path: 'populations[market_maker].params.quote_size',
        label: 'Market makers: Quote size',
        from: '100 lots',
        to: '50 lots',
      },
    ]);
  });

  it('shows choices, switches and durations in words', () => {
    expect(lines(defaultConfig, change('horizon_ns', 300e9))).toEqual([`Duration 1 min ${ARROW} 5 min`]);
    expect(lines(defaultConfig, change('rules.allocation', 'pro_rata'))).toEqual([
      `Allocation Price-time (FIFO) ${ARROW} Pro-rata`,
    ]);
    expect(lines(defaultConfig, change('rules.post_only_enabled', false))).toEqual([
      `Post-only orders on ${ARROW} off`,
    ]);
    expect(lines(defaultConfig, change('populations[0].feed_latency.median_ns', 2_000_000))).toEqual([
      `Noise traders: Feed latency, Median 500.0 ${MICRO}s ${ARROW} 2.0 ms`,
    ]);
  });

  it('reports a new distribution kind as one change', () => {
    const next = change('populations[0].order_latency', { kind: 'constant', value_ns: 1_000 });
    const [only, ...rest] = diffConfigs(schema, defaultConfig, next);
    expect(rest).toEqual([]);
    expect(only.path).toBe('populations[noise].order_latency');
    expect(only.from).toContain('Lognormal');
    expect(only.to).toBe(`Constant (value 1.0 ${MICRO}s)`);
  });

  it('does not mix up populations when one is removed', () => {
    const [noise, ...others] = defaultConfig.populations;
    const without = { ...defaultConfig, populations: others };
    expect(lines(defaultConfig, without)).toEqual(['Noise traders removed']);
    expect(lines(without, defaultConfig)).toEqual([`Noise traders added (${noise.count} agents)`]);
  });

  it('tells two populations of the same type apart', () => {
    const maker = defaultConfig.populations[1];
    const twice = { ...defaultConfig, populations: [...defaultConfig.populations, maker] };
    expect(lines(defaultConfig, twice)).toEqual(['Market makers 2 added (5 agents)']);
    expect(diffConfigs(schema, twice, setPath(twice, 'populations[4].count', 9))[0].path).toBe(
      'populations[market_maker#2].count',
    );
  });

  it('reports a new population order, which changes the random streams', () => {
    const [a, b, ...rest] = defaultConfig.populations;
    const swapped = { ...defaultConfig, populations: [b, a, ...rest] };
    expect(diffConfigs(schema, defaultConfig, swapped).map((c) => c.path)).toEqual(['populations']);
  });
});

describe('summarizeChanges', () => {
  it('shortens long lists', () => {
    let next = change('seed', 7);
    next = setPath(next, 'rules.maker_fee_bps', 0);
    next = setPath(next, 'rules.taker_fee_bps', 1);
    const changes = diffConfigs(schema, defaultConfig, next);
    expect(summarizeChanges(changes)).toBe(`Seed 42 ${ARROW} 7; Maker fee -0.2 bps ${ARROW} 0 bps; +1 more`);
    expect(summarizeChanges([])).toBe('Same config');
  });
});
