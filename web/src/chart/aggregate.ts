import type { Candles, Series } from '../api/types';

export interface Bar {
  t: number; // bucket start, ns since sim start
  o: number;
  h: number;
  l: number;
  c: number;
  v: number;
  n: number;
}

export interface Interval {
  label: string;
  ns: number;
}

const SEC = 1e9;

export const INTERVALS: Interval[] = [
  { label: '100ms', ns: 0.1 * SEC },
  { label: '1s', ns: SEC },
  { label: '5s', ns: 5 * SEC },
  { label: '15s', ns: 15 * SEC },
  { label: '1m', ns: 60 * SEC },
  { label: '5m', ns: 300 * SEC },
  { label: '15m', ns: 900 * SEC },
  { label: '1h', ns: 3600 * SEC },
];

// Intervals that are whole multiples of the base interval and give at
// least two bars over the horizon; the base interval itself if none does.
export function availableIntervals(baseIntervalNs: number, horizonNs: number): Interval[] {
  const usable = INTERVALS.filter(
    (iv) => iv.ns >= baseIntervalNs && iv.ns % baseIntervalNs === 0 && iv.ns * 2 <= horizonNs,
  );
  return usable.length > 0 ? usable : [{ label: 'Base', ns: baseIntervalNs }];
}

// Merges every `factor` consecutive base candles into one bar. The last bar
// may cover fewer base candles while the run is still in progress.
export function aggregate(candles: Candles, factor: number): Bar[] {
  const count = candles.t.length;
  const bars: Bar[] = [];
  for (let start = 0; start < count; start += factor) {
    const end = Math.min(start + factor, count);
    let h = candles.h[start];
    let l = candles.l[start];
    let v = 0;
    let n = 0;
    for (let i = start; i < end; i++) {
      if (candles.h[i] > h) h = candles.h[i];
      if (candles.l[i] < l) l = candles.l[i];
      v += candles.v[i];
      n += candles.n[i];
    }
    bars.push({ t: candles.t[start], o: candles.o[start], h, l, c: candles.c[end - 1], v, n });
  }
  return bars;
}

// Samples every series at the end of each interval, so index i lines up with
// bar i from aggregate(). The last interval may be partial while running.
export function sampleSeries(series: Series, factor: number): Series {
  const count = series.mid.length;
  const pick = (column: number[]) => {
    const out: number[] = [];
    for (let start = 0; start < count; start += factor) {
      out.push(column[Math.min(start + factor, count) - 1]);
    }
    return out;
  };
  return {
    mid: pick(series.mid),
    fundamental: pick(series.fundamental),
    spread_ticks: pick(series.spread_ticks),
    depth_bid: pick(series.depth_bid),
    depth_ask: pick(series.depth_ask),
    imbalance: pick(series.imbalance),
  };
}
