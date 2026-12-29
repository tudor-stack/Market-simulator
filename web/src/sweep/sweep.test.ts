import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { finishedResult } from '../compare/testRuns';
import { getPath, setPath } from '../config/schema';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import {
  defaultSetup,
  paramName,
  perSeed,
  planSweep,
  suggestRange,
  sweepMetrics,
  sweepParams,
  type Range,
  shortestTimeSec,
  sweepSeeds,
  type SweepRun,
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
  it('offers every numeric parameter except the seed and those without effect', () => {
    const paths = sweepParams(schema, defaultConfig).map((p) => p.path);
    const global = schema.params.filter((p) => p.type === 'int' || p.type === 'float');
    const offered = global.filter((p) => p.path !== 'seed' && !p.no_effect_yet).map((p) => p.path);
    expect(paths).toEqual(expect.arrayContaining(offered));
    expect(paths).not.toContain('seed');
    for (const p of schema.params.filter((p) => p.no_effect_yet)) expect(paths).not.toContain(p.path);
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
      const result = planSweep(schema, defaultConfig, p, suggestRange(p, defaultConfig, 5, 1));
      // The base candle has to be a multiple of 100 ms: only its limits are known
      if (p.path !== 'base_interval_ns') expect(result, p.path).toMatchObject({ ok: true });
    }
  });

  it('surrounds the current value', () => {
    expect(suggestRange(param('populations[0].count'), defaultConfig, 5, 1)).toEqual({ from: 100, to: 400, steps: 5, seeds: 1 });
    const negative = setPath(defaultConfig, 'rules.maker_fee_bps', -0.4);
    expect(suggestRange(param('rules.maker_fee_bps'), negative, 5, 1)).toEqual({ from: -0.8, to: -0.2, steps: 5, seeds: 1 });
  });
});

describe('planSweep', () => {
  it('changes only the parameter, in even steps with both ends', () => {
    const { values, runs } = planned('rules.taker_fee_bps', { from: 0, to: 1, steps: 5, seeds: 1 });
    expect(values).toEqual([0, 0.25, 0.5, 0.75, 1]);
    expect(runs.map((r) => r.config)).toEqual(values.map((v) => setPath(defaultConfig, 'rules.taker_fee_bps', v)));
  });

  it('gives clean decimals', () => {
    expect(planned('rules.taker_fee_bps', { from: 0, to: 1, steps: 6, seeds: 1 }).values).toEqual([0, 0.2, 0.4, 0.6, 0.8, 1]);
  });

  it('rounds whole numbers and repeats none of them', () => {
    const path = 'populations[1].params.half_spread_ticks';
    expect(planned(path, { from: 1, to: 10, steps: 4, seeds: 1 }).values).toEqual([1, 4, 7, 10]);
    expect(planned(path, { from: 1, to: 3, steps: 10, seeds: 1 }).values).toEqual([1, 2, 3]);
  });

  it('allows at most 10 values', () => {
    expect(planned('rules.taker_fee_bps', { from: 0, to: 9, steps: 10, seeds: 1 }).values).toHaveLength(10);
    for (const steps of [1, 11, 2.5, NaN]) {
      expect(refused('rules.taker_fee_bps', { from: 0, to: 9, steps, seeds: 1 })?.steps).toBeDefined();
    }
  });

  it('runs every value with the same seeds, one seed after another', () => {
    const { values, seeds, runs } = planned('rules.taker_fee_bps', { from: 1, to: 2, steps: 2, seeds: 3 });
    const s = defaultConfig.seed;
    expect(seeds).toEqual([s, s + 1, s + 2]);
    expect(runs.map((r) => [r.config.rules.taker_fee_bps, r.config.seed])).toEqual([
      [1, s],
      [2, s],
      [1, s + 1],
      [2, s + 1],
      [1, s + 2],
      [2, s + 2],
    ]);
    for (const r of runs) {
      expect([values[r.value], seeds[r.seed]]).toEqual([r.config.rules.taker_fee_bps, r.config.seed]);
    }
  });

  it('starts again from 0 after the largest seed, instead of repeating one', () => {
    const max = Number.MAX_SAFE_INTEGER;
    expect(sweepSeeds(max - 1, 4)).toEqual([max - 1, max, 0, 1]);
  });

  it('allows 1 to 10 seeds and at most 50 runs', () => {
    const range = { from: 0, to: 9, steps: 5, seeds: 10 };
    expect(planned('rules.taker_fee_bps', range).runs).toHaveLength(50);
    for (const seeds of [0, 11, 1.5, NaN]) {
      expect(refused('rules.taker_fee_bps', { ...range, seeds })?.seeds).toMatch(/^must be/);
    }
    expect(refused('rules.taker_fee_bps', { ...range, steps: 6 })?.seeds).toMatch(/at most 50 runs: use up to 8/);
    // Counted after repeated whole numbers are dropped
    expect(planned('populations[1].params.half_spread_ticks', { from: 1, to: 3, steps: 10, seeds: 10 }).runs).toHaveLength(30);
  });

  it('knows how long the server takes at least', () => {
    const range = { from: 0, to: 1, steps: 5, seeds: 2 };
    const sec = (horizonSec: number) =>
      shortestTimeSec(planned('rules.taker_fee_bps', range, { ...defaultConfig, horizon_ns: horizonSec * 1e9 }));
    expect([sec(60), sec(300), sec(3_600)]).toEqual([60, 300, 300]); // 10 runs of 6, 30 and 30 s
  });

  it('reports the end that is out of range', () => {
    expect(refused('rules.taker_fee_bps', { from: -11, to: 1, steps: 5, seeds: 1 })).toEqual({ from: expect.stringMatching(/^must be/) });
    expect(refused('rules.taker_fee_bps', { from: 0, to: 11, steps: 5, seeds: 1 })).toEqual({ to: expect.stringMatching(/^must be/) });
    expect(refused('rules.taker_fee_bps', { from: NaN, to: 1, steps: 5, seeds: 1 })).toEqual({ from: 'enter a number' });
    expect(refused('populations[0].count', { from: 1.5, to: 9, steps: 5, seeds: 1 })).toEqual({ from: 'must be a whole number' });
    expect(refused('rules.taker_fee_bps', { from: 1, to: 1, steps: 5, seeds: 1 })?.to).toBeDefined();
  });

  it('reports values in between, and other fields they make invalid', () => {
    expect(refused('base_interval_ns', { from: 100e6, to: 200e6, steps: 3, seeds: 1 })?.other).toMatch(/^At 150.0 ms: must be a multiple/);
    const alone = { ...defaultConfig, populations: [defaultConfig.populations[0]] };
    expect(refused('populations[0].count', { from: 0, to: 10, steps: 3, seeds: 1 }, alone)?.other).toMatch(/add at least one agent/);
  });

  it('needs a valid form, except for the parameter itself', () => {
    const range = { from: 0, to: 1, steps: 5, seeds: 1 };
    expect(refused('rules.taker_fee_bps', range, setPath(defaultConfig, 'seed', NaN))?.other).toMatch(/highlighted/);
    expect(refused('rules.taker_fee_bps', range, setPath(defaultConfig, 'rules.taker_fee_bps', 99))).toBeNull();
  });
});

describe('sweepMetrics', () => {
  const metrics = sweepMetrics(schema, defaultConfig);
  const metric = (key: string) => metrics.find((m) => m.key === key)!;
  const result = finishedResult(defaultConfig);
  const run: SweepRun = { quality: result.market_quality, agents: result.agents, error: null };

  it('reads market quality and agent metrics from a run', () => {
    const quality = result.market_quality!;
    expect(metric('quality/Realized spread').get(run)).toBe(quality.realized_spread_bps);
    expect(metric('quality/Adverse selection').get(run)).toBe(quality.effective_spread_bps - quality.realized_spread_bps);
    const makers = result.agents!.find((a) => a.type === 'market_maker')!;
    expect(metric('market_maker/P&L mean').get(run)).toBe(makers.pnl_mean);
    expect(metric('market_maker/P&L mean').group).toBe('Market makers');
  });

  it('has no value before the run finishes, or without agents', () => {
    const waiting = { ...run, quality: null, agents: null };
    for (const m of metrics) expect(m.get(waiting), m.key).toBeNull();
    const none = { ...run, agents: result.agents!.map((a) => (a.type === 'noise' ? { ...a, count: 0 } : a)) };
    expect(metric('noise/P&L mean').get(none)).toBeNull();
    expect(metric('informed/P&L mean').get(none)).not.toBeNull();
  });

  it('lists one value per seed, with a hole for a run that failed', () => {
    const failed: SweepRun = { quality: null, agents: null, error: 'too many messages' };
    const spread = result.market_quality!.realized_spread_bps;
    const values = perSeed(metric('quality/Realized spread'), { value: 1, runs: [run, failed, run] });
    expect(values).toEqual([spread, null, spread]);
  });
});
