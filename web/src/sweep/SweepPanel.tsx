import { Fragment, useId, useMemo, useState } from 'react';
import type { ApiSchema, SimConfig } from '../api/types';
import { formatParam } from '../compare/diffConfig';
import { NumberField } from '../config/NumberField';
import { getPath } from '../config/schema';
import { fmtNum } from '../results/format';
import { SweepChart, PLUS_MINUS } from './SweepChart';
import { estimate, isClear, pairedDifference, type Estimate } from './stats';
import {
  paramName,
  perSeed,
  planSweep,
  shortestTimeSec,
  suggestRange,
  sweepParams,
  type Range,
  type RangeErrors,
  type SweepMetric,
  type SweepPoint,
  type SweepSetup,
} from './sweep';
import type { useSweep } from './useSweep';

const DEFAULT_STEPS = 5;
const DEFAULT_SEEDS = 1;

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
  const range = own ?? suggestRange(param, config, DEFAULT_STEPS, DEFAULT_SEEDS);
  const plan = planSweep(schema, config, param, range);
  const errors: RangeErrors = plan.ok ? {} : plan.errors;

  const pick = (path: string) => {
    const next = params.find((p) => p.path === path)!;
    const steps = Number.isInteger(range.steps) ? range.steps : DEFAULT_STEPS;
    const seeds = Number.isInteger(range.seeds) ? range.seeds : DEFAULT_SEEDS;
    onSetup({ ...setup, path, range: suggestRange(next, config, steps, seeds) });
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
          <NumberField
            label="Values"
            step={1}
            value={range.steps}
            error={errors.steps}
            onChange={(steps) => edit({ steps })}
          />
          <NumberField
            label="Seeds"
            step={1}
            value={range.seeds}
            error={errors.seeds}
            onChange={(seeds) => edit({ seeds })}
          />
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
        {plan.ok && plan.sweep.seeds.length > 1 && (
          <>
            {' '}
            Every value runs with the same {plan.sweep.seeds.length} seeds: {plan.sweep.seeds[0]} to{' '}
            {plan.sweep.seeds.at(-1)}.
          </>
        )}
        {plan.ok && (
          <>
            {' '}
            {plan.sweep.runs.length} runs, at least {fmtTime(shortestTimeSec(plan.sweep))}.
          </>
        )}
      </p>
    </section>
  );
}

const fmtTime = (sec: number) => (sec < 90 ? `${Math.ceil(sec)} s` : `${fmtNum(sec / 60, 0)} min`);

function SweepStatus({ sweep: { state } }: { sweep: Props['sweep'] }) {
  if (!state) return null;
  const { phase, sweep, current, progress, points, error } = state;
  const total = sweep.runs.length;
  const failed = points.flatMap((p) => p.runs).filter((r) => r.error !== null).length;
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
  const [relative, setRelative] = useState(false);
  const { metrics, points } = state;
  const { param, seeds } = state.sweep;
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
          {seeds.length === 1
            ? 'One run per value, all with the same seed. Small differences can still be chance: use more seeds before trusting them.'
            : `Mean of up to ${seeds.length} seeds, with its 95% interval. Seeds move all values together, so two intervals can overlap and the difference still be clear: see the difference in the table.`}
        </p>
      </section>

      <section className="panel">
        <div className="sweep-table-head">
          <h3>All values</h3>
          {seeds.length > 1 && (
            <label>
              <input type="checkbox" checked={relative} onChange={(e) => setRelative(e.target.checked)} /> Difference from{' '}
              {formatParam(param.spec, points[0].value)}, seed by seed
            </label>
          )}
        </div>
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
                    <MetricRow
                      key={m.key}
                      metric={m}
                      points={points}
                      relative={relative && seeds.length > 1}
                      selected={m === metric}
                    />
                  ))}
                </Fragment>
              ))}
            </tbody>
          </table>
        </div>
        {relative && seeds.length > 1 && (
          <p className="panel-note">
            Faded: the 95% interval includes zero, so the difference could be chance. With this many rows, about 1 in 20
            looks clear by chance alone.
          </p>
        )}
        {points.flatMap((p) =>
          p.runs.map(
            (run, s) =>
              run.error !== null && (
                <p key={`${p.value}/${seeds[s]}`} className="field-error">
                  {formatParam(param.spec, p.value)}
                  {seeds.length > 1 && `, seed ${seeds[s]}`} failed: {run.error}
                </p>
              ),
          ),
        )}
      </section>
    </>
  );
}

interface RowProps {
  metric: SweepMetric;
  points: SweepPoint[];
  relative: boolean; // differences from the first value
  selected: boolean;
}

function MetricRow({ metric, points, relative, selected }: RowProps) {
  const first = perSeed(metric, points[0]);
  return (
    <tr className={selected ? 'sweep-selected' : undefined}>
      <td>{metric.label}</td>
      {points.map((p, i) => {
        const values = perSeed(metric, p);
        if (!relative) return <Cell key={p.value} metric={metric} value={estimate(values.filter((v) => v !== null))} />;
        const diff = i === 0 ? null : pairedDifference(values, first);
        return <Cell key={p.value} metric={metric} value={diff} relative />;
      })}
    </tr>
  );
}

function Cell({ metric, value, relative }: { metric: SweepMetric; value: Estimate | null; relative?: boolean }) {
  if (value === null) return <td>-</td>;
  const { mean, half } = value;
  const text = relative ? `${mean < 0 ? '-' : '+'}${metric.formatDiff(Math.abs(mean))}` : metric.format(mean);
  return (
    <td className={relative && !isClear(value) ? 'sweep-unclear' : undefined}>
      {text}
      {half !== null && (
        <span className="sweep-spread">
          {' '}
          {PLUS_MINUS} {metric.formatDiff(half)}
        </span>
      )}
    </td>
  );
}
