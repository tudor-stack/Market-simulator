// Does the simulated price behave like a real one? Three properties that
// returns have in almost every real market:
//   fat tails               large moves are far more common than under a normal
//   unpredictable returns   past returns say almost nothing about the next one
//   volatility clustering   large moves follow large moves, for a long time
// Each check says yes or no only when there is enough data to tell.

import type { SimResult } from '../api/types';
import { INTERVALS, type Interval } from '../chart/aggregate';

export type Verdict = 'yes' | 'no' | 'unknown';

const Z95 = 1.96; // the band on the chart
const Z99 = 2.58; // the verdicts: wrong at most about once in 100
const MAX_LAG = 50;

// --- Returns ------------------------------------------------------------------------

// 100 ms, 1 s and 5 s, where the run's own interval divides them
export function returnIntervals(baseNs: number): Interval[] {
  const usable = INTERVALS.filter((iv) => iv.ns <= 5e9 && iv.ns >= baseNs && iv.ns % baseNs === 0);
  return usable.length > 0 ? usable : [{ label: 'Base', ns: baseNs }];
}

// Longer intervals see more than the tick grid, but leave fewer returns: the
// longest one with enough of them
export function suggestInterval(intervals: Interval[], horizonNs: number): Interval {
  return intervals.findLast((iv) => horizonNs / iv.ns >= 500) ?? intervals[0];
}

// Log returns of the mid at the end of every `factor` buckets
export function logReturns(mid: SimResult['series']['mid'], factor: number): number[] {
  const out: number[] = [];
  for (let i = 2 * factor - 1; i < mid.length; i += factor) {
    if (mid[i] > 0 && mid[i - factor] > 0) out.push(Math.log(mid[i] / mid[i - factor]));
  }
  return out;
}

// --- Statistics ----------------------------------------------------------------------

const sum = (xs: number[]) => xs.reduce((a, b) => a + b, 0);
const mean = (xs: number[]) => sum(xs) / xs.length;

// Correlation of the series with itself `lag` steps later, for lag 1..maxLag
export function autocorrelation(xs: number[], maxLag: number): number[] {
  const m = mean(xs);
  const d = xs.map((x) => x - m);
  const variance = sum(d.map((x) => x * x));
  return Array.from({ length: maxLag }, (_, k) => {
    let s = 0;
    for (let i = k + 1; i < d.length; i++) s += d[i] * d[i - k - 1];
    return s / variance;
  });
}

// Standard error of each lag when the returns are unpredictable but their size is
// not: busy periods add more noise than quiet ones. With a constant volatility it
// is close to 1 / sqrt(n); with a changing one that would be too small, and
// chance would pass for a pattern.
export function autocorrelationErrors(xs: number[], maxLag: number): number[] {
  const m = mean(xs);
  const squares = xs.map((x) => (x - m) ** 2);
  const variance = sum(squares);
  return Array.from({ length: maxLag }, (_, k) => {
    let s = 0;
    for (let i = k + 1; i < squares.length; i++) s += squares[i] * squares[i - k - 1];
    return Math.sqrt(s) / variance;
  });
}

// 0 for a normal distribution
export function excessKurtosis(xs: number[]): number {
  const m = mean(xs);
  let m2 = 0;
  let m4 = 0;
  for (const x of xs) {
    const d2 = (x - m) ** 2;
    m2 += d2;
    m4 += d2 * d2;
  }
  return (xs.length * m4) / (m2 * m2) - 3;
}

// Standard normal distribution function: error below 1e-7 (Abramowitz and Stegun 26.2.17)
function normalCdf(x: number): number {
  const t = 1 / (1 + 0.2316419 * Math.abs(x));
  const poly =
    t * (0.31938153 + t * (-0.356563782 + t * (1.781477937 + t * (-1.821255978 + t * 1.330274429))));
  const tail = (Math.exp((-x * x) / 2) / Math.sqrt(2 * Math.PI)) * poly;
  return x >= 0 ? 1 - tail : tail;
}

// Prices move in whole ticks, so over a short interval most returns are zero and
// the few that aren't look like fat tails. This is the excess kurtosis normal
// returns would show after rounding to ticks, when a share `zeros` of them
// rounds to zero, and the standard error of measuring it on n returns.
export function tickKurtosis(zeros: number, n: number): { value: number; error: number } {
  if (zeros <= 0) return { value: 0, error: Math.sqrt(24 / n) };
  // Standard deviation in ticks that gives this share of zeros
  let lo = 1e-2;
  let hi = 1e4;
  for (let i = 0; i < 60; i++) {
    const mid = Math.sqrt(lo * hi);
    if (2 * normalCdf(0.5 / mid) - 1 > zeros) lo = mid;
    else hi = mid;
  }
  const sigma = lo;
  // More than a few dozen ticks per move: rounding no longer matters
  if (sigma > 50) return { value: 0, error: Math.sqrt(24 / n) };

  const moves: { square: number; p: number }[] = [{ square: 0, p: zeros }];
  for (let k = 1; k <= Math.ceil(10 * sigma) + 1; k++) {
    // From the upper tail, where the small probabilities keep their precision
    const p = 2 * (normalCdf(-(k - 0.5) / sigma) - normalCdf(-(k + 0.5) / sigma));
    moves.push({ square: k * k, p });
  }
  const expect = (f: (square: number) => number) => sum(moves.map((v) => v.p * f(v.square)));
  const m2 = expect((s) => s);
  const m4 = expect((s) => s * s);
  // Delta method: how much one return moves the estimate
  const influence = (s: number) => (s * s - m4) / m2 ** 2 - (2 * m4 * (s - m2)) / m2 ** 3;
  return { value: m4 / m2 ** 2 - 3, error: Math.sqrt(expect((s) => influence(s) ** 2) / n) };
}

// --- Checks ----------------------------------------------------------------------------

// Smaller effects than these are not worth the name, however significant
const MIN_KURTOSIS = 0.5;
const MAX_PREDICTABLE = 0.1;
const MIN_CLUSTERING = 0.05;

const PREDICT_LAGS = 10;
const PREDICT_Z = 3.29; // 99% for all 10 lags together
const CLUSTER_FROM = 11; // still there after 10 intervals: short bursts have faded
const CLUSTER_TO = 20;

// Below this nothing is said at all
const MIN_RETURNS = 100;
// Enough for every check on a normal series
export const RETURNS_NEEDED = Math.ceil((Z99 / MAX_PREDICTABLE) ** 2);

export interface Realism {
  returns: number; // how many
  zeros: number; // share of them that is exactly zero
  acf: number[]; // of returns, lag 1 first
  absAcf: number[]; // of absolute returns
  acfBand: number[]; // unpredictable returns stay within +- this at 95% of the lags
  fatTails: { verdict: Verdict; kurtosis: number; fromTicks: number };
  unpredictable: { verdict: Verdict; lag: number; correlation: number }; // the largest of lags 1..10
  clustering: { verdict: Verdict; correlation: number }; // mean over lags 11..20
}

// null when there is too little to measure, or the price never moved
export function measureRealism(returns: number[]): Realism | null {
  const n = returns.length;
  if (n < MIN_RETURNS || returns.every((r) => r === returns[0])) return null;

  const acf = autocorrelation(returns, MAX_LAG);
  const absAcf = autocorrelation(returns.map(Math.abs), MAX_LAG);
  const zeros = returns.filter((r) => r === 0).length / n;

  const kurtosis = excessKurtosis(returns);
  const ticks = tickKurtosis(zeros, n);
  const extra = kurtosis - ticks.value;
  const margin = Z99 * ticks.error;
  let fat: Verdict = 'unknown';
  if (extra >= MIN_KURTOSIS && extra > margin) fat = 'yes';
  else if (extra + margin < MIN_KURTOSIS) fat = 'no';

  const errors = autocorrelationErrors(returns, MAX_LAG);
  const lags = Array.from({ length: PREDICT_LAGS }, (_, i) => i + 1);
  const size = (k: number) => Math.abs(acf[k - 1]);
  const largestOf = (ks: number[]) => ks.reduce((a, b) => (size(b) > size(a) ? b : a));
  const patterns = lags.filter((k) => size(k) >= MAX_PREDICTABLE && size(k) > PREDICT_Z * errors[k - 1]);
  const lag = largestOf(patterns.length > 0 ? patterns : lags);
  let unpredictable: Verdict = 'unknown';
  if (patterns.length > 0) unpredictable = 'no';
  else if (size(lag) < MAX_PREDICTABLE && Z99 * errors[lag - 1] < MAX_PREDICTABLE) unpredictable = 'yes';

  const late = mean(absAcf.slice(CLUSTER_FROM - 1, CLUSTER_TO));
  const lateNoise = Z99 / Math.sqrt((CLUSTER_TO - CLUSTER_FROM + 1) * n);
  let clustering: Verdict = 'unknown';
  if (late >= MIN_CLUSTERING && late > lateNoise) clustering = 'yes';
  else if (lateNoise < MIN_CLUSTERING) clustering = 'no';

  return {
    returns: n,
    zeros,
    acf,
    absAcf,
    acfBand: errors.map((e) => Z95 * e),
    fatTails: { verdict: fat, kurtosis, fromTicks: ticks.value },
    unpredictable: { verdict: unpredictable, lag, correlation: acf[lag - 1] },
    clustering: { verdict: clustering, correlation: late },
  };
}
