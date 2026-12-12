import { describe, expect, it } from 'vitest';
import { formatSimTime, nsToChartTime, priceDecimals } from './format';

describe('formatSimTime', () => {
  it('formats minutes and seconds', () => {
    expect(formatSimTime(0, false)).toBe('0:00');
    expect(formatSimTime(61_000, false)).toBe('1:01');
  });

  it('adds hours past one hour', () => {
    expect(formatSimTime(3_723_000, false)).toBe('1:02:03');
  });

  it('adds tenths of a second when asked', () => {
    expect(formatSimTime(59_900, true)).toBe('0:59.9');
    expect(formatSimTime(5_400, true)).toBe('0:05.4');
  });
});

describe('nsToChartTime', () => {
  it('converts ns to whole milliseconds', () => {
    expect(nsToChartTime(100e6)).toBe(100);
    expect(nsToChartTime(60e9)).toBe(60_000);
  });
});

describe('priceDecimals', () => {
  it('derives decimals from the price scale', () => {
    expect(priceDecimals(1)).toBe(0);
    expect(priceDecimals(100)).toBe(2);
    expect(priceDecimals(10_000)).toBe(4);
  });
});
