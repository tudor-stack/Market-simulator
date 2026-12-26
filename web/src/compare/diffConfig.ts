// What changed between two configs, in the words of the parameter schema.

import type { ApiSchema, ParamSpec, Population, SimConfig } from '../api/types';
import { getPath, join, kindSpec } from '../config/schema';
import { fmtDuration } from '../results/format';

export interface Change {
  path: string; // field path; populations are named by type, e.g. "populations[noise].count"
  label: string; // e.g. "Noise traders: Arrival rate"
  from: string | null; // formatted value; null = not in that config
  to: string | null;
}

const ARROW = '\u2192';

export function formatParam(spec: ParamSpec, value: unknown): string {
  const choice = spec.choices?.find((c) => c.value === value);
  if (choice) return choice.label;
  if (typeof value === 'boolean') return value ? 'on' : 'off';
  if (typeof value !== 'number') return String(value);
  if (spec.unit === 'ns') return fmtDuration(value);
  return spec.unit ? `${value} ${spec.unit}` : String(value);
}

function describeDistribution(schema: ApiSchema, spec: ParamSpec, value: unknown): string {
  const kind = getPath(value, 'kind') as string;
  const found = spec.family && kindSpec(schema, spec.family, kind);
  if (!found) return String(kind);
  const params = found.params.map((p) => `${p.label.toLowerCase()} ${formatParam(p, getPath(value, p.path))}`);
  return `${found.label} (${params.join(', ')})`;
}

function diffParams(
  schema: ApiSchema,
  specs: ParamSpec[],
  a: unknown,
  b: unknown,
  basePath: string,
  prefix: string,
  out: Change[],
) {
  for (const spec of specs) {
    const path = join(basePath, spec.path);
    const label = `${prefix}${spec.label}`;
    const from = getPath(a, spec.path);
    const to = getPath(b, spec.path);

    if (spec.type === 'distribution' && spec.family) {
      const kind = getPath(from, 'kind');
      if (kind === getPath(to, 'kind')) {
        const params = kindSpec(schema, spec.family, kind as string)?.params ?? [];
        diffParams(schema, params, from, to, path, `${label}, `, out);
      } else {
        // Another kind has other parameters: one change for the whole distribution
        out.push({
          path,
          label,
          from: describeDistribution(schema, spec, from),
          to: describeDistribution(schema, spec, to),
        });
      }
    } else if (from !== to) {
      out.push({ path, label, from: formatParam(spec, from), to: formatParam(spec, to) });
    }
  }
}

// Names list items by type ("noise", then "noise#2", ...), so adding or
// removing one population doesn't pair up unrelated ones by index.
export function keyByType<T extends { type: string }>(items: T[]): Map<string, T> {
  const seen = new Map<string, number>();
  const out = new Map<string, T>();
  for (const item of items) {
    const n = (seen.get(item.type) ?? 0) + 1;
    seen.set(item.type, n);
    out.set(n === 1 ? item.type : `${item.type}#${n}`, item);
  }
  return out;
}

// "noise" -> "Noise traders", "noise#2" -> "Noise traders 2"
export function populationLabel(schema: ApiSchema, key: string): string {
  const [type, n] = key.split('#');
  const label = schema.agents.find((a) => a.type === type)?.label ?? type;
  return n ? `${label} ${n}` : label;
}

const agents = (pop: Population) => `${pop.count} agents`;

export function diffConfigs(schema: ApiSchema, a: SimConfig, b: SimConfig): Change[] {
  const out: Change[] = [];
  diffParams(schema, schema.params, a, b, '', '', out);

  const popsA = keyByType(a.populations);
  const popsB = keyByType(b.populations);
  for (const key of new Set([...popsA.keys(), ...popsB.keys()])) {
    const from = popsA.get(key);
    const to = popsB.get(key);
    const path = `populations[${key}]`;
    const label = populationLabel(schema, key);
    if (!from || !to) {
      out.push({ path, label, from: from ? agents(from) : null, to: to ? agents(to) : null });
      continue;
    }
    diffParams(schema, schema.population, from, to, path, `${label}: `, out);
    const specs = schema.agents.find((s) => s.type === from.type)?.params ?? [];
    diffParams(schema, specs, from.params, to.params, join(path, 'params'), `${label}: `, out);
  }

  // Order matters: each agent's random numbers depend on its population's index
  const orderA = [...popsA.keys()].filter((k) => popsB.has(k));
  const orderB = [...popsB.keys()].filter((k) => popsA.has(k));
  if (orderA.join() !== orderB.join()) {
    const names = (order: string[]) => order.map((k) => populationLabel(schema, k)).join(', ');
    out.push({ path: 'populations', label: 'Population order', from: names(orderA), to: names(orderB) });
  }
  return out;
}

export function describeChange({ label, from, to }: Change): string {
  if (from === null) return `${label} added (${to})`;
  if (to === null) return `${label} removed`;
  return `${label} ${from} ${ARROW} ${to}`;
}

// One line for the run list; the full list is in the comparison
export function summarizeChanges(changes: Change[], max = 2): string {
  if (changes.length === 0) return 'Same config';
  const shown = changes.slice(0, max).map(describeChange).join('; ');
  return changes.length > max ? `${shown}; +${changes.length - max} more` : shown;
}
