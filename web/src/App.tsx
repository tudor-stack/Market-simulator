import { useEffect, useMemo, useState } from 'react';
import { getSchema } from './api/client';
import type { ApiSchema, SimConfig } from './api/types';
import { aggregate, availableIntervals, sampleSeries } from './chart/aggregate';
import { CandleChart, type Overlays } from './chart/CandleChart';
import { OverlayToggles } from './chart/OverlayToggles';
import { ComparePanel } from './compare/ComparePanel';
import { addRun, emptyHistory } from './compare/history';
import { SchemaForm } from './config/SchemaForm';
import { configFromSchema, toRunConfig, validateConfig, type ConfigErrors } from './config/schema';
import { ScenarioPanel } from './config/ScenarioPanel';
import { defaultConfig } from './defaultConfig';
import { ResultsPanels } from './results/ResultsPanels';
import { RunControls } from './run/RunControls';
import { isActive, useSimulationRun } from './run/useSimulationRun';
import { defaultSetup } from './sweep/sweep';
import { SweepPanel } from './sweep/SweepPanel';
import { useSweep } from './sweep/useSweep';
import './App.css';

function randomSeed(): number {
  return Math.floor(Math.random() * 1_000_000);
}

function App() {
  const run = useSimulationRun();
  const sweep = useSweep();
  const [schema, setSchema] = useState<ApiSchema | null>(null);
  const [schemaError, setSchemaError] = useState<string | null>(null);
  const [config, setConfig] = useState<SimConfig>(defaultConfig);
  // Bumped when values the fields show are replaced (reset, random seed,
  // populations added or removed, a new distribution kind), so they remount
  const [formKey, setFormKey] = useState(0);
  const [intervalNs, setIntervalNs] = useState(1e9);
  const [history, setHistory] = useState(emptyHistory);
  const [view, setView] = useState<'run' | 'compare' | 'sweep'>('run');
  const [sweepSetup, setSweepSetup] = useState(defaultSetup);
  const [overlays, setOverlays] = useState<Overlays>({ fundamental: true, mid: false, liquidity: true });

  useEffect(() => {
    getSchema()
      .then((s) => {
        setSchema(s);
        setConfig(configFromSchema(s));
        setFormKey((k) => k + 1);
      })
      .catch((e: unknown) => setSchemaError(e instanceof Error ? e.message : String(e)));
  }, []);

  const localErrors = useMemo(() => (schema ? validateConfig(schema, config) : {}), [schema, config]);
  const valid = schema !== null && Object.keys(localErrors).length === 0;
  // A field the server rejected stays marked until the next run
  const errors: ConfigErrors =
    run.errorField && run.error && !localErrors[run.errorField]
      ? { ...localErrors, [run.errorField]: run.error.replace(`${run.errorField}: `, '') }
      : localErrors;
  const active = isActive(run.phase);

  const replaceConfig = (next: SimConfig) => {
    setConfig(next);
    setFormKey((k) => k + 1);
  };

  // Finished runs are kept, with the config they were started with
  const startRun = async () => {
    if (!schema) return;
    const submitted = toRunConfig(config);
    const finished = await run.start(submitted);
    if (finished) setHistory((h) => addRun(h, schema, submitted, finished));
  };

  const { result } = run;
  // Intervals follow the run being shown, not the form being edited
  const baseNs = result?.meta.base_interval_ns ?? config.base_interval_ns;
  const horizonNs = result?.meta.horizon_ns ?? config.horizon_ns;
  const intervals = useMemo(() => availableIntervals(baseNs, horizonNs), [baseNs, horizonNs]);
  // Fall back to the smallest interval if the chosen one doesn't fit this run
  const shownInterval = intervals.some((iv) => iv.ns === intervalNs) ? intervalNs : intervals[0].ns;

  const factor = result ? shownInterval / result.meta.base_interval_ns : 1;
  const bars = useMemo(() => (result ? aggregate(result.candles, factor) : []), [result, factor]);
  const series = useMemo(() => (result ? sampleSeries(result.series, factor) : null), [result, factor]);

  return (
    <main className="app">
      <aside className="sidebar">
        {schema && (
          <ScenarioPanel
            schema={schema}
            config={config}
            canExport={valid}
            disabled={active}
            onLoad={replaceConfig}
          />
        )}
        {schema ? (
          <SchemaForm
            key={formKey}
            schema={schema}
            config={config}
            errors={errors}
            disabled={active}
            onChange={setConfig}
            onReplace={replaceConfig}
            onRandomSeed={() => replaceConfig({ ...config, seed: randomSeed() })}
            onReset={() => replaceConfig(configFromSchema(schema))}
          />
        ) : (
          <p className={schemaError ? 'field-error' : 'field-hint'}>
            {schemaError ? `Could not load parameters: ${schemaError}` : 'Loading parameters...'}
          </p>
        )}
      </aside>

      <div className="content">
        <RunControls
          phase={run.phase}
          progress={run.progress}
          error={run.error ?? (valid || !schema ? null : 'Fix the highlighted fields to run')}
          canRun={valid && !sweep.active}
          onRun={startRun}
          onCancel={run.cancel}
        />

        <div className="toolbar" role="group" aria-label="View">
          <button className={view === 'run' ? 'active' : undefined} onClick={() => setView('run')}>
            Current run
          </button>
          <button className={view === 'compare' ? 'active' : undefined} onClick={() => setView('compare')}>
            Compare runs ({history.runs.length})
          </button>
          <button className={view === 'sweep' ? 'active' : undefined} onClick={() => setView('sweep')}>
            Sweep
          </button>
        </div>

        {view === 'compare' && schema ? (
          <ComparePanel schema={schema} history={history} onChange={setHistory} />
        ) : view === 'sweep' && schema ? (
          <SweepPanel
            schema={schema}
            config={config}
            sweep={sweep}
            busy={active}
            setup={sweepSetup}
            onSetup={setSweepSetup}
          />
        ) : (
          <>
            <div className="chart-toolbar">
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
              <OverlayToggles value={overlays} onChange={setOverlays} />
            </div>

            {result && series ? (
              <CandleChart
                bars={bars}
                series={series}
                overlays={overlays}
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
          </>
        )}
      </div>
    </main>
  );
}

export default App;
