import { describe, expect, it } from 'vitest';
import type { SimResult } from '../api/types';
import { imbalancePairs, measureImbalance, type Pair } from './imbalance';
import { generator, many } from './testRandom';

// Imbalance that lasts a while, as in a book, and a move that follows it with
// the given correlation. `busy` lets the size of the moves come in waves.
function pairs(n: number, seed: number, correlation: number, busy = false): Pair[] {
  const { normal } = generator(seed);
  let level = 0;
  let logVolatility = 0;
  return many(n, () => 0).map(() => {
    level = 0.7 * level + Math.sqrt(1 - 0.7 ** 2) * normal();
    logVolatility = 0.98 * logVolatility + 0.12 * normal();
    const move = correlation * level + Math.sqrt(1 - correlation ** 2) * normal();
    return { imbalance: Math.tanh(level / 2), move: (busy ? Math.exp(logVolatility) : 1) * move };
  });
}
const share = (verdict: string, make: (seed: number) => Pair[]) =>
  many(200, () => 0).filter((_, seed) => measureImbalance(make(seed))!.verdict === verdict).length / 200;

describe('measureImbalance', () => {
  it('sees a link that is there, and none where there is none', () => {
    for (const seed of [1, 2, 3, 4, 5]) {
      expect(measureImbalance(pairs(9_000, seed, 0.15))!.verdict, `seed ${seed}`).toBe('yes');
      expect(measureImbalance(pairs(9_000, seed, 0))!.verdict, `seed ${seed}`).toBe('no');
      // The price moves away from the longer queue
      expect(measureImbalance(pairs(9_000, seed, -0.15))!.verdict, `seed ${seed}`).toBe('no');
    }
  });

  it('rarely takes chance for a link, also when volatility changes', () => {
    expect(share('yes', (seed) => pairs(600, seed, 0))).toBeLessThan(0.02);
    expect(share('yes', (seed) => pairs(600, seed, 0, true))).toBeLessThan(0.02);
    expect(share('no', (seed) => pairs(9_000, seed, 0.1, true))).toBeLessThan(0.02);
  });

  it('says so when the run is too short', () => {
    expect(measureImbalance(pairs(300, 1, 0))!.verdict).toBe('unknown');
    expect(measureImbalance(pairs(99, 1, 0.5))).toBeNull();
  });

  it('has nothing to say when the price or the imbalance never changes', () => {
    const some = pairs(500, 1, 0.5);
    expect(measureImbalance(some.map((p) => ({ ...p, move: 0 })))).toBeNull();
    expect(measureImbalance(some.map((p) => ({ ...p, imbalance: 0 })))).toBeNull();
  });

  it('groups by imbalance and matches values worked out by hand', () => {
    // 20 pairs in each group, half of them moving 1 tick more, half 1 less
    const known = many(100, () => 0).map((_, i) => {
      const group = i % 5;
      return { imbalance: (group - 2) / 2, move: group + (i % 10 < 5 ? 1 : -1) };
    });
    const { levels, correlation } = measureImbalance(known)!;
    expect(levels.map((l) => l.imbalance)).toEqual([-1, -0.5, 0, 0.5, 1]);
    expect(levels.map((l) => l.move)).toEqual([0, 1, 2, 3, 4]);
    // Sample variance 20 / 19, standard error sqrt(1 / 19)
    for (const l of levels) expect(l.half).toBeCloseTo(1.96 / Math.sqrt(19), 10);
    // Variance of the moves 2 between groups and 1 within
    expect(correlation).toBeCloseTo(Math.sqrt(2 / 3), 10);
  });
});

describe('imbalancePairs', () => {
  const series = (mid: number[], imbalance: number[]) => ({ mid, imbalance }) as unknown as SimResult['series'];

  it('takes the imbalance before a move, never during it', () => {
    const s = series([10, 11, 13, 16, 20, 25, 31], [0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7]);
    expect(imbalancePairs(s, 2)).toEqual([
      { imbalance: 0.2, move: 5 },
      { imbalance: 0.4, move: 9 },
    ]);
  });

  it('leaves out moments without a price', () => {
    const s = series([0, 10, 12, 0, 9], [0, 0.5, -0.5, 0, 0]);
    expect(imbalancePairs(s, 1)).toEqual([{ imbalance: 0.5, move: 2 }]);
  });
});
