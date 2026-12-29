// Mean and 95% confidence interval over the seeds of a sweep.

import { MAX_SEEDS } from './sweep';

export interface Estimate {
  mean: number;
  half: number | null; // the interval is mean +- half; null with a single value
  n: number;
}

// Student t, 97.5% quantile, for 1 to 9 degrees of freedom. With so few seeds
// the normal 1.96 would make the intervals far too narrow.
const T975 = [12.7062, 4.3027, 3.1824, 2.7764, 2.5706, 2.4469, 2.3646, 2.306, 2.2622];
if (T975.length < MAX_SEEDS - 1) throw new Error('T975 is too short for MAX_SEEDS');

export function estimate(values: number[]): Estimate | null {
  const n = values.length;
  if (n === 0) return null;
  const mean = values.reduce((a, b) => a + b, 0) / n;
  if (n === 1) return { mean, half: null, n };
  const variance = values.reduce((s, x) => s + (x - mean) ** 2, 0) / (n - 1);
  return { mean, half: T975[n - 2] * Math.sqrt(variance / n), n };
}

// The difference seed by seed. Both runs of a seed share their luck (the same
// V(t), the same draws), which cancels out, so this interval is usually much
// narrower than those of the two means.
export function pairedDifference(values: (number | null)[], base: (number | null)[]): Estimate | null {
  const differences: number[] = [];
  values.forEach((x, i) => {
    const y = base[i];
    if (x !== null && y !== null && y !== undefined) differences.push(x - y);
  });
  return estimate(differences);
}

// Whether the interval leaves out zero
export const isClear = (e: Estimate | null) => e !== null && e.half !== null && Math.abs(e.mean) > e.half;
