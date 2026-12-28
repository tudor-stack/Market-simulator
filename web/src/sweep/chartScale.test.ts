import { describe, expect, it } from 'vitest';
import { labelEvery, niceTicks, trimDecimals } from './chartScale';

describe('niceTicks', () => {
  it('uses round steps that contain every value', () => {
    expect(niceTicks([0.12, 0.93])).toEqual([0, 0.2, 0.4, 0.6, 0.8, 1]);
    expect(niceTicks([-310, 1_450])).toEqual([-500, 0, 500, 1_000, 1_500]);
    for (const values of [[3.4, 3.41], [-5, -1], [1e6, 9e6], [0, 7e-5], [2, 2], [0], [-3, -3]]) {
      const ticks = niceTicks(values);
      expect(ticks[0]).toBeLessThanOrEqual(Math.min(...values));
      expect(ticks.at(-1)).toBeGreaterThanOrEqual(Math.max(...values));
      expect(ticks.length).toBeGreaterThan(1);
      expect(ticks.length).toBeLessThanOrEqual(8);
    }
  });
});

describe('trimDecimals', () => {
  it('drops decimals only when all of them are zero', () => {
    expect(trimDecimals(['0.00 bps', '2.00 bps'])).toEqual(['0 bps', '2 bps']);
    expect(trimDecimals(['32,000.00', '-500.00'])).toEqual(['32,000', '-500']);
    expect(trimDecimals(['20.0%', '22.5%'])).toEqual(['20.0%', '22.5%']);
    expect(trimDecimals(['0', '0.00005'])).toEqual(['0', '0.00005']);
    expect(trimDecimals(['1.05 ticks', '1.00 ticks'])).toEqual(['1.05 ticks', '1.00 ticks']);
  });
});

describe('labelEvery', () => {
  it('shows at most the wanted number of labels', () => {
    expect(labelEvery(5, 6)).toBe(1);
    expect(labelEvery(10, 6)).toBe(2);
  });
});
