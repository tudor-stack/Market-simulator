// Small seeded RNG so the same seed always produces the same fake market.

export interface Rng {
  next(): number; // uniform in [0, 1)
  normal(): number; // standard normal
  int(min: number, max: number): number; // inclusive
}

export function createRng(seed: number): Rng {
  // mulberry32
  let state = seed >>> 0;
  const next = () => {
    state = (state + 0x6d2b79f5) >>> 0;
    let t = state;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };

  return {
    next,
    normal() {
      // Box-Muller
      const u = Math.max(next(), Number.EPSILON);
      return Math.sqrt(-2 * Math.log(u)) * Math.cos(2 * Math.PI * next());
    },
    int(min, max) {
      return min + Math.floor(next() * (max - min + 1));
    },
  };
}
