import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { finishedResult } from '../compare/testRuns';
import { getPath, setPath } from '../config/schema';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import {
  defaultSetup,
  paramName,
  planSweep,
  suggestRange,
  sweepMetrics,
  sweepParams,
  type Range,
  type SweepPoint,
} from './sweep';

function param(path: string, config: SimConfig = defaultConfig) {
  const found = sweepParams(schema, config).find((p) => p.path === path);
  if (!found) throw new Error(`no parameter ${path}`);
  return found;
}
const plan = (path: string, range: Range, config = defaultConfig) => planSweep(schema, config, param(path, config), range);

function planned(path: string, range: Range, config = defaultConfig) {
  const result = plan(path, range, config);
  if (!result.ok) throw new Error(JSON.stringify(result.errors));
  return result.sweep;
}
function refused(path: string, range: Range, config = defaultConfig) {
  const result = plan(path, range, config);
  return result.ok ? null : result.errors;
}

describe('sweepParams', () => {
  it('offers every numeric parameter except the seed', () => {
    const paths = sweepParams(schema, defaultConfig).map((p) => p.path);
    const global = schema.params.filter((p) => p.type === 'int' || p.type === 'float').map((p) => p.path);
    expect(paths).toEqual(expect.arrayContaining(global.filter((p) => p !== 'seed')));
    expect(paths).not.toContain('seed');
    expect(paths).not.toContain('rules.allocation');
    expect(new Set(paths).size).toBe(paths.length);
    for (const path of paths) expect(getPath(defaultConfig, path), path).toBeTypeOf('number');
  });

  it('includes the parameters of the distribution kind in use', () => {
    expect(paramName(param('populations[1].params.half_spread_ticks'))).toBe('Market makers: Half spread');
    expect(param('populations[0].feed_latency.median_ns').group).toBe('Noise traders');
    const config = setPath(defaultConfig, 'populations[0].feed_latency', { kind: 'constant', value_ns: 5 });
    const paths = sweepParams(schema, config).map((p) => p.path);
    expect(paths).toContain('populations[0].feed_latency.value_ns');
    expect(paths).not.toContain('populations[0].feed_latency.median_ns');
  });

  it('tells two populations of one type apart', () => {
    const config = { ...defaultConfig, populations: [...defaultConfig.populations, defaultConfig.populations[0]] };
    expect(param('populations[4].count', config).group).toBe('Noise traders 2');
  });

  it('has the parameter and metric the panel starts with', () => {
    expect(paramName(param(defaultSetup.path))).toBe('Market makers: Half spread');
    expect(sweepMetrics(schema, defaultConfig).map((m) => m.key)).toContain(defaultSetup.metric);
  });
});

describe('suggestRange', () => {
  it('suggests a sweep that can run, for every parameter', () => {
    for (const p of sweepParams(schema, defaultConfig)) {
      const result = planSweep(schema, defaultConfig, p, suggestRange(p, defaultConfig, 5));
      // The base candle has to be a multiple of 100 ms: only its limits are known
      if (p.path !== 'base_interval_ns') expect(result, p.path).toMatchObject({ ok: true });
    }
  });

  it('surrounds the current value', () => {
    expect(suggestRange(param('populations[0].count'), defaultConfig, 5)).toEqual({ from: 100, to: 400, runs: 5 });
    const negative = setPath(defaultConfig, 'rules.maker_fee_bps', -0.4);
    expect(suggestRange(param('rules.maker_fee_bps'), negative, 5)).toEqual({ from: -0.8, to: -0.2, runs: 5 });
  });
});

describe('planSweep', () => {
  it('changes only the parameter, in even steps with both ends', () => {
    const { values, configs } = planned('rules.taker_fee_bps', { from: 0, to: 1, runs: 5 });
    expect(values).toEqual([0, 0.25, 0.5, 0.75, 1]);
    configs.forEach((c, i) => expect(c).toEqual(setPath(defaultConfig, 'rules.taker_fee_bps', values[i])));
    expect(new Set(configs.map((c) => c.seed))).toEqual(new Set([defaultConfig.seed]));
  });

  it('gives clean decimals', () => {
    expect(planned('rules.taker_fee_bps', { from: 0, to: 1, runs: 6 }).values).toEqual([0, 0.2, 0.4, 0.6, 0.8, 1]);
  });

  it('rounds whole numbers and runs none of them twice', () => {
    const path = 'populations[1].params.half_spread_ticks';
    expect(planned(path, { from: 1, to: 10, runs: 4 }).values).toEqual([1, 4, 7, 10]);
    expect(planned(path, { from: 1, to: 3, runs: 10 }).values).toEqual([1, 2, 3]);
  });

  it('allows at most 10 runs', () => {
    expect(planned('rules.taker_fee_bps', { from: 0, to: 9, runs: 10 }).configs).toHaveLength(10);
    for (const runs of [1, 11, 2.5, NaN]) {
      expect(refused('rules.taker_fee_bps', { from: 0, to: 9, runs })?.runs).toBeDefined();
    }
  });

  it('reports the end that is out of range', () => {
    expect(refused('rules.taker_fee_bps', { from: -11, to: 1, runs: 5 })).toEqual({ from: expect.stringMatching(/^must be/) });
    expect(refused('rules.taker_fee_bps', { from: 0, to: 11, runs: 5 })).toEqual({ to: expect.stringMatching(/^must be/) });
    expect(refused('rules.taker_fee_bps', { from: NaN, to: 1, runs: 5 })).toEqual({ from: 'enter a number' });
    expect(refused('populations[0].count', { from: 1.5, to: 9, runs: 5 })).toEqual({ from: 'must be a whole number' });
    expect(refused('rules.taker_fee_bps', { from: 1, to: 1, runs: 5 })?.to).toBeDefined();
  });

  it('reports values in between, and other fields they make invalid', () => {
    expect(refused('base_interval_ns', { from: 100e6, to: 200e6, runs: 3 })?.other).toMatch(/^At 150.0 ms: must be a multiple/);
    const alone = { ...defaultConfig, populations: [defaultConfig.populations[0]] };
    expect(refused('populations[0].count', { from: 0, to: 10, runs: 3 }, alone)?.other).toMatch(/add at least one agent/);
  });

  it('needs a valid form, except for the parameter itself', () => {
    const range = { from: 0, to: 1, runs: 5 };
    expect(refused('rules.taker_fee_bps', range, setPath(defaultConfig, 'seed', NaN))?.other).toMatch(/highlighted/);
    expect(refused('rules.taker_fee_bps', range, setPath(defaultConfig, 'rules.taker_fee_bps', 99))).toBeNull();
  });
});

describe('sweepMetrics', () => {
  const metrics = sweepMetrics(schema, defaultConfig);
  const metric = (key: string) => metrics.find((m) => m.key === key)!;
  const result = finishedResult(defaultConfig);
  const point: SweepPoint = { value: 1, quality: result.market_quality, agents: result.agents, error: null };

  it('reads market quality and agent metrics from a point', () => {
    const quality = result.market_quality!;
    expect(metric('quality/Realized spread').get(point)).toBe(quality.realized_spread_bps);
    expect(metric('quality/Adverse selection').get(point)).toBe(quality.effective_spread_bps - quality.realized_spread_bps);
    const makers = result.agents!.find((a) => a.type === 'market_maker')!;
    expect(metric('market_maker/P&L mean').get(point)).toBe(makers.pnl_mean);
    expect(metric('market_maker/P&L mean').group).toBe('Market makers');
  });

  it('has no value before the run finishes, or without agents', () => {
    const waiting = { ...point, quality: null, agents: null };
    for (const m of metrics) expect(m.get(waiting), m.key).toBeNull();
    const none = { ...point, agents: result.agents!.map((a) => (a.type === 'noise' ? { ...a, count: 0 } : a)) };
    expect(metric('noise/P&L mean').get(none)).toBeNull();
    expect(metric('informed/P&L mean').get(none)).not.toBeNull();
  });
});
