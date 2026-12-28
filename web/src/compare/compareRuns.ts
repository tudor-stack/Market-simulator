// Numbers behind the comparison: metric differences and aligned mid prices.

import type { AgentStats, ApiSchema, MarketQuality } from '../api/types';
import { INTERVALS } from '../chart/aggregate';
import { fmtDuration, fmtInt, fmtNum, fmtPct } from '../results/format';
import { keyByType, populationLabel } from './diffConfig';
import type { SavedRun } from './history';

export interface Row {
  label: string;
  baseline: number | null; // null = that run has no such population
  other: number | null;
  diff: number | null; // other - baseline
  format: (x: number) => string;
  formatDiff: (size: number) => string; // size of the difference, without sign
}

export interface Group {
  label: string;
  rows: Row[];
}

export interface Metric<T> {
  label: string;
  get: (x: T) => number;
  format: (x: number) => string;
  formatDiff?: (size: number) => string; // when it differs from `format`
}

const ticks = (x: number) => `${fmtNum(x)} ticks`;
const bps = (x: number) => `${fmtNum(x)} bps`;
// 40% -> 42% is a difference of 2 percentage points, not 2%
const points = (x: number) => `${fmtNum(x * 100, 1)} pp`;
// Volatility per sample is tiny, so fixed decimals would hide the difference
const significant = (x: number) => x.toLocaleString('en-US', { maximumSignificantDigits: 3 });

export const QUALITY: Metric<MarketQuality>[] = [
  { label: 'Time-weighted spread', get: (q) => q.time_weighted_spread_ticks, format: ticks },
  { label: 'Effective spread', get: (q) => q.effective_spread_bps, format: bps },
  { label: 'Realized spread', get: (q) => q.realized_spread_bps, format: bps },
  { label: 'Adverse selection', get: (q) => q.effective_spread_bps - q.realized_spread_bps, format: bps },
  { label: 'Price efficiency (RMSE vs V)', get: (q) => q.price_efficiency_rmse, format: ticks },
  { label: 'Realized volatility', get: (q) => q.realized_volatility, format: significant },
  { label: 'Fill ratio', get: (q) => q.fill_ratio, format: fmtPct, formatDiff: points },
  { label: 'Median time to fill', get: (q) => q.median_time_to_fill_ns, format: fmtDuration },
];

export const AGENTS: Metric<AgentStats>[] = [
  { label: 'P&L mean', get: (a) => a.pnl_mean, format: fmtNum },
  { label: 'P&L std', get: (a) => a.pnl_std, format: fmtNum },
  { label: 'P&L total', get: (a) => a.pnl_total, format: fmtNum },
  { label: 'Volume', get: (a) => a.volume, format: fmtInt },
  { label: 'Fill ratio', get: (a) => a.fill_ratio, format: fmtPct, formatDiff: points },
  { label: 'Fees', get: (a) => a.fees_paid, format: fmtNum },
  { label: 'Markout 1s', get: (a) => a.markout_1s_ticks, format: ticks },
];

function rows<T>(metrics: Metric<T>[], a: T | undefined, b: T | undefined): Row[] {
  return metrics.map(({ label, get, format, formatDiff = format }) => {
    const baseline = a === undefined ? null : get(a);
    const other = b === undefined ? null : get(b);
    const diff = baseline === null || other === null ? null : other - baseline;
    return { label, baseline, other, diff, format: (x) => format(x), formatDiff: (x) => formatDiff(x) };
  });
}

// Market quality first, then one group per population found in either run
export function compareRuns(schema: ApiSchema, baseline: SavedRun, other: SavedRun): Group[] {
  const a = keyByType(baseline.agents);
  const b = keyByType(other.agents);
  return [
    { label: 'Market quality', rows: rows(QUALITY, baseline.quality, other.quality) },
    ...[...new Set([...a.keys(), ...b.keys()])].map((key) => ({
      label: populationLabel(schema, key),
      rows: rows(AGENTS, a.get(key), b.get(key)),
    })),
  ];
}

export function fmtValue(row: Row, x: number | null): string {
  return x === null ? '-' : row.format(x);
}

// Signed difference. A difference too small to show at this precision is "0",
// not "+0.00".
export function fmtDiff(row: Row): string {
  if (row.diff === null) return '-';
  const size = row.formatDiff(Math.abs(row.diff));
  if (size === row.formatDiff(0)) return '0';
  return `${row.diff > 0 ? '+' : '-'}${size}`;
}

// Change relative to the baseline; '' where a percentage says nothing (no
// visible difference, no baseline, or the value changed sign, as P&L does).
export function fmtRelative(row: Row): string {
  const { baseline, other, diff } = row;
  if (baseline === null || other === null || diff === null || fmtDiff(row) === '0') return '';
  if (baseline === 0 || other * baseline < 0) return '';
  const pct = (diff / Math.abs(baseline)) * 100;
  if (Math.abs(pct) < 0.05) return '';
  return `${pct > 0 ? '+' : ''}${fmtNum(pct, 1)}%`;
}

// --- Mid prices on one time axis -------------------------------------------------

const MAX_POINTS = 1_500;

// The smallest chart interval that fits both runs' base intervals and keeps
// the longer run within MAX_POINTS.
export function chartInterval(baseline: SavedRun, other: SavedRun): number {
  const bases = [baseline.meta.base_interval_ns, other.meta.base_interval_ns];
  const horizon = Math.max(baseline.meta.horizon_ns, other.meta.horizon_ns);
  const usable = INTERVALS.map((iv) => iv.ns).filter((ns) => bases.every((base) => ns % base === 0));
  return usable.find((ns) => horizon / ns <= MAX_POINTS) ?? usable.at(-1) ?? Math.max(...bases);
}

export interface Point {
  t: number; // interval start, ns since sim start, as the candles
  price: number;
}

// Mid at the end of every interval, as display prices
export function midPoints({ mid, meta }: SavedRun, intervalNs: number): Point[] {
  const factor = Math.max(1, Math.round(intervalNs / meta.base_interval_ns));
  const out: Point[] = [];
  for (let start = 0; start < mid.length; start += factor) {
    const end = Math.min(start + factor, mid.length) - 1;
    out.push({ t: start * meta.base_interval_ns, price: mid[end] / meta.price_scale });
  }
  return out;
}
