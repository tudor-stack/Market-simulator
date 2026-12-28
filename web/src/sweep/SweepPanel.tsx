import { Fragment, useId, useMemo, useState } from 'react';
import type { ApiSchema, SimConfig } from '../api/types';
import { formatParam } from '../compare/diffConfig';
import { NumberField } from '../config/NumberField';
import { getPath } from '../config/schema';
import { SweepChart } from './SweepChart';
import {
  paramName,
  planSweep,
  suggestRange,
  sweepParams,
  type Range,
  type RangeErrors,
  type SweepMetric,
  type SweepSetup,
} from './sweep';
import type { useSweep } from './useSweep';

const DEFAULT_RUNS = 5;

interface Props {
  schema: ApiSchema;
  config: SimConfig;
  sweep: ReturnType<typeof useSweep>;
  busy: boolean; // a normal run is going on
  setup: SweepSetup;
  onSetup: (setup: SweepSetup) => void;
}

export function SweepPanel(props: Props) {
  const { sweep, setup, onSetup } = props;
  return (
    <div className="results">
      <SweepForm {...props} />
      {sweep.state && (
        <SweepResults state={sweep.state} metricKey={setup.metric} onMetric={(metric) => onSetup({ ...setup, metric })} />
      )}
    </div>
  );
}

function groupBy<T extends { group: string }>(items: T[]): [string, T[]][] {
  const out = new Map<string, T[]>();
  for (const item of items) out.set(item.group, [...(out.get(item.group) ?? []), item]);
  return [...out];
}

function SweepForm({ schema, config, sweep, busy, setup, onSetup }: Props) {
  const id = useId();
  const params = useMemo(() => sweepParams(schema, config), [schema, config]);
  // The population it belonged to can be removed from the form
  const param = params.find((p) => p.path === setup.path) ?? params[0];
  const own = param.path === setup.path ? setup.range : null;
  const range = own ?? suggestRange(param, config, DEFAULT_RUNS);
  const plan = planSweep(schema, config, param, range);
  const errors: RangeErrors = plan.ok ? {} : plan.errors;

  const pick = (path: string) => {
    const next = params.find((p) => p.path === path)!;
    const runs = Number.isInteger(range.runs) ? range.runs : DEFAULT_RUNS;
    onSetup({ ...setup, path, range: suggestRange(next, config, runs) });
    setHeldKey(null);
  };

  // NumberField keeps its own text, so the fields remount when their values are
  // replaced: another parameter, or a suggestion that followed the form. Not
  // on the first edit, which would lose the focus.
  const [heldKey, setHeldKey] = useState<string | null>(null);
  const key = own ? (heldKey ?? param.path) : `${param.path}/${range.from}/${range.to}`;
  const edit = (patch: Partial<Range>) => {
    onSetup({ ...setup, path: param.path, range: { ...range, ...patch } });
    setHeldKey(key);
  };

  return (
    <section className="panel">
      <h3>Parameter sweep</h3>
      <fieldset className="sweep-form" disabled={sweep.active}>
        <div className="field sweep-param">
          <label htmlFor={id}>Parameter</label>
          <select id={id} value={param.path} onChange={(e) => pick(e.target.value)}>
            {groupBy(params).map(([group, items]) => (
              <optgroup key={group} label={group}>
                {items.map((p) => (
                  <option key={p.path} value={p.path}>
                    {p.label}
                  </option>
                ))}
              </optgroup>
            ))}
          </select>
        </div>
        <Fragment key={key}>
          <NumberField
            label="From"
            unit={param.spec.unit}
            value={range.from}
            error={errors.from}
            onChange={(from) => edit({ from })}
          />
          <NumberField
            label="To"
            unit={param.spec.unit}
            value={range.to}
            error={errors.to}
            onChange={(to) => edit({ to })}
          />
          <NumberField label="Runs" step={1} value={range.runs} error={errors.runs} onChange={(runs) => edit({ runs })} />
        </Fragment>
      </fieldset>

      <div className="run-controls sweep-controls">
        <button
          className="primary"
          disabled={!plan.ok || busy || sweep.active}
          onClick={() => plan.ok && void sweep.start(schema, config, plan.sweep)}
        >
          Run sweep
        </button>
        <button disabled={!sweep.active} onClick={sweep.cancel}>
          Cancel
        </button>
        <SweepStatus sweep={sweep} />
        {errors.other && <span className="run-error">{errors.other}</span>}
      </div>
      <p className="panel-note">
        {plan.ok && <>Values: {plan.sweep.values.map((v) => formatParam(param.spec, v)).join(', ')}. </>}
        {paramName(param)} is {formatParam(param.spec, getPath(config, param.path))} in the form. Everything else, the
        seed included, is taken from the form and stays the same.
      </p>
    </section>
  );
}

function SweepStatus({ sweep: { state } }: { sweep: Props['sweep'] }) {
  if (!state) return null;
  const { phase, sweep, current, progress, points, error } = state;
  const total = sweep.values.length;
  const failed = points.filter((p) => p.error !== null).length;
  const text = {
    running: `Run ${current + 1} of ${total}`,
    completed: failed > 0 ? `Completed, ${failed} of ${total} failed` : 'Completed',
    cancelled: 'Cancelled',
    failed: 'Failed',
  }[phase];
  return (
    <>
      <span className={`run-status run-status--${phase}`} role="status">
        {text}
      </span>
      {phase === 'running' && <progress max={1} value={(current + progress) / total} aria-label="Sweep progress" />}
      {error && <span className="run-error">{error}</span>}
    </>
  );
}

interface ResultsProps {
  state: NonNullable<Props['sweep']['state']>;
  metricKey: string;
  onMetric: (key: string) => void;
}

function SweepResults({ state, metricKey, onMetric }: ResultsProps) {
  const id = useId();
  const { metrics, points } = state;
  const { param } = state.sweep;
  if (points.length === 0) return null;
  // Another sweep can have other populations
  const metric = metrics.find((m) => m.key === metricKey) ?? metrics[0];
  const groups = groupBy(metrics);

  return (
    <>
      <section className="panel">
        <div className="sweep-metric">
          <h3>{paramName(param)}</h3>
          <div className="field">
            <label htmlFor={id}>Metric</label>
            <select id={id} value={metric.key} onChange={(e) => onMetric(e.target.value)}>
              {groups.map(([group, items]) => (
                <optgroup key={group} label={group}>
                  {items.map((m) => (
                    <option key={m.key} value={m.key}>
                      {m.label}
                    </option>
                  ))}
                </optgroup>
              ))}
            </select>
          </div>
        </div>
        <SweepChart param={param} metric={metric} points={points} />
        <p className="panel-note">
          One run per value, all with the same seed. Small differences can still be chance: repeat with another seed
          before trusting them.
        </p>
      </section>

      <section className="panel">
        <h3>All values</h3>
        <div className="table-scroll">
          <table className="data-table compare-table">
            <thead>
              <tr>
                <th>{paramName(param)}</th>
                {points.map((p) => (
                  <th key={p.value}>{formatParam(param.spec, p.value)}</th>
                ))}
              </tr>
            </thead>
            <tbody>
              {groups.map(([group, items]) => (
                <Fragment key={group}>
                  <tr className="group-row">
                    <th colSpan={points.length + 1} scope="rowgroup">
                      {group}
                    </th>
                  </tr>
                  {items.map((m) => (
                    <MetricRow key={m.key} metric={m} state={state} selected={m === metric} />
                  ))}
                </Fragment>
              ))}
            </tbody>
          </table>
        </div>
        {points.map(
          (p) =>
            p.error !== null && (
              <p key={p.value} className="field-error">
                {formatParam(param.spec, p.value)} failed: {p.error}
              </p>
            ),
        )}
      </section>
    </>
  );
}

function MetricRow({ metric, state, selected }: { metric: SweepMetric; state: ResultsProps['state']; selected: boolean }) {
  return (
    <tr className={selected ? 'sweep-selected' : undefined}>
      <td>{metric.label}</td>
      {state.points.map((p) => {
        const value = metric.get(p);
        return <td key={p.value}>{value === null ? '-' : metric.format(value)}</td>;
      })}
    </tr>
  );
}
