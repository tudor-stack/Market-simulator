import { describe, expect, it } from 'vitest';
import { fmtDuration, fmtInt, fmtNum, fmtOrDash, fmtPct, fmtSigned } from './format';

const MICRO = '\u00b5';

describe('fmtInt', () => {
  it('rounds and groups thousands', () => {
    expect(fmtInt(1234567.6)).toBe('1,234,568');
    expect(fmtInt(-45.4)).toBe('-45');
    expect(fmtInt(0)).toBe('0');
  });
});

describe('fmtNum', () => {
  it('uses two decimals by default', () => {
    expect(fmtNum(2.5)).toBe('2.50');
    expect(fmtNum(1234.567)).toBe('1,234.57');
  });

  it('uses the requested number of decimals', () => {
    expect(fmtNum(0.0002, 5)).toBe('0.00020');
    expect(fmtNum(3.14159, 0)).toBe('3');
  });
});

describe('fmtSigned', () => {
  it('adds a plus sign to positive values only', () => {
    expect(fmtSigned(12.3)).toBe('+12.30');
    expect(fmtSigned(-12.3)).toBe('-12.30');
    expect(fmtSigned(0)).toBe('0.00');
  });
});

describe('fmtPct', () => {
  it('turns a fraction into a percentage with one decimal', () => {
    expect(fmtPct(0.42)).toBe('42.0%');
    expect(fmtPct(1)).toBe('100.0%');
    expect(fmtPct(0.0005)).toBe('0.1%');
  });
});

describe('fmtDuration', () => {
  it('picks ns, us, ms or s by magnitude', () => {
    expect(fmtDuration(60)).toBe('60 ns');
    expect(fmtDuration(1_500)).toBe(`1.5 ${MICRO}s`);
    expect(fmtDuration(85_000_000)).toBe('85.0 ms');
    expect(fmtDuration(2_500_000_000)).toBe('2.50 s');
  });

  it('switches unit exactly at each power of 1000', () => {
    expect(fmtDuration(999)).toBe('999 ns');
    expect(fmtDuration(1_000)).toBe(`1.0 ${MICRO}s`);
    expect(fmtDuration(1_000_000)).toBe('1.0 ms');
    expect(fmtDuration(1_000_000_000)).toBe('1.00 s');
  });
});

describe('fmtOrDash', () => {
  it('shows a dash for missing values', () => {
    expect(fmtOrDash(null, fmtInt)).toBe('-');
  });

  it('formats present values, including zero', () => {
    expect(fmtOrDash(1234, fmtInt)).toBe('1,234');
    expect(fmtOrDash(0, fmtInt)).toBe('0');
  });
});
