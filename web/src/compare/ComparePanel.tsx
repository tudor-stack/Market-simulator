import { Fragment, useMemo } from 'react';
import type { ApiSchema } from '../api/types';
import { CompareChart } from './CompareChart';
import { compareRuns, fmtDiff, fmtRelative, fmtValue } from './compareRuns';
import { diffConfigs, summarizeChanges } from './diffConfig';
import { MAX_RUNS, pickBaseline, pickedRuns, pickOther, type RunHistory, type SavedRun } from './history';

interface Props {
  schema: ApiSchema;
  history: RunHistory;
  onChange: (history: RunHistory) => void;
}

export function ComparePanel({ schema, history, onChange }: Props) {
  const picked = pickedRuns(history);
  return (
    <div className="results">
      <RunList history={history} onChange={onChange} />
      {picked ? (
        <Comparison schema={schema} baseline={picked.baseline} other={picked.other} />
      ) : (
        <p className="panel-empty">
          {history.runs.length === 0
            ? 'Finished runs appear here. Run a simulation, change a parameter, then run it again.'
            : 'Change a parameter and run again to compare the two.'}
        </p>
      )}
    </div>
  );
}

function RunList({ history, onChange }: { history: RunHistory; onChange: Props['onChange'] }) {
  if (history.runs.length === 0) return null;
  return (
    <section className="panel">
      <h3>Finished runs</h3>
      <div className="table-scroll">
        <table className="data-table run-list">
          <thead>
            <tr>
              <th>Run</th>
              <th>Changed from the run before</th>
              <th>Baseline</th>
              <th>Compared</th>
            </tr>
          </thead>
          <tbody>
            {history.runs.map((run) => (
              <tr key={run.id}>
                <td>#{run.id}</td>
                <td>{run.changes ? summarizeChanges(run.changes) : 'First run'}</td>
                <td>
                  <input
                    type="radio"
                    name="baseline"
                    aria-label={`Run ${run.id} as baseline`}
                    checked={run.id === history.baselineId}
                    onChange={() => onChange(pickBaseline(history, run.id))}
                  />
                </td>
                <td>
                  <input
                    type="radio"
                    name="other"
                    aria-label={`Run ${run.id} as compared`}
                    checked={run.id === history.otherId}
                    onChange={() => onChange(pickOther(history, run.id))}
                  />
                </td>
              </tr>
            ))}
          </tbody>
        </table>
      </div>
      <p className="panel-note">The last {MAX_RUNS} are kept until the page is reloaded.</p>
    </section>
  );
}

function Comparison({ schema, baseline, other }: { schema: ApiSchema; baseline: SavedRun; other: SavedRun }) {
  const changes = useMemo(() => diffConfigs(schema, baseline.config, other.config), [schema, baseline, other]);
  const groups = useMemo(() => compareRuns(schema, baseline, other), [schema, baseline, other]);
  const names = { baseline: `#${baseline.id}`, other: `#${other.id}` };

  return (
    <>
      <section className="panel">
        <h3>
          Config: {names.baseline} vs {names.other}
        </h3>
        {changes.length > 0 ? (
          <div className="table-scroll">
            <table className="data-table config-diff">
              <thead>
                <tr>
                  <th>Parameter</th>
                  <th>Field</th>
                  <th>{names.baseline}</th>
                  <th>{names.other}</th>
                </tr>
              </thead>
              <tbody>
                {changes.map((c) => (
                  <tr key={c.path}>
                    <td>{c.label}</td>
                    <td className="field-path">{c.path}</td>
                    <td>{c.from ?? '-'}</td>
                    <td>{c.to ?? '-'}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        ) : (
          <p className="panel-empty">Same config and seed</p>
        )}
        {baseline.config.seed !== other.config.seed && (
          <p className="panel-note">The seeds differ, so part of every difference is random.</p>
        )}
      </section>

      <section className="panel">
        <h3>Mid price</h3>
        <CompareChart baseline={baseline} other={other} />
      </section>

      <section className="panel">
        <h3>Metrics</h3>
        <div className="table-scroll">
          <table className="data-table compare-table">
            <thead>
              <tr>
                <th>Metric</th>
                <th>{names.baseline}</th>
                <th>{names.other}</th>
                <th>Difference</th>
                <th>Relative</th>
              </tr>
            </thead>
            <tbody>
              {groups.map((group) => (
                <Fragment key={group.label}>
                  <tr className="group-row">
                    <th colSpan={5} scope="rowgroup">
                      {group.label}
                    </th>
                  </tr>
                  {group.rows.map((row) => (
                    <tr key={row.label}>
                      <td>{row.label}</td>
                      <td>{fmtValue(row, row.baseline)}</td>
                      <td>{fmtValue(row, row.other)}</td>
                      <td>{fmtDiff(row)}</td>
                      <td>{fmtRelative(row)}</td>
                    </tr>
                  ))}
                </Fragment>
              ))}
            </tbody>
          </table>
        </div>
      </section>
    </>
  );
}
