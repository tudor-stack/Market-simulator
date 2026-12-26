// Finished runs kept for comparison, for as long as the page is open.

import type { AgentStats, ApiSchema, MarketQuality, ResultMeta, SimConfig, SimResult } from '../api/types';
import { diffConfigs, type Change } from './diffConfig';

export const MAX_RUNS = 5;

// Only what the comparison shows: a 24 h result has 864,000 buckets in each
// of its 13 columns, too much to keep five times over.
export interface SavedRun {
  id: number; // 1, 2, 3... in the order the runs finished
  config: SimConfig;
  changes: Change[] | null; // against the run before it; null for the first
  meta: ResultMeta;
  mid: number[]; // ticks, one per base bucket
  quality: MarketQuality;
  agents: AgentStats[];
}

export interface RunHistory {
  runs: SavedRun[]; // oldest first, at most MAX_RUNS
  baselineId: number | null;
  otherId: number | null; // equal to baselineId while there is only one run
}

export const emptyHistory: RunHistory = { runs: [], baselineId: null, otherId: null };

// The new run becomes the one compared; the baseline stays put, so changing
// one thing after another always compares against the same run.
export function addRun(history: RunHistory, schema: ApiSchema, config: SimConfig, result: SimResult): RunHistory {
  if (!result.market_quality || !result.agents) return history; // not complete
  const last = history.runs.at(-1);
  const run: SavedRun = {
    id: (last?.id ?? 0) + 1,
    config,
    changes: last ? diffConfigs(schema, last.config, config) : null,
    meta: result.meta,
    mid: result.series.mid,
    quality: result.market_quality,
    agents: result.agents,
  };
  const runs = [...history.runs, run].slice(-MAX_RUNS);
  const keepBaseline = runs.some((r) => r.id === history.baselineId);
  return {
    runs,
    baselineId: keepBaseline ? history.baselineId : runs[0].id,
    otherId: run.id,
  };
}

// Picking the run that already has the other role swaps the two.
export function pickBaseline(history: RunHistory, id: number): RunHistory {
  const otherId = id === history.otherId ? history.baselineId : history.otherId;
  return { ...history, baselineId: id, otherId };
}

export function pickOther(history: RunHistory, id: number): RunHistory {
  const baselineId = id === history.baselineId ? history.otherId : history.baselineId;
  return { ...history, otherId: id, baselineId };
}

// The two picked runs, or null while there is nothing to compare
export function pickedRuns(history: RunHistory): { baseline: SavedRun; other: SavedRun } | null {
  const baseline = history.runs.find((r) => r.id === history.baselineId);
  const other = history.runs.find((r) => r.id === history.otherId);
  return baseline && other && baseline !== other ? { baseline, other } : null;
}
