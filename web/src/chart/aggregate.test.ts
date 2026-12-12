import { describe, expect, it } from 'vitest';
import type { Candles } from '../api/types';
import { aggregate, availableIntervals } from './aggregate';

const MS100 = 100e6;

// Five 100ms candles with easy-to-check values
const candles: Candles = {
  t: [0, 1, 2, 3, 4].map((i) => i * MS100),
  o: [10, 11, 12, 13, 14],
  h: [12, 13, 15, 14, 16],
  l: [9, 10, 11, 12, 13],
  c: [11, 12, 13, 14, 15],
  v: [1, 2, 3, 4, 5],
  n: [1, 0, 2, 1, 3],
};

describe('aggregate', () => {
  it('returns the candles unchanged with factor 1', () => {
    const bars = aggregate(candles, 1);
    expect(bars).toHaveLength(5);
    expect(bars[2]).toEqual({ t: 2 * MS100, o: 12, h: 15, l: 11, c: 13, v: 3, n: 2 });
  });

  it('merges consecutive candles into OHLCV bars', () => {
    const bars = aggregate(candles, 2);
    expect(bars[0]).toEqual({ t: 0, o: 10, h: 13, l: 9, c: 12, v: 3, n: 1 });
    expect(bars[1]).toEqual({ t: 2 * MS100, o: 12, h: 15, l: 11, c: 14, v: 7, n: 3 });
  });

  it('keeps a partial last bar', () => {
    const bars = aggregate(candles, 2);
    expect(bars).toHaveLength(3);
    expect(bars[2]).toEqual({ t: 4 * MS100, o: 14, h: 16, l: 13, c: 15, v: 5, n: 3 });
  });

  it('merges everything into one bar when the factor covers all candles', () => {
    expect(aggregate(candles, 10)).toEqual([{ t: 0, o: 10, h: 16, l: 9, c: 15, v: 15, n: 7 }]);
  });

  it('returns no bars for no candles', () => {
    const empty: Candles = { t: [], o: [], h: [], l: [], c: [], v: [], n: [] };
    expect(aggregate(empty, 10)).toEqual([]);
  });
});

describe('availableIntervals', () => {
  const labels = (baseNs: number, horizonNs: number) =>
    availableIntervals(baseNs, horizonNs).map((iv) => iv.label);

  it('offers only intervals that give at least two bars', () => {
    expect(labels(MS100, 60e9)).toEqual(['100ms', '1s', '5s', '15s']);
  });

  it('offers every interval for a 24 h run', () => {
    expect(labels(MS100, 86_400e9)).toEqual(['100ms', '1s', '5s', '15s', '1m', '5m', '15m', '1h']);
  });

  it('skips intervals that are not multiples of the base interval', () => {
    expect(labels(300e6, 60e9)).toEqual(['15s']);
  });
});
