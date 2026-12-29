import { describe, expect, it } from 'vitest';
import {
  autocorrelation,
  autocorrelationErrors,
  excessKurtosis,
  logReturns,
  measureRealism,
  returnIntervals,
  suggestInterval,
  tickKurtosis,
  type Realism,
} from './realism';

// Seeded, so a test never fails by chance (mulberry32)
function generator(seed: number) {
  let a = seed;
  const uniform = () => {
    a = (a + 0x6d2b79f5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 2 ** 32;
  };
  const normal = () => Math.sqrt(-2 * Math.log(1 - uniform())) * Math.cos(2 * Math.PI * uniform());
  return { normal };
}
const many = (n: number, f: () => number) => Array.from({ length: n }, f);

// Series with a known answer
const series = {
  normal: (n: number, seed: number) => many(n, generator(seed).normal),
  // Student t with 5 degrees of freedom: excess kurtosis 6, independent
  fatTailed: (n: number, seed: number) => {
    const { normal } = generator(seed);
    return many(n, () => normal() / Math.sqrt(many(5, normal).reduce((s, x) => s + x * x, 0) / 5));
  },
  // GARCH(1, 1): each return's volatility follows the size of the last ones
  clustered: (n: number, seed: number) => {
    const { normal } = generator(seed);
    let variance = 1;
    return many(n, () => {
      const r = Math.sqrt(variance) * normal();
      variance = 0.05 + 0.12 * r * r + 0.83 * variance;
      return r;
    });
  },
  // A move spreads over the next returns: AR(1)
  trending: (n: number, seed: number) => {
    const { normal } = generator(seed);
    let r = 0;
    return many(n, () => (r = 0.3 * r + normal()));
  },
  // Normal returns of a fraction of a tick, rounded
  ticks: (sigma: number) => (n: number, seed: number) => {
    const { normal } = generator(seed);
    return many(n, () => Math.round(sigma * normal()) + 0); // + 0: no negative zero
  },
};

const verdicts = (r: Realism | null) => r && [r.fatTails.verdict, r.unpredictable.verdict, r.clustering.verdict];
const SEEDS = [1, 2, 3, 4, 5];

describe('measureRealism', () => {
  it.each([
    ['independent normal', series.normal, ['no', 'yes', 'no']],
    ['fat-tailed', series.fatTailed, ['yes', 'yes', 'no']],
    ['trending', series.trending, ['no', 'no', 'no']],
  ])('knows a series that is %s', (_, make, expected) => {
    for (const seed of SEEDS) expect(verdicts(measureRealism(make(6_000, seed))), `seed ${seed}`).toEqual(expected);
  });

  it('knows a series with clustered volatility, which also has fat tails', () => {
    for (const seed of SEEDS) {
      expect(verdicts(measureRealism(series.clustered(20_000, seed))), `seed ${seed}`).toEqual(['yes', 'yes', 'yes']);
    }
  });

  it('does not take changing volatility for a pattern in the returns', () => {
    // Lengths of real runs: 10 min and 1 h of 1 s returns
    for (const n of [600, 3_600]) {
      const found = Array.from({ length: 100 }, (_, seed) => measureRealism(series.clustered(n, seed))!);
      expect(found.filter((r) => r.unpredictable.verdict === 'no').length, `n ${n}`).toBeLessThanOrEqual(4);
    }
  });

  it('does not take the tick size for fat tails', () => {
    for (const seed of SEEDS) {
      const r = measureRealism(series.ticks(0.3)(6_000, seed))!;
      expect(r.zeros).toBeGreaterThan(0.85);
      expect(r.fatTails.kurtosis).toBeGreaterThan(5); // looks extreme
      expect(r.fatTails.verdict).not.toBe('yes');
    }
  });

  it('says so when the run is too short, instead of guessing', () => {
    for (const seed of SEEDS) {
      const r = measureRealism(series.normal(150, seed))!;
      expect(r.unpredictable.verdict).toBe('unknown');
      expect(r.clustering.verdict).toBe('unknown');
      expect(r.fatTails.verdict).not.toBe('yes');
    }
    expect(measureRealism(series.normal(99, 1))).toBeNull();
  });

  it('has nothing to say about a price that never moves', () => {
    expect(measureRealism(many(1_000, () => 0))).toBeNull();
  });
});

describe('autocorrelation', () => {
  it('matches values worked out by hand', () => {
    // mean 2.5, deviations -1.5 -0.5 0.5 1.5, sum of squares 5
    expect(autocorrelation([1, 2, 3, 4], 3)).toEqual([0.25, -0.3, -0.45].map((x) => expect.closeTo(x, 12)));
  });

  it('decays like the process that made it', () => {
    const acf = autocorrelation(series.trending(50_000, 1), 3);
    [0.3, 0.09, 0.027].forEach((x, i) => expect(acf[i]).toBeCloseTo(x, 1.5));
  });
});

describe('autocorrelationErrors', () => {
  it('matches the spread over many series, also when volatility changes', () => {
    for (const make of [series.normal, series.clustered]) {
      const runs = Array.from({ length: 300 }, (_, seed) => make(2_000, seed));
      const lag1 = runs.map((r) => autocorrelation(r, 1)[0]);
      const spread = Math.sqrt(lag1.reduce((s, x) => s + x * x, 0) / lag1.length);
      const predicted = runs.reduce((s, r) => s + autocorrelationErrors(r, 1)[0], 0) / runs.length;
      expect(predicted / spread).toBeGreaterThan(0.85);
      expect(predicted / spread).toBeLessThan(1.15);
    }
  });
});

describe('excessKurtosis', () => {
  it('is known for simple distributions', () => {
    expect(excessKurtosis([-1, 1, -1, 1])).toBeCloseTo(-2, 12);
    expect(excessKurtosis(series.normal(50_000, 1))).toBeCloseTo(0, 0.7);
  });
});

describe('tickKurtosis', () => {
  it('is that of the normal when no return is zero', () => {
    expect(tickKurtosis(0, 600)).toEqual({ value: 0, error: Math.sqrt(24 / 600) });
    expect(tickKurtosis(1e-3, 600).value).toBeCloseTo(0, 3);
  });

  it('matches simulated rounding, and so does its error', () => {
    for (const sigma of [0.3, 0.6, 1, 3]) {
      const samples = Array.from({ length: 200 }, (_, seed) => series.ticks(sigma)(1_000, seed));
      const kurtosis = samples.map(excessKurtosis);
      const mean = kurtosis.reduce((a, b) => a + b, 0) / kurtosis.length;
      const spread = Math.sqrt(kurtosis.reduce((s, k) => s + (k - mean) ** 2, 0) / kurtosis.length);
      const zeros = samples.flat().filter((x) => x === 0).length / 200_000;
      const predicted = tickKurtosis(zeros, 1_000);
      expect(Math.abs(mean - predicted.value), `sigma ${sigma}`).toBeLessThan(0.3 * spread + 0.02);
      expect(predicted.error / spread, `sigma ${sigma}`).toBeGreaterThan(0.75);
      expect(predicted.error / spread, `sigma ${sigma}`).toBeLessThan(1.33);
    }
  });
});

describe('returns', () => {
  it('uses the mid at the end of each interval', () => {
    const mid = [9, 100, 9, 200, 9, 400, 9];
    expect(logReturns(mid, 2)).toEqual([Math.log(2), Math.log(2)]);
    expect(logReturns(mid.slice(0, 3), 2)).toEqual([]);
    expect(logReturns([0, 100, 200], 1)).toEqual([Math.log(2)]);
  });

  it('offers the intervals the run can give', () => {
    expect(returnIntervals(100e6).map((iv) => iv.label)).toEqual(['100ms', '1s', '5s']);
    expect(returnIntervals(500e6).map((iv) => iv.label)).toEqual(['1s', '5s']);
    expect(returnIntervals(10e9)).toEqual([{ label: 'Base', ns: 10e9 }]);
  });

  it('suggests the longest interval that leaves enough returns', () => {
    const intervals = returnIntervals(100e6);
    expect(suggestInterval(intervals, 60e9).label).toBe('100ms');
    expect(suggestInterval(intervals, 600e9).label).toBe('1s');
    expect(suggestInterval(intervals, 3600e9).label).toBe('5s');
    expect(suggestInterval(intervals.slice(1), 60e9).label).toBe('1s');
  });
});
