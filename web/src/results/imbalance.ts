// Does the order book say where the price goes next? In real markets, more
// buyers than sellers waiting near the best prices makes a move up more likely
// than one down, and the other way around.

import type { SimResult } from '../api/types';
import type { Verdict } from './realism';

const Z95 = 1.96; // the intervals on the chart
const Z99 = 2.58; // the verdict: wrong at most about once in 100
const LEVELS = 5;
const MIN_PAIRS = 100;

// A weaker link than this is not worth the name, however significant
const MIN_LINK = 0.05;
// Enough to rule the link out when there is none
export const PAIRS_NEEDED = Math.ceil((Z99 / MIN_LINK) ** 2);

export interface Pair {
  imbalance: number; // -1 (only sellers) to 1 (only buyers), top 5 levels
  move: number; // of the mid over the next interval, ticks
}

// The imbalance at the end of every `factor` buckets, and what the mid did over
// the `factor` buckets after that. No two moves overlap.
export function imbalancePairs({ mid, imbalance }: SimResult['series'], factor: number): Pair[] {
  const out: Pair[] = [];
  for (let i = factor - 1; i + factor < mid.length; i += factor) {
    if (mid[i] > 0 && mid[i + factor] > 0) out.push({ imbalance: imbalance[i], move: mid[i + factor] - mid[i] });
  }
  return out;
}

export interface Level {
  imbalance: number; // mean of the group
  move: number; // mean of what followed, ticks
  half: number; // its 95% interval is move +- half
}

export interface ImbalanceCheck {
  verdict: Verdict;
  correlation: number;
  levels: Level[]; // equal groups, from the most sellers to the most buyers
}

const mean = (xs: number[]) => xs.reduce((a, b) => a + b, 0) / xs.length;

// null when there is too little to measure, or one of the two never changes
export function measureImbalance(pairs: Pair[]): ImbalanceCheck | null {
  if (pairs.length < MIN_PAIRS) return null;
  const meanX = mean(pairs.map((p) => p.imbalance));
  const meanY = mean(pairs.map((p) => p.move));
  let xx = 0;
  let yy = 0;
  let xy = 0;
  let xxyy = 0;
  for (const p of pairs) {
    const x = p.imbalance - meanX;
    const y = p.move - meanY;
    xx += x * x;
    yy += y * y;
    xy += x * y;
    xxyy += x * x * y * y;
  }
  if (xx === 0 || yy === 0) return null;
  const scale = Math.sqrt(xx * yy);
  const correlation = xy / scale;
  // Standard error that allows for busy and quiet periods, as in realism.ts
  const margin = (Z99 * Math.sqrt(xxyy)) / scale;

  let verdict: Verdict = 'unknown';
  if (correlation >= MIN_LINK && correlation > margin) verdict = 'yes';
  else if (correlation + margin < MIN_LINK) verdict = 'no';
  return { verdict, correlation, levels: levelsOf(pairs) };
}

function levelsOf(pairs: Pair[]): Level[] {
  const sorted = [...pairs].sort((a, b) => a.imbalance - b.imbalance);
  return Array.from({ length: LEVELS }, (_, k) => {
    const from = Math.round((k * sorted.length) / LEVELS);
    const group = sorted.slice(from, Math.round(((k + 1) * sorted.length) / LEVELS));
    const moves = group.map((p) => p.move);
    const move = mean(moves);
    const variance = moves.reduce((s, m) => s + (m - move) ** 2, 0) / (moves.length - 1);
    return { imbalance: mean(group.map((p) => p.imbalance)), move, half: Z95 * Math.sqrt(variance / moves.length) };
  });
}
