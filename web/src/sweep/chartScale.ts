// Axis for the sweep chart: round ticks that contain every value.

export function niceTicks(values: number[], target = 5): number[] {
  let min = Math.min(...values);
  let max = Math.max(...values);
  if (min === max) {
    const pad = Math.abs(min) * 0.1 || 1;
    [min, max] = [min - pad, max + pad];
  }
  const rough = (max - min) / target;
  const power = 10 ** Math.floor(Math.log10(rough));
  const step = [1, 2, 5, 10].map((m) => m * power).find((s) => s >= rough * 0.999)!;
  const first = Math.floor(min / step + 1e-9);
  const last = Math.ceil(max / step - 1e-9);
  // From integers, so ticks don't collect rounding errors
  return Array.from({ length: last - first + 1 }, (_, i) => Number(((first + i) * step).toPrecision(12)));
}

// "32,000.00" -> "32,000", when no label needs its decimals
export function trimDecimals(labels: string[]): string[] {
  const zeros = /\.0+(?!\d)/;
  return labels.every((l) => zeros.test(l)) ? labels.map((l) => l.replace(zeros, '')) : labels;
}

// Every k-th label, so that at most `max` are shown; the first one always is
export function labelEvery(count: number, max: number): number {
  return Math.max(1, Math.ceil(count / max));
}
