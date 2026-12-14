import { describe, expect, it } from 'vitest';
import { defaultConfig } from '../defaultConfig';
import { FakeSimulation } from '../mocks/fakeSim';
import { appendResult, bucketCount } from './appendResult';
import type { SimResult } from './types';

// A small result holding buckets [offset, offset + count)
function makeResult(offset: number, count: number, complete = false): SimResult {
  const idx = Array.from({ length: count }, (_, i) => offset + i);
  return {
    run_id: 'r_test',
    seed: 1,
    config_hash: 'h',
    complete,
    offset,
    meta: {
      horizon_ns: 60e9,
      base_interval_ns: 100e6,
      tick_size: 1,
      price_scale: 100,
      burn_in_ns: 0,
      sim_wall_ms: complete ? 6_000 : null,
    },
    candles: {
      t: idx.map((i) => i * 100e6),
      o: idx.map((i) => 1_000 + i),
      h: idx.map((i) => 1_010 + i),
      l: idx.map((i) => 990 + i),
      c: idx.map((i) => 1_005 + i),
      v: idx.map((i) => i),
      n: idx.map(() => 1),
    },
    series: {
      mid: idx.map((i) => 1_000 + i),
      fundamental: idx.map((i) => 999 + i),
      spread_ticks: idx.map(() => 2),
      depth_bid: idx.map((i) => 100 + i),
      depth_ask: idx.map((i) => 200 + i),
      imbalance: idx.map(() => 0),
    },
    market_quality: null,
    agents: null,
    engine: {
      total_commands: offset + count,
      orders: 0,
      cancels: 0,
      modifies: 0,
      trades: offset + count,
      sim_wall_ms: null,
      throughput_ops_sec: null,
      threading: 'A',
      latency_ns: {} as SimResult['engine']['latency_ns'],
      note: '',
    },
    warnings: [],
  };
}

describe('bucketCount', () => {
  it('is 0 before anything was received', () => {
    expect(bucketCount(null)).toBe(0);
  });

  it('counts the buckets held', () => {
    expect(bucketCount(makeResult(0, 7))).toBe(7);
  });
});

describe('appendResult', () => {
  it('returns the response as is when nothing was received yet', () => {
    const first = makeResult(0, 5);
    expect(appendResult(null, first)).toBe(first);
  });

  it('replaces everything when the response starts at 0', () => {
    const full = makeResult(0, 8);
    expect(appendResult(makeResult(0, 5), full)).toBe(full);
  });

  it('appends new candles and series after the ones already held', () => {
    const merged = appendResult(makeResult(0, 5), makeResult(5, 3));
    expect(merged.offset).toBe(0);
    expect(bucketCount(merged)).toBe(8);
    expect(merged).toEqual({ ...makeResult(0, 8), engine: merged.engine });
  });

  it('appends every column, not only candle time', () => {
    const merged = appendResult(makeResult(0, 2), makeResult(2, 2));
    for (const column of [...Object.values(merged.candles), ...Object.values(merged.series)]) {
      expect(column).toHaveLength(4);
    }
  });

  it('takes summaries and engine stats from the newer response', () => {
    const next = {
      ...makeResult(5, 3, true),
      market_quality: { fill_ratio: 0.5 } as SimResult['market_quality'],
      agents: [],
    };
    const merged = appendResult(makeResult(0, 5), next);
    expect(merged.complete).toBe(true);
    expect(merged.market_quality).toBe(next.market_quality);
    expect(merged.agents).toBe(next.agents);
    expect(merged.engine).toBe(next.engine);
    expect(merged.meta.sim_wall_ms).toBe(6_000);
  });

  it('accepts an empty response when nothing new was computed', () => {
    const prev = makeResult(0, 5);
    expect(bucketCount(appendResult(prev, makeResult(5, 0)))).toBe(5);
  });

  it('throws when the response would leave a gap or overlap', () => {
    const prev = makeResult(0, 5);
    expect(() => appendResult(prev, makeResult(7, 2))).toThrow(/offset 7 does not match 5/);
    expect(() => appendResult(prev, makeResult(3, 4))).toThrow(/offset 3 does not match 5/);
  });

  it('does not modify the results it combines', () => {
    const prev = makeResult(0, 5);
    const next = makeResult(5, 3);
    const before = structuredClone({ prev, next });
    appendResult(prev, next);
    expect({ prev, next }).toEqual(before);
  });

  it('rebuilds a full run from incremental polls of the mock', () => {
    // 60 s run: 300 ms queued, then 6 s running
    const sim = new FakeSimulation('r_inc', defaultConfig, 0);
    let received: SimResult | null = null;
    for (const now of [500, 1_200, 2_000, 3_300, 4_100, 6_300]) {
      received = appendResult(received, sim.result(now, bucketCount(received)));
    }
    const full = sim.result(6_300);
    expect(received!.complete).toBe(true);
    expect(received!.candles).toEqual(full.candles);
    expect(received!.series).toEqual(full.series);
  });
});
