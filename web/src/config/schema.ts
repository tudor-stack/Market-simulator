// Working with SimConfig through the parameter schema: reading and writing
// fields by path, building the default config, and validation.

import type {
  ApiSchema,
  DistributionFamily,
  DistributionKindSpec,
  ParamSpec,
  Population,
  SimConfig,
} from '../api/types';

// Field path (as used by the API, e.g. "populations[1].params.quote_size") -> message.
export type ConfigErrors = Record<string, string>;

type Json = Record<string, unknown>;

// "populations[1].params.quote_size" -> ["populations", 1, "params", "quote_size"]
function keys(path: string): (string | number)[] {
  return path
    .split('.')
    .flatMap((part) => {
      const m = /^([^[]+)\[(\d+)\]$/.exec(part);
      return m ? [m[1], Number(m[2])] : [part];
    })
    .filter((k) => k !== '');
}

export function getPath(obj: unknown, path: string): unknown {
  let cur: unknown = obj;
  for (const k of keys(path)) {
    if (cur === null || typeof cur !== 'object') return undefined;
    cur = (cur as Json)[k as string];
  }
  return cur;
}

function setKeys(obj: unknown, [head, ...rest]: (string | number)[], value: unknown): unknown {
  if (head === undefined) return value;
  const child = obj !== null && typeof obj === 'object' ? (obj as Json)[head as string] : undefined;
  const next = setKeys(child, rest, value);
  if (Array.isArray(obj)) {
    const copy = [...obj];
    copy[head as number] = next;
    return copy;
  }
  return { ...(obj as Json), [head]: next };
}

// Returns a copy of `obj` with `path` set to `value`; untouched branches are shared.
export function setPath<T>(obj: T, path: string, value: unknown): T {
  return setKeys(obj, keys(path), value) as T;
}

export function join(base: string, path: string): string {
  return base === '' ? path : `${base}.${path}`;
}

// --- Defaults ------------------------------------------------------------------

export function kindSpec(
  schema: ApiSchema,
  family: DistributionFamily,
  kind: string,
): DistributionKindSpec | undefined {
  return schema.distributions[family].find((k) => k.kind === kind);
}

// A distribution of `kind` with every parameter at its default
export function defaultDistribution(schema: ApiSchema, family: DistributionFamily, kind: string): Json {
  const spec = kindSpec(schema, family, kind);
  const dist: Json = { kind };
  for (const p of spec?.params ?? []) dist[p.path] = p.default;
  return dist;
}

export function defaultPopulation(schema: ApiSchema, type: Population['type']): Population {
  const agent = schema.agents.find((a) => a.type === type);
  if (!agent) throw new Error(`unknown agent type ${type}`);
  return structuredClone(agent.default);
}

// The config the form starts from: every default in the schema
export function configFromSchema(schema: ApiSchema): SimConfig {
  let config = {} as SimConfig;
  for (const p of schema.params) config = setPath(config, p.path, p.default);
  return { ...config, populations: schema.agents.map((a) => structuredClone(a.default)) };
}

// --- Validation ----------------------------------------------------------------

export function checkParam(spec: ParamSpec, value: unknown, siblings?: unknown): string | null {
  switch (spec.type) {
    case 'bool':
      return typeof value === 'boolean' ? null : 'must be true or false';
    case 'enum':
      return spec.choices?.some((c) => c.value === value) ? null : 'pick one of the options';
    case 'distribution':
      return null; // checked kind by kind
    default: {
      if (typeof value !== 'number' || !Number.isFinite(value)) return 'enter a number';
      if (spec.type === 'int' && !Number.isInteger(value)) return 'must be a whole number';
      const min = spec.min_from !== undefined ? (getPath(siblings, spec.min_from) as number) : spec.min;
      const { max } = spec;
      if (min !== undefined && max !== undefined && (value < min || value > max)) {
        return `must be between ${min} and ${max}`;
      }
      if (min !== undefined && value < min) return `must be at least ${min}`;
      if (max !== undefined && value > max) return `must be at most ${max}`;
      return null;
    }
  }
}

function validateDistribution(
  schema: ApiSchema,
  family: DistributionFamily,
  value: unknown,
  path: string,
  errors: ConfigErrors,
) {
  const kind = getPath(value, 'kind');
  const spec = typeof kind === 'string' ? kindSpec(schema, family, kind) : undefined;
  if (!spec) {
    errors[join(path, 'kind')] = 'pick one of the options';
    return;
  }
  for (const p of spec.params) {
    const message = checkParam(p, getPath(value, p.path), value);
    if (message) errors[join(path, p.path)] = message;
  }
}

function validateParams(
  schema: ApiSchema,
  specs: ParamSpec[],
  obj: unknown,
  base: string,
  errors: ConfigErrors,
) {
  for (const spec of specs) {
    const path = join(base, spec.path);
    const value = getPath(obj, spec.path);
    if (spec.type === 'distribution' && spec.family) {
      validateDistribution(schema, spec.family, value, path, errors);
    } else {
      const message = checkParam(spec, value, obj);
      if (message) errors[path] = message;
    }
  }
}

// Same field paths as the server's validation errors
export function validateConfig(schema: ApiSchema, config: SimConfig): ConfigErrors {
  const errors: ConfigErrors = {};
  validateParams(schema, schema.params, config, '', errors);

  if (!errors.burn_in_ns && config.burn_in_ns > config.horizon_ns / 2) {
    errors.burn_in_ns = 'must be at most half the duration';
  }

  // The base candle can't be longer than the run, and must be a multiple of 100 ms
  if (!errors.base_interval_ns && config.base_interval_ns > config.horizon_ns) {
    errors.base_interval_ns = 'must be at most the duration';
  } else if (!errors.base_interval_ns && config.base_interval_ns % 100e6 !== 0) {
    errors.base_interval_ns = 'must be a multiple of 100 ms';
  }

  config.populations.forEach((pop, i) => {
    const base = `populations[${i}]`;
    validateParams(schema, schema.population, pop, base, errors);
    const agent = schema.agents.find((a) => a.type === pop.type);
    if (agent) validateParams(schema, agent.params, pop.params, join(base, 'params'), errors);
  });
  if (config.populations.every((p) => p.count === 0)) errors.populations = 'add at least one agent';
  return errors;
}

// What gets submitted: populations with zero agents are left out.
export function toRunConfig(config: SimConfig): SimConfig {
  return { ...config, populations: config.populations.filter((p) => p.count > 0) };
}
