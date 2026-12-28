import { useCallback, useEffect, useRef, useState } from 'react';
import type { ApiSchema, SimConfig } from '../api/types';
import { runSweep, type SweepProgress } from './runSweep';
import { sweepMetrics, type Sweep, type SweepMetric } from './sweep';

export type SweepPhase = 'running' | 'completed' | 'cancelled' | 'failed';

export interface SweepState extends SweepProgress {
  phase: SweepPhase;
  sweep: Sweep;
  metrics: SweepMetric[]; // of the config it was started with
  error: string | null;
}

// Keeps the last sweep. It goes on while other views are shown.
export function useSweep() {
  const [state, setState] = useState<SweepState | null>(null);
  const abortRef = useRef<AbortController | null>(null);

  useEffect(() => () => abortRef.current?.abort(), []);

  const start = useCallback(async (schema: ApiSchema, config: SimConfig, sweep: Sweep) => {
    abortRef.current?.abort();
    const abort = new AbortController();
    abortRef.current = abort;
    // A cancelled sweep still finishes its last request; don't show that
    const update = (patch: Partial<SweepState>) => {
      if (!abort.signal.aborted) setState((s) => s && { ...s, ...patch });
    };

    setState({
      phase: 'running',
      sweep,
      metrics: sweepMetrics(schema, config),
      points: [],
      current: 0,
      progress: 0,
      error: null,
    });
    try {
      await runSweep(sweep, abort.signal, update);
      update({ phase: 'completed' });
    } catch (e) {
      update({ phase: 'failed', error: e instanceof Error ? e.message : String(e) });
    }
  }, []);

  const cancel = useCallback(() => {
    abortRef.current?.abort();
    setState((s) => s && { ...s, phase: 'cancelled' });
  }, []);

  return { state, active: state?.phase === 'running', start, cancel };
}
