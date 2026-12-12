// Number formatting for the results panels. ASCII only on purpose: the
// micro sign is written as an escape so the file stays plain ASCII.

const MICRO = '\u00b5';

export function fmtInt(x: number): string {
  return Math.round(x).toLocaleString('en-US');
}

export function fmtNum(x: number, digits = 2): string {
  return x.toLocaleString('en-US', {
    minimumFractionDigits: digits,
    maximumFractionDigits: digits,
  });
}

export function fmtSigned(x: number, digits = 2): string {
  return `${x > 0 ? '+' : ''}${fmtNum(x, digits)}`;
}

export function fmtPct(fraction: number): string {
  return `${fmtNum(fraction * 100, 1)}%`;
}

// Picks ns, us, ms or s so the number stays short
export function fmtDuration(ns: number): string {
  if (ns < 1e3) return `${fmtInt(ns)} ns`;
  if (ns < 1e6) return `${fmtNum(ns / 1e3, 1)} ${MICRO}s`;
  if (ns < 1e9) return `${fmtNum(ns / 1e6, 1)} ms`;
  return `${fmtNum(ns / 1e9, 2)} s`;
}

export function fmtOrDash(x: number | null, fmt: (x: number) => string): string {
  return x === null ? '-' : fmt(x);
}
