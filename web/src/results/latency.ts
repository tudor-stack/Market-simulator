import type { LatencyHistogram } from '../api/types';
import { fmtDuration } from './format';

// A histogram with no samples: the run hasn't finished, or that command type
// never reached the book (no modifies yet).
export function isMeasured(h: LatencyHistogram): boolean {
  return h.buckets.some((count) => count > 0);
}

// One cell of the percentile table: '-' when there is nothing to show
export function fmtLatency(h: LatencyHistogram, ns: number): string {
  return isMeasured(h) ? fmtDuration(ns) : '-';
}

export interface Bar {
  x: number;
  width: number;
  height: number;
}

// Bars of the overall histogram in a width x height box, tallest bucket full
// height, and where a latency value falls on the x axis (clamped to the box).
export function histogramLayout(h: LatencyHistogram, width: number, height: number) {
  const max = Math.max(1, ...h.buckets);
  const barWidth = width / Math.max(1, h.buckets.length);
  const bars: Bar[] = h.buckets.map((count, i) => ({
    x: i * barWidth + 0.5,
    width: Math.max(0.5, barWidth - 1),
    height: (count / max) * height,
  }));
  const xOf = (ns: number) =>
    h.bucket_width_ns > 0 ? Math.min(width, (ns / h.bucket_width_ns) * barWidth) : 0;
  return { bars, xOf, rangeEnd: h.buckets.length * h.bucket_width_ns };
}
