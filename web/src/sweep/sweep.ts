// A parameter sweep: the same config over a range of one parameter, with the
// same seeds at every value.
// Building the configs, and reading a metric back from the results.

import type { AgentStats, ApiSchema, MarketQuality, ParamSpec, SimConfig } from '../api/types';
import { AGENTS, QUALITY, type Metric } from '../compare/compareRuns';
import { formatParam, keyByType, populationLabel } from '../compare/diffConfig';
import { getPath, join, kindSpec, setPath, validateConfig } from '../config/schema';

export const MIN_STEPS = 2;
export const MAX_STEPS = 10;
export const MAX_SEEDS = 10;
export const MAX_RUNS = 50;

// --- Parameters --------------------------------------------------------------------

export interface SweepParam {
  path: string; // e.g. "populations[1].params.quote_size"
  group: string; // "Rules", "Market makers"
  label: string; // "Taker fee"
  spec: ParamSpec;
}

const isNumeric = (spec: ParamSpec) => spec.type === 'int' || spec.type === 'float';

// Every numeric parameter `config` has, distributions included. Not the seed:
// the seeds are the same at every value, so only the parameter changes. Nor the
// settings without effect: every value would give the same market.
export function sweepParams(schema: ApiSchema, config: SimConfig): SweepParam[] {
  const out: SweepParam[] = [];
  const add = (specs: ParamSpec[], base: string, group: string, prefix = '') => {
    for (const spec of specs) {
      if (spec.no_effect_yet) continue;
      const path = join(base, spec.path);
      const label = `${prefix}${spec.label}`;
      if (spec.type === 'distribution' && spec.family) {
        const kind = getPath(config, join(path, 'kind')) as string;
        add(kindSpec(schema, spec.family, kind)?.params ?? [], path, group, `${label}, `);
      } else if (isNumeric(spec) && path !== 'seed') {
        out.push({ path, group, label, spec });
      }
    }
  };

  for (const g of schema.groups) add(schema.params.filter((p) => p.group === g.id), '', g.label);
  [...keyByType(config.populations)].forEach(([key, pop], i) => {
    const base = `populations[${i}]`;
    const group = populationLabel(schema, key);
    const [count, ...latencies] = schema.population;
    add([count], base, group);
    add(schema.agents.find((a) => a.type === pop.type)?.params ?? [], join(base, 'params'), group);
    add(latencies, base, group);
  });
  return out;
}

export const paramName = (p: SweepParam) => `${p.group}: ${p.label}`;

// --- Range ---------------------------------------------------------------------------

export interface Range {
  from: number;
  to: number;
  steps: number; // values, both ends included
  seeds: number; // runs per value
}

// Without the noise of binary fractions: 0.30000000000000004 -> 0.3
const tidy = (x: number) => Number(x.toPrecision(12));

// A first guess to edit: from half to twice the current value, within its limits
export function suggestRange({ spec, path }: SweepParam, config: SimConfig, steps: number, seeds: number): Range {
  const value = getPath(config, path) as number;
  const min = spec.min ?? -Infinity;
  const max = spec.max ?? Infinity;
  const clamp = (x: number) => Math.min(Math.max(x, min), max);
  const isInt = spec.type === 'int';

  let from = Number.isFinite(value) ? Math.min(value / 2, value * 2) : 0;
  let to = Number.isFinite(value) ? Math.max(value / 2, value * 2) : 0;
  if (isInt) [from, to] = [Math.floor(from), Math.ceil(to)];
  if (from === to) to = from + 1;
  // Enough room for a different whole number at every step
  if (isInt) to = Math.max(to, clamp(from) + steps - 1);
  return { from: tidy(clamp(from)), to: tidy(clamp(to)), steps, seeds };
}

// Evenly spaced, both ends included. Whole numbers are rounded, and a value is
// never repeated, so a narrow range gives fewer of them.
export function sweepValues(spec: ParamSpec, { from, to, steps }: Range): number[] {
  const values = Array.from({ length: steps }, (_, i) => {
    const x = from + ((to - from) * i) / (steps - 1);
    return spec.type === 'int' ? Math.round(x) : tidy(x);
  });
  return [...new Set(values)];
}

// The form's seed and the ones after it, the same at every value (common random
// numbers): a difference between two values is then not one of luck
export function sweepSeeds(seed: number, count: number): number[] {
  const left = Number.MAX_SAFE_INTEGER - seed; // after the largest seed, go on from 0
  return Array.from({ length: count }, (_, i) => (i <= left ? seed + i : i - left - 1));
}

export interface PlannedRun {
  value: number; // index in `values`
  seed: number; // index in `seeds`
  config: SimConfig;
}

export interface Sweep {
  param: SweepParam;
  values: number[];
  seeds: number[];
  runs: PlannedRun[]; // in the order they run
}

// The server keeps a run going for at least this long, so it can be watched:
// 0.1 s per simulated second, between 3 and 30 s. Long or busy runs take longer.
export function shortestTimeSec({ runs }: Sweep): number {
  return runs.reduce((s, { config }) => s + Math.min(Math.max(config.horizon_ns / 10e9, 3), 30), 0);
}

export interface RangeErrors {
  from?: string;
  to?: string;
  steps?: string;
  seeds?: string;
  other?: string; // not about one of the fields
}

export type SweepPlan = { ok: true; sweep: Sweep } | { ok: false; errors: RangeErrors };

export function planSweep(schema: ApiSchema, config: SimConfig, param: SweepParam, range: Range): SweepPlan {
  const { path, spec } = param;
  // The parameter itself may be invalid in the form: it is replaced
  const formErrors = Object.keys(validateConfig(schema, config)).filter((p) => p !== path);
  if (formErrors.length > 0) return { ok: false, errors: { other: 'Fix the highlighted fields first' } };

  const at = (value: number) => setPath(config, path, value);
  const errors: RangeErrors = {};
  for (const end of ['from', 'to'] as const) {
    const message = validateConfig(schema, at(range[end]))[path];
    if (message) errors[end] = message;
  }
  if (!errors.from && !errors.to && range.from >= range.to) errors.to = 'must be more than the start';
  const outside = (x: number, min: number, max: number) =>
    Number.isInteger(x) && x >= min && x <= max ? undefined : `must be between ${min} and ${max}`;
  const steps = outside(range.steps, MIN_STEPS, MAX_STEPS);
  const count = outside(range.seeds, 1, MAX_SEEDS);
  if (steps) errors.steps = steps;
  if (count) errors.seeds = count;
  if (Object.keys(errors).length > 0) return { ok: false, errors };

  // Values in between can still break a rule (a base candle of 150 ms), or make
  // another field invalid (no agents left)
  const values = sweepValues(spec, range);
  const configs = values.map(at);
  for (const [i, c] of configs.entries()) {
    const message = Object.values(validateConfig(schema, c))[0];
    if (message) return { ok: false, errors: { other: `At ${formatParam(spec, values[i])}: ${message}` } };
  }
  if (values.length * range.seeds > MAX_RUNS) {
    return {
      ok: false,
      errors: { seeds: `at most ${MAX_RUNS} runs: use up to ${Math.floor(MAX_RUNS / values.length)} here, or fewer values` },
    };
  }

  // One seed after another, so the whole range shows early and then gets firmer
  const seeds = sweepSeeds(config.seed, range.seeds);
  const runs = seeds.flatMap((seed, s) => configs.map((c, v) => ({ value: v, seed: s, config: { ...c, seed } })));
  return { ok: true, sweep: { param, values, seeds, runs } };
}

// --- Results --------------------------------------------------------------------------

export interface SweepRun {
  quality: MarketQuality | null; // null until the run has finished
  agents: AgentStats[] | null;
  error: string | null; // why the run failed
}

export interface SweepPoint {
  value: number;
  runs: SweepRun[]; // one per seed, in the order of the seeds
}

export interface SweepMetric {
  key: string; // "quality/Effective spread", "noise#2/P&L mean"
  group: string;
  label: string;
  format: (x: number) => string;
  formatDiff: (size: number) => string; // of a difference or an interval, without sign
  get: (run: SweepRun) => number | null; // null: no result, or no such agents in that run
}

// The metric at one value of the parameter, one entry per seed
export const perSeed = (metric: SweepMetric, point: SweepPoint) => point.runs.map(metric.get);

export function sweepMetrics(schema: ApiSchema, config: SimConfig): SweepMetric[] {
  const make = <T>(metric: Metric<T>, id: string, group: string, pick: (run: SweepRun) => T | null | undefined) => ({
    key: `${id}/${metric.label}`,
    group,
    label: metric.label,
    format: metric.format,
    formatDiff: metric.formatDiff ?? metric.format,
    get: (run: SweepRun) => {
      const source = pick(run);
      return source == null ? null : metric.get(source);
    },
  });
  return [
    ...QUALITY.map((m) => make(m, 'quality', 'Market quality', (run) => run.quality)),
    ...[...keyByType(config.populations).keys()].flatMap((key) =>
      AGENTS.map((m) =>
        make(m, key, populationLabel(schema, key), ({ agents }) => {
          const stats = agents && keyByType(agents).get(key);
          return stats && stats.count > 0 ? stats : null; // a sweep over the count can start at 0
        }),
      ),
    ),
  ];
}

// --- What is picked in the panel -------------------------------------------------------

export interface SweepSetup {
  path: string;
  range: Range | null; // null: suggested from the form's value
  metric: string;
}

// Agents don't react to fees, so a sweep over those would start with a flat line
export const defaultSetup: SweepSetup = {
  path: 'populations[1].params.half_spread_ticks',
  range: null,
  metric: 'quality/Realized spread',
};
