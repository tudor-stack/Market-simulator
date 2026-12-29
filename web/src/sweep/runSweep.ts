// Runs the configs of a sweep through the API, one after another.

import { ApiError, cancelSimulation, getResult, getStatus, submitSimulation } from '../api/client';
import type { SimConfig, SimResult } from '../api/types';
import type { Sweep, SweepPoint, SweepRun } from './sweep';

const POLL_MS = 500; // status polling, as in the README

export interface SweepProgress {
  points: SweepPoint[]; // one per value, filled in as runs finish
  current: number; // index in sweep.runs of the run in progress
  progress: number; // of that run, 0..1
}

// The simulation ran into an error. The rest of the sweep can still go on.
class RunFailed extends Error {}

function wait(ms: number, signal: AbortSignal): Promise<void> {
  return new Promise((resolve) => {
    const done = () => {
      clearTimeout(timer);
      signal.removeEventListener('abort', done);
      resolve();
    };
    const timer = setTimeout(done, ms);
    signal.addEventListener('abort', done);
  });
}

// Resolves with the finished result, or null if aborted
async function runOne(
  config: SimConfig,
  signal: AbortSignal,
  pollMs: number,
  onProgress: (progress: number) => void,
): Promise<SimResult | null> {
  const { run_id } = await submitSimulation(config);
  while (!signal.aborted) {
    const status = await getStatus(run_id);
    if (signal.aborted) break;
    switch (status.status) {
      case 'completed':
        // Only the summary is needed: past the last bucket the series are empty
        return getResult(run_id, Math.ceil(config.horizon_ns / config.base_interval_ns));
      case 'failed':
        throw new RunFailed(status.error.message);
      case 'cancelled':
        throw new RunFailed('cancelled on the server');
      case 'running':
        onProgress(status.progress);
    }
    await wait(pollMs, signal);
  }
  // The server runs one simulation at a time: don't leave this one behind
  await cancelSimulation(run_id);
  return null;
}

// Calls `onUpdate` on every change. Resolves when all runs have ended or
// `signal` aborts; rejects if the server can't be reached.
export async function runSweep(
  { values, seeds, runs }: Sweep,
  signal: AbortSignal,
  onUpdate: (progress: SweepProgress) => void,
  pollMs = POLL_MS,
): Promise<void> {
  const waiting: SweepRun = { quality: null, agents: null, error: null };
  let points: SweepPoint[] = values.map((value) => ({ value, runs: seeds.map(() => waiting) }));

  for (const [i, { value, seed, config }] of runs.entries()) {
    const fill = (patch: Partial<SweepRun>) => {
      const replace = (p: SweepPoint) => ({ ...p, runs: p.runs.with(seed, { ...waiting, ...patch }) });
      points = points.map((p, v) => (v === value ? replace(p) : p));
    };

    if (signal.aborted) return;
    onUpdate({ points, current: i, progress: 0 });
    try {
      const result = await runOne(config, signal, pollMs, (progress) => onUpdate({ points, current: i, progress }));
      if (!result) return;
      fill({ quality: result.market_quality, agents: result.agents });
    } catch (e) {
      const rejected = e instanceof ApiError && e.httpStatus === 400;
      if (!(e instanceof RunFailed) && !rejected) throw e;
      fill({ error: e.message });
    }
    onUpdate({ points, current: i, progress: 1 });
  }
}
