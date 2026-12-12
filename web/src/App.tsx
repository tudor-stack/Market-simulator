import { useMemo, useState } from 'react';
import { aggregate, availableIntervals } from './chart/aggregate';
import { CandleChart } from './chart/CandleChart';
import { defaultConfig } from './defaultConfig';
import { ResultsPanels } from './results/ResultsPanels';
import { RunControls } from './run/RunControls';
import { useSimulationRun } from './run/useSimulationRun';
import './App.css';

function App() {
  const run = useSimulationRun();
  const [intervalNs, setIntervalNs] = useState(1e9);

  // Until the config form exists, every run uses the README example config
  const config = defaultConfig;
  const intervals = availableIntervals(config.base_interval_ns, config.horizon_ns);

  const { result } = run;
  const bars = useMemo(
    () => (result ? aggregate(result.candles, intervalNs / result.meta.base_interval_ns) : []),
    [result, intervalNs],
  );

  return (
    <main className="app">
      <RunControls
        phase={run.phase}
        progress={run.progress}
        error={run.error}
        onRun={() => run.start(config)}
        onCancel={run.cancel}
      />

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

      {result ? (
        <CandleChart
          bars={bars}
          intervalNs={intervalNs}
          priceScale={result.meta.price_scale}
          tickSize={result.meta.tick_size}
          follow={run.phase === 'running'}
        />
      ) : (
        <div className="chart-placeholder">
          {run.phase === 'idle' ? 'Press Run to start a simulation' : 'Waiting for data...'}
        </div>
      )}

      {result && <ResultsPanels result={result} />}
    </main>
  );
}

export default App;
