import { useMemo, useState } from 'react';
import type { SimConfig } from './api/types';
import { aggregate, availableIntervals } from './chart/aggregate';
import { CandleChart } from './chart/CandleChart';
import { ConfigForm } from './config/ConfigForm';
import { toRunConfig, validateConfig } from './config/validate';
import { defaultConfig } from './defaultConfig';
import { ResultsPanels } from './results/ResultsPanels';
import { RunControls } from './run/RunControls';
import { isActive, useSimulationRun } from './run/useSimulationRun';
import './App.css';

function randomSeed(): number {
  return Math.floor(Math.random() * 1_000_000);
}

function App() {
  const run = useSimulationRun();
  const [config, setConfig] = useState<SimConfig>(defaultConfig);
  // Bumped when the config changes from outside the form (reset, random
  // seed), so the form's fields remount and show the new values
  const [formKey, setFormKey] = useState(0);
  const [intervalNs, setIntervalNs] = useState(1e9);

  const errors = useMemo(() => validateConfig(config), [config]);
  const valid = Object.keys(errors).length === 0;
  const active = isActive(run.phase);

  const replaceConfig = (next: SimConfig) => {
    setConfig(next);
    setFormKey((k) => k + 1);
  };

  const { result } = run;
  // Intervals follow the run being shown, not the form being edited
  const baseNs = result?.meta.base_interval_ns ?? config.base_interval_ns;
  const horizonNs = result?.meta.horizon_ns ?? config.horizon_ns;
  const intervals = useMemo(() => availableIntervals(baseNs, horizonNs), [baseNs, horizonNs]);
  // Fall back to the smallest interval if the chosen one doesn't fit this run
  const shownInterval = intervals.some((iv) => iv.ns === intervalNs) ? intervalNs : intervals[0].ns;

  const bars = useMemo(
    () =>
      result ? aggregate(result.candles, shownInterval / result.meta.base_interval_ns) : [],
    [result, shownInterval],
  );

  return (
    <main className="app">
      <aside className="sidebar">
        <ConfigForm
          key={formKey}
          config={config}
          errors={errors}
          disabled={active}
          onChange={setConfig}
          onRandomSeed={() => replaceConfig({ ...config, seed: randomSeed() })}
          onReset={() => replaceConfig(defaultConfig)}
        />
      </aside>

      <div className="content">
        <RunControls
          phase={run.phase}
          progress={run.progress}
          error={run.error ?? (valid ? null : 'Fix the highlighted fields to run')}
          canRun={valid}
          onRun={() => run.start(toRunConfig(config))}
          onCancel={run.cancel}
        />

        <div className="toolbar" role="group" aria-label="Candle interval">
          {intervals.map((iv) => (
            <button
              key={iv.ns}
              className={iv.ns === shownInterval ? 'active' : undefined}
              onClick={() => setIntervalNs(iv.ns)}
            >
              {iv.label}
            </button>
          ))}
        </div>

        {result ? (
          <CandleChart
            bars={bars}
            intervalNs={shownInterval}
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
      </div>
    </main>
  );
}

export default App;
