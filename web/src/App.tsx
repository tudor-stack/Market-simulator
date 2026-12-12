import { useEffect, useMemo, useState } from 'react';
import { getResult, getStatus, submitSimulation } from './api/client';
import type { SimResult } from './api/types';
import { aggregate, availableIntervals } from './chart/aggregate';
import { CandleChart } from './chart/CandleChart';
import { defaultConfig } from './defaultConfig';
import './App.css';

const POLL_MS = 500;

// Temporary: runs the default config once and waits for completion.
// The run lifecycle ticket replaces this with Run/Cancel and live updates.
async function runToCompletion(isStale: () => boolean): Promise<SimResult | null> {
  const { run_id } = await submitSimulation(defaultConfig);
  for (;;) {
    if (isStale()) return null;
    const status = await getStatus(run_id);
    if (status.status === 'completed') return getResult(run_id);
    if (status.status === 'failed') throw new Error(status.error.message);
    if (status.status === 'cancelled') return null;
    await new Promise((resolve) => setTimeout(resolve, POLL_MS));
  }
}

function App() {
  const [result, setResult] = useState<SimResult | null>(null);
  const [error, setError] = useState<string | null>(null);
  const [intervalNs, setIntervalNs] = useState(1e9);

  useEffect(() => {
    let stale = false;
    runToCompletion(() => stale)
      .then((r) => {
        if (r && !stale) setResult(r);
      })
      .catch((e: unknown) => {
        if (!stale) setError(e instanceof Error ? e.message : String(e));
      });
    return () => {
      stale = true;
    };
  }, []);

  const intervals = useMemo(
    () => (result ? availableIntervals(result.meta.base_interval_ns, result.meta.horizon_ns) : []),
    [result],
  );

  const bars = useMemo(
    () => (result ? aggregate(result.candles, intervalNs / result.meta.base_interval_ns) : []),
    [result, intervalNs],
  );

  if (error) return <p className="status">Error: {error}</p>;
  if (!result) return <p className="status">Running simulation...</p>;

  return (
    <main className="app">
      <div className="toolbar" role="group" aria-label="Candle interval">
        {intervals.map((iv) => (
          <button
            key={iv.ns}
            className={iv.ns === intervalNs ? 'active' : undefined}
            onClick={() => setIntervalNs(iv.ns)}
          >
            {iv.label}
          </button>
        ))}
      </div>
      <CandleChart
        bars={bars}
        intervalNs={intervalNs}
        priceScale={result.meta.price_scale}
        tickSize={result.meta.tick_size}
      />
    </main>
  );
}

export default App;
