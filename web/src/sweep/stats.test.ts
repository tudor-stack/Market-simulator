import { describe, expect, it } from 'vitest';
import { estimate, isClear, pairedDifference } from './stats';

describe('estimate', () => {
  it('matches values worked out by hand', () => {
    // mean 5, deviations -3 -1 1 3: variance 20 / 3, standard error sqrt(5 / 3) = 1.29099
    expect(estimate([2, 4, 6, 8])).toEqual({ mean: 5, half: expect.closeTo(3.1824 * 1.29099, 4), n: 4 });
    // two values: half the distance is the standard error
    expect(estimate([1, 3])).toEqual({ mean: 2, half: expect.closeTo(12.7062, 4), n: 2 });
  });

  it('has no interval for one value, and nothing for none', () => {
    expect(estimate([7])).toEqual({ mean: 7, half: null, n: 1 });
    expect(estimate([])).toBeNull();
  });

  it('contains the true mean 95% of the time, for every number of seeds', () => {
    let a = 1;
    const uniform = () => {
      a = (a + 0x6d2b79f5) | 0;
      let t = Math.imul(a ^ (a >>> 15), 1 | a);
      t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
      return ((t ^ (t >>> 14)) >>> 0) / 2 ** 32;
    };
    const normal = () => Math.sqrt(-2 * Math.log(1 - uniform())) * Math.cos(2 * Math.PI * uniform());
    for (let n = 2; n <= 10; n++) {
      let hits = 0;
      for (let i = 0; i < 4_000; i++) {
        const e = estimate(Array.from({ length: n }, () => 3 + 2 * normal()))!;
        if (Math.abs(e.mean - 3) <= e.half!) hits++;
      }
      expect(hits / 4_000, `${n} seeds`).toBeGreaterThan(0.935);
      expect(hits / 4_000, `${n} seeds`).toBeLessThan(0.965);
    }
  });
});

describe('pairedDifference', () => {
  it('compares seed by seed, so what the seeds share cancels', () => {
    const base = [10, 50, 90];
    const values = [11, 52, 93];
    // differences 1 2 3: mean 2, standard error 1 / sqrt(3)
    const d = pairedDifference(values, base)!;
    expect(d).toEqual({ mean: 2, half: expect.closeTo(4.3027 / Math.sqrt(3), 4), n: 3 });
    expect(estimate(values)!.half! + estimate(base)!.half!).toBeGreaterThan(50 * d.half!);
  });

  it('uses only the seeds that both have', () => {
    expect(pairedDifference([5, null, 7], [1, 2, null])).toEqual({ mean: 4, half: null, n: 1 });
    expect(pairedDifference([5], [])).toBeNull();
  });
});

describe('isClear', () => {
  it('needs an interval that leaves out zero', () => {
    expect(isClear({ mean: 2, half: 1, n: 5 })).toBe(true);
    expect(isClear({ mean: -2, half: 1, n: 5 })).toBe(true);
    expect(isClear({ mean: 1, half: 2, n: 5 })).toBe(false);
    expect(isClear({ mean: 1, half: null, n: 1 })).toBe(false);
    expect(isClear(null)).toBe(false);
  });
});
