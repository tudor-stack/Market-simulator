// Saving a config as JSON and reading it back. The file is the request body
// of POST /api/simulations, so it also works with curl.

import type { ApiSchema, ParamSpec, Population, SimConfig } from '../api/types';
import { configFromSchema, getPath, join, kindSpec, setPath } from './schema';

export const CONFIG_FILE_NAME = 'market-simulator-config.json';

export function configToJson(config: SimConfig): string {
  return `${JSON.stringify(config, null, 2)}\n`;
}

export type ImportResult =
  | { ok: false; error: string } // nothing usable: the form stays as it is
  | {
      ok: true;
      config: SimConfig; // values may still be invalid: validateConfig marks them
      missing: string[]; // not in the file, filled with the default
      unknown: string[]; // in the file, but not parameters
    };

// Files saved before a field existed keep the market they had, even where the
// default is now something else. The API does the same.
const BEFORE_IT_EXISTED: Record<string, number> = { 'fundamental.volatility_variation': 0 };

const isObject = (x: unknown): x is Record<string, unknown> =>
  typeof x === 'object' && x !== null && !Array.isArray(x);

export function configFromJson(schema: ApiSchema, text: string): ImportResult {
  let data: unknown;
  try {
    data = JSON.parse(text);
  } catch {
    return { ok: false, error: 'The file is not valid JSON' };
  }
  if (!isObject(data)) return { ok: false, error: 'The file does not contain a config' };
  if (!Array.isArray(data.populations)) {
    return { ok: false, error: 'populations: must be a list of agent populations' };
  }

  const missing: string[] = [];
  let config = fill(schema, schema.params, data, configFromSchema(schema), '', missing);

  const populations: Population[] = [];
  for (const [i, value] of (data.populations as unknown[]).entries()) {
    const path = `populations[${i}]`;
    const agent = schema.agents.find((a) => a.type === getPath(value, 'type'));
    if (!agent) {
      const types = schema.agents.map((a) => a.type).join(', ');
      return { ok: false, error: `${path}.type: must be one of ${types}` };
    }
    const pop = fill(schema, schema.population, value, structuredClone(agent.default), path, missing);
    const params = fill(schema, agent.params, getPath(value, 'params'), pop.params, join(path, 'params'), missing);
    populations.push({ ...pop, params } as Population);
  }
  config = { ...config, populations };

  const unknown = leafPaths(data).filter((path) => getPath(config, path) === undefined);
  return { ok: true, config, missing, unknown };
}

// `defaults` with every parameter that `source` has taken from there. Values
// are copied even when invalid, so the form can show them with their error.
function fill<T>(
  schema: ApiSchema,
  specs: ParamSpec[],
  source: unknown,
  defaults: T,
  base: string,
  missing: string[],
): T {
  let out = defaults;
  for (const spec of specs) {
    const path = join(base, spec.path);
    const value = getPath(source, spec.path);
    if (value === undefined && path in BEFORE_IT_EXISTED) {
      out = setPath(out, spec.path, BEFORE_IT_EXISTED[path]);
    } else if (value === undefined) {
      missing.push(path);
    } else if (spec.type === 'distribution' && spec.family) {
      const kind = String(getPath(value, 'kind') ?? 'missing');
      const params = kindSpec(schema, spec.family, kind)?.params ?? [];
      const initial = Object.fromEntries([['kind', kind], ...params.map((p) => [p.path, p.default])]);
      out = setPath(out, spec.path, fill(schema, params, value, initial, path, missing));
    } else {
      out = setPath(out, spec.path, value);
    }
  }
  return out;
}

// Paths of every value in the file: "rules.taker_fee_bps", "populations[0].count"
function leafPaths(value: unknown, base = ''): string[] {
  if (Array.isArray(value)) return value.flatMap((v, i) => leafPaths(v, `${base}[${i}]`));
  if (isObject(value)) return Object.entries(value).flatMap(([k, v]) => leafPaths(v, join(base, k)));
  return [base];
}

// Short enough for one line under the buttons
export function listPaths(paths: string[], max = 3): string {
  const shown = paths.slice(0, max).join(', ');
  return paths.length > max ? `${shown} and ${paths.length - max} more` : shown;
}
