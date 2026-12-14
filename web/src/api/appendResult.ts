import type { Candles, Series, SimResult } from './types';

// Number of base buckets held by a result (all columns share the length).
export function bucketCount(result: SimResult | null): number {
  return result ? result.candles.t.length : 0;
}

// Combines what the client already has with a result fetched using
// `from = bucketCount(prev)`. Candles and series are appended; everything
// else (completion flag, summaries, engine stats) comes from the newer
// response. The backend never revises earlier buckets, so appending is safe.
export function appendResult(prev: SimResult | null, next: SimResult): SimResult {
  if (!prev || next.offset === 0) return next;

  const have = bucketCount(prev);
  if (next.offset !== have) {
    throw new Error(`result offset ${next.offset} does not match ${have} buckets received`);
  }

  return {
    ...next,
    offset: 0,
    candles: concatColumns<Candles>(prev.candles, next.candles),
    series: concatColumns<Series>(prev.series, next.series),
  };
}

function concatColumns<T extends Record<keyof T, number[]>>(a: T, b: T): T {
  const out = {} as T;
  for (const key of Object.keys(a) as (keyof T)[]) {
    out[key] = a[key].concat(b[key]) as T[keyof T];
  }
  return out;
}
