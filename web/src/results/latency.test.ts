import { describe, expect, it } from 'vitest';
import type { LatencyHistogram } from '../api/types';
import { fmtLatency, histogramLayout, isMeasured } from './latency';

const MICRO = '\u00b5';

const empty: LatencyHistogram = {
  p50: 0,
  p90: 0,
  p99: 0,
  p999: 0,
  max: 0,
  bucket_width_ns: 0,
  buckets: [],
};

const measured: LatencyHistogram = {
  p50: 150,
  p90: 300,
  p99: 900,
  p999: 2_000,
  max: 40_000,
  bucket_width_ns: 100,
  buckets: [0, 10, 40, 20, 5, 0, 0, 0, 0, 2],
};

describe('isMeasured', () => {
  it('needs at least one sample', () => {
    expect(isMeasured(empty)).toBe(false);
    expect(isMeasured({ ...empty, buckets: [0, 0, 0] })).toBe(false);
    expect(isMeasured(measured)).toBe(true);
  });
});

describe('fmtLatency', () => {
  it('formats measured values and dashes the rest', () => {
    expect(fmtLatency(measured, measured.p50)).toBe('150 ns');
    expect(fmtLatency(measured, measured.max)).toBe(`40.0 ${MICRO}s`);
    expect(fmtLatency(empty, 0)).toBe('-');
  });
});

describe('histogramLayout', () => {
  it('scales the tallest bucket to the full height', () => {
    const { bars } = histogramLayout(measured, 100, 50);
    expect(bars).toHaveLength(10);
    expect(bars[2].height).toBe(50);
    expect(bars[3].height).toBe(25);
    expect(bars[0].height).toBe(0);
    expect(bars[1].x).toBeCloseTo(10.5);
  });

  it('places latencies on the axis and clamps past the range', () => {
    const { xOf, rangeEnd } = histogramLayout(measured, 100, 50);
    expect(rangeEnd).toBe(1_000);
    expect(xOf(150)).toBe(15);
    expect(xOf(900)).toBe(90);
    expect(xOf(40_000)).toBe(100);
  });

  it('never produces NaN for an empty histogram', () => {
    const { bars, xOf, rangeEnd } = histogramLayout(empty, 100, 50);
    expect(bars).toHaveLength(0);
    expect(xOf(0)).toBe(0);
    expect(rangeEnd).toBe(0);
  });
});
