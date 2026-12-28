import { describe, expect, it } from 'vitest';
import { defaultConfig } from '../defaultConfig';
import { FakeSimulation } from './fakeSim';

// The fake run takes explicit timestamps, so these tests control time
// directly instead of waiting. Default config: 60 s horizon -> 6 s run
// after 300 ms queued, 600 buckets.
const T0 = 1_000_000;
const QUEUED_MS = 300;
const RUN_MS = 6_000;
const at = (ms: number) => T0 + ms;

const make = (seed = defaultConfig.seed) =>
  new FakeSimulation('r_test', { ...defaultConfig, seed }, T0);

describe('FakeSimulation lifecycle', () => {
  it('is queued, then running with progress, then completed', () => {
    const sim = make();
    expect(sim.status(at(100)).status).toBe('queued');

    const mid = sim.status(at(QUEUED_MS + RUN_MS / 2));
    expect(mid).toEqual({ run_id: 'r_test', status: 'running', progress: 0.5 });

    expect(sim.status(at(QUEUED_MS + RUN_MS)).status).toBe('completed');
  });

  it('reports cancelled after cancel()', () => {
    const sim = make();
    sim.cancel(0);
    expect(sim.status(at(QUEUED_MS + 1_000)).status).toBe('cancelled');
    expect(sim.isCancelled()).toBe(true);
  });
});

describe('FakeSimulation results', () => {
  it('grows with progress and keeps every column the same length', () => {
    const sim = make();
    const half = sim.result(at(QUEUED_MS + RUN_MS / 2));
    expect(half.complete).toBe(false);
    expect(half.candles.t).toHaveLength(300);
    for (const column of [...Object.values(half.candles), ...Object.values(half.series)]) {
      expect(column).toHaveLength(300);
    }
  });

  it('only appends: earlier buckets never change', () => {
    const sim = make();
    const early = structuredClone(sim.result(at(QUEUED_MS + 1_000)).candles);
    const final = sim.result(at(QUEUED_MS + RUN_MS)).candles;
    expect(final.t).toHaveLength(600);
    expect(final.c.slice(0, early.c.length)).toEqual(early.c);
    expect(final.t.slice(0, early.t.length)).toEqual(early.t);
  });

  it('produces consistent OHLC candles on the base interval grid', () => {
    const { candles } = make().result(at(QUEUED_MS + RUN_MS));
    candles.t.forEach((t, i) => {
      expect(t).toBe(i * defaultConfig.base_interval_ns);
      expect(candles.h[i]).toBeGreaterThanOrEqual(Math.max(candles.o[i], candles.c[i]));
      expect(candles.l[i]).toBeLessThanOrEqual(Math.min(candles.o[i], candles.c[i]));
    });
  });

  it('keeps summaries null until complete, then stable across polls', () => {
    const sim = make();
    const running = sim.result(at(QUEUED_MS + 1_000));
    expect(running.market_quality).toBeNull();
    expect(running.agents).toBeNull();
    expect(running.engine.throughput_ops_sec).toBeNull();

    const first = sim.result(at(QUEUED_MS + RUN_MS));
    const again = sim.result(at(QUEUED_MS + RUN_MS + 5_000));
    expect(first.complete).toBe(true);
    expect(first.agents).toHaveLength(defaultConfig.populations.length);
    expect(again.agents).toEqual(first.agents);
    expect(again.market_quality).toEqual(first.market_quality);
  });

  it('is deterministic per seed', () => {
    const end = at(QUEUED_MS + RUN_MS);
    const a = make(7).result(end);
    const b = make(7).result(end);
    const c = make(8).result(end);
    expect(a.candles).toEqual(b.candles);
    expect(a.candles.c).not.toEqual(c.candles.c);
  });
});
