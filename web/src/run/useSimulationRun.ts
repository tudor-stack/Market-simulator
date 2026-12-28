import { useCallback, useEffect, useRef, useState } from 'react';
import { appendResult, bucketCount } from '../api/appendResult';
import { ApiError, cancelSimulation, getResult, getStatus, submitSimulation } from '../api/client';
import type { SimConfig, SimResult } from '../api/types';

// Polling cadence from the README: status is cheap, the result is not.
const STATUS_POLL_MS = 500;
const RESULT_POLL_MS = 1_500;

export type RunPhase =
  | 'idle'
  | 'submitting'
  | 'queued'
  | 'running'
  | 'completed'
  | 'failed'
  | 'cancelled';

export interface RunState {
  phase: RunPhase;
  runId: string | null;
  progress: number; // 0..1
  result: SimResult | null; // latest partial or final result
  error: string | null;
  // Config field the server rejected, e.g. "populations[1].params.quote_size"
  errorField: string | null;
}

const initialState: RunState = {
  phase: 'idle',
  runId: null,
  progress: 0,
  result: null,
  error: null,
  errorField: null,
};

export function isActive(phase: RunPhase): boolean {
  return phase === 'submitting' || phase === 'queued' || phase === 'running';
}

const sleep = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));

function message(e: unknown): string {
  if (e instanceof ApiError && e.field) return `${e.field}: ${e.message}`;
  return e instanceof Error ? e.message : String(e);
}

// Submits a run, polls it until it ends, and exposes partial results as
// they grow. Starting a new run or cancelling stops the previous poll loop.
export function useSimulationRun() {
  const [state, setState] = useState<RunState>(initialState);
  // Each run gets a token; a poll loop stops as soon as its token is stale.
  const tokenRef = useRef(0);

  // Stop polling on unmount
  useEffect(() => {
    const tokens = tokenRef;
    return () => {
      tokens.current++;
    };
  }, []);

  // Resolves with the final result, or null if the run failed or was cancelled
  const start = useCallback(async (config: SimConfig): Promise<SimResult | null> => {
    const token = ++tokenRef.current;
    const stale = () => token !== tokenRef.current;
    const update = (patch: Partial<RunState>) => {
      if (!stale()) setState((s) => ({ ...s, ...patch }));
    };

    setState({ ...initialState, phase: 'submitting' });

    try {
      const { run_id } = await submitSimulation(config);
      if (stale()) {
        // Cancelled before the id arrived: the server still has to be told
        await cancelSimulation(run_id);
        return null;
      }
      update({ phase: 'queued', runId: run_id });

      // Each poll asks only for buckets not received yet and appends them
      let received: SimResult | null = null;
      const fetchNew = async () => {
        received = appendResult(received, await getResult(run_id, bucketCount(received)));
        return received;
      };

      let lastResultAt = 0;
      while (!stale()) {
        const status = await getStatus(run_id);
        if (stale()) return null;

        switch (status.status) {
          case 'queued':
            break;
          case 'running':
            update({ phase: 'running', progress: status.progress });
            if (Date.now() - lastResultAt >= RESULT_POLL_MS) {
              lastResultAt = Date.now();
              update({ result: await fetchNew() });
            }
            break;
          case 'completed': {
            const result = await fetchNew();
            if (stale()) return null;
            update({ phase: 'completed', progress: 1, result });
            return result;
          }
          case 'failed':
            update({ phase: 'failed', error: status.error.message });
            return null;
          case 'cancelled':
            update({ phase: 'cancelled' });
            return null;
        }
        await sleep(STATUS_POLL_MS);
      }
    } catch (e) {
      const errorField = e instanceof ApiError ? (e.field ?? null) : null;
      update({ phase: 'failed', error: message(e), errorField });
    }
    return null;
  }, []);

  const cancel = useCallback(async () => {
    const token = tokenRef.current;
    let error: string | null = null;
    if (state.runId) {
      try {
        const { status } = await cancelSimulation(state.runId);
        // It ended first: the poll loop is about to show how
        if (status !== 'cancelled') return;
      } catch (e) {
        error = message(e);
      }
      if (token !== tokenRef.current) return; // another run has started
    }
    tokenRef.current++; // stop the poll loop; keep the data shown so far
    setState((s) => ({ ...s, phase: 'cancelled', error }));
  }, [state.runId]);

  return { ...state, start, cancel };
}
