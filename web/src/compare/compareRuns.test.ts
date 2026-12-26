import { describe, expect, it } from 'vitest';
import type { SimConfig } from '../api/types';
import { setPath } from '../config/schema';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import { chartInterval, compareRuns, fmtDiff, fmtRelative, fmtValue, midPoints, type Row } from './compareRuns';
import { addRun, emptyHistory, type SavedRun } from './history';
import { finishedResult } from './testRuns';

const saved = (config: SimConfig = defaultConfig): SavedRun =>
  addRun(emptyHistory, schema, config, finishedResult(config)).runs[0];

const base = saved();

function find(other: SavedRun, group: string, label: string): Row {
  const row = compareRuns(schema, base, other)
    .find((g) => g.label === group)
    ?.rows.find((r) => r.label === label);
  if (!row) throw new Error(`no row ${group} / ${label}`);
  return row;
}

describe('compareRuns', () => {
  it('gives no differences for identical runs', () => {
    for (const row of compareRuns(schema, base, saved()).flatMap((g) => g.rows)) {
      expect(row.diff).toBe(0);
      expect(fmtDiff(row)).toBe('0');
      expect(fmtRelative(row)).toBe('');
    }
  });

  it('subtracts the baseline from the compared run', () => {
    const quality = { ...base.quality, effective_spread_bps: 3, realized_spread_bps: 1 };
    const a = { ...base, quality: { ...quality, effective_spread_bps: 2 } };
    const b = { ...base, quality };
    const rows = compareRuns(schema, a, b)[0].rows;
    const effective = rows.find((r) => r.label === 'Effective spread')!;
    expect(effective).toMatchObject({ baseline: 2, other: 3, diff: 1 });
    expect(fmtDiff(effective)).toBe('+1.00 bps');
    expect(fmtRelative(effective)).toBe('+50.0%');
    // Effective - realized: 1 -> 2
    expect(rows.find((r) => r.label === 'Adverse selection')).toMatchObject({ baseline: 1, other: 2 });
  });

  it('keeps the unit of negative duration differences', () => {
    const faster = { ...base, quality: { ...base.quality, median_time_to_fill_ns: 45_000_000 } };
    const row = find(faster, 'Market quality', 'Median time to fill');
    expect(fmtDiff(row)).toBe('-40.0 ms');
    expect(fmtRelative(row)).toBe('-47.1%');
  });

  it('shows fill ratio differences in percentage points', () => {
    const more = { ...base, quality: { ...base.quality, fill_ratio: base.quality.fill_ratio + 0.02 } };
    expect(fmtDiff(find(more, 'Market quality', 'Fill ratio'))).toBe('+2.0 pp');
  });

  it('shows small volatility differences', () => {
    const vol = (x: number) => ({ ...base, quality: { ...base.quality, realized_volatility: x } });
    const row = compareRuns(schema, vol(0.000041), vol(0.000042))[0].rows.find(
      (r) => r.label === 'Realized volatility',
    )!;
    expect(fmtValue(row, row.baseline)).toBe('0.000041');
    expect(fmtDiff(row)).toBe('+0.000001');
    expect(fmtRelative(row)).toBe('+2.4%');
  });

  it('leaves the percentage out when the difference rounds to zero', () => {
    const close = { ...base, quality: { ...base.quality, realized_spread_bps: base.quality.realized_spread_bps + 0.004 } };
    const row = find(close, 'Market quality', 'Realized spread');
    expect([fmtDiff(row), fmtRelative(row)]).toEqual(['0', '']);
  });

  it('gives no percentage when the sign flips', () => {
    const flip = (pnl: number) => ({
      ...base,
      agents: base.agents.map((a) => (a.type === 'noise' ? { ...a, pnl_mean: pnl } : a)),
    });
    const row = compareRuns(schema, flip(-100), flip(50))[1].rows[0];
    expect(row).toMatchObject({ label: 'P&L mean', baseline: -100, other: 50, diff: 150 });
    expect(fmtDiff(row)).toBe('+150.00');
    expect(fmtRelative(row)).toBe('');
    // A smaller loss is an increase
    expect(fmtRelative(compareRuns(schema, flip(-100), flip(-50))[1].rows[0])).toBe('+50.0%');
  });

  it('pairs agents by type and shows a dash for a missing population', () => {
    const without = saved({ ...defaultConfig, populations: defaultConfig.populations.slice(1) });
    const row = find(without, 'Noise traders', 'Volume');
    expect(row.other).toBeNull();
    expect(fmtValue(row, row.other)).toBe('-');
    expect(fmtDiff(row)).toBe('-');
    expect(find(without, 'Market makers', 'Fees').diff).toBe(0);
  });
});

describe('mid price chart', () => {
  it('keeps the base candle for short runs and widens it for long ones', () => {
    expect(chartInterval(base, base)).toBe(100e6);
    const day = { ...base, meta: { ...base.meta, horizon_ns: 86_400e9 } };
    expect(chartInterval(base, day)).toBe(60e9);
    const coarse = { ...base, meta: { ...base.meta, base_interval_ns: 1e9 } };
    expect(chartInterval(base, coarse)).toBe(1e9);
  });

  it('takes the mid at the end of each interval, as a price', () => {
    const run = { ...base, mid: [10_000, 10_010, 10_020, 10_030, 10_040] };
    expect(midPoints(run, 200e6)).toEqual([
      { t: 0, price: 100.1 },
      { t: 200e6, price: 100.3 },
      { t: 400e6, price: 100.4 },
    ]);
  });

  it('puts runs with different base candles on the same times', () => {
    const other = saved(setPath(defaultConfig, 'base_interval_ns', 1e9));
    const t = (run: SavedRun) => midPoints(run, 1e9).map((p) => p.t);
    expect(t(base)).toEqual(t(other));
  });
});
