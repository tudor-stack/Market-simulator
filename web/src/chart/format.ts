// The chart's time axis holds sim time in integer milliseconds since the
// start of the run. These helpers turn it back into readable labels.

export function nsToChartTime(ns: number): number {
  return Math.round(ns / 1e6);
}

export function formatSimTime(ms: number, withTenths: boolean): string {
  const totalSec = Math.floor(ms / 1000);
  const h = Math.floor(totalSec / 3600);
  const m = Math.floor((totalSec % 3600) / 60);
  const s = totalSec % 60;
  const time = `${h > 0 ? `${h}:${pad(m)}` : m}:${pad(s)}`;
  return withTenths ? `${time}.${Math.floor((ms % 1000) / 100)}` : time;
}

export function priceDecimals(priceScale: number): number {
  return Math.max(0, Math.round(Math.log10(priceScale)));
}

function pad(x: number): string {
  return String(x).padStart(2, '0');
}
