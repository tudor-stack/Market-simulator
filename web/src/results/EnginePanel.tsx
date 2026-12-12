import type { EngineLatency, EngineStats, LatencyHistogram } from '../api/types';
import { fmtDuration, fmtInt, fmtOrDash } from './format';

const COMMANDS: { key: keyof EngineLatency; label: string }[] = [
  { key: 'overall', label: 'Overall' },
  { key: 'limit_resting', label: 'Limit (resting)' },
  { key: 'limit_crossing', label: 'Limit (crossing)' },
  { key: 'cancel', label: 'Cancel' },
  { key: 'modify', label: 'Modify' },
];

interface Props {
  engine: EngineStats;
}

// Engine stats are cumulative and update while the run is in progress;
// wall time and throughput stay null until it completes.
export function EnginePanel({ engine }: Props) {
  return (
    <section className="panel panel--wide">
      <h3>Engine (threading {engine.threading})</h3>

      <dl className="metrics metrics--row">
        <Stat label="Commands" value={fmtInt(engine.total_commands)} />
        <Stat label="Orders" value={fmtInt(engine.orders)} />
        <Stat label="Cancels" value={fmtInt(engine.cancels)} />
        <Stat label="Modifies" value={fmtInt(engine.modifies)} />
        <Stat label="Trades" value={fmtInt(engine.trades)} />
        <Stat label="Throughput" value={fmtOrDash(engine.throughput_ops_sec, (x) => `${fmtInt(x)} ops/s`)} />
        <Stat label="Wall time" value={fmtOrDash(engine.sim_wall_ms, (x) => `${fmtInt(x)} ms`)} />
      </dl>

      <div className="engine-latency">
        <table className="data-table">
          <thead>
            <tr>
              <th>Command</th>
              <th>p50</th>
              <th>p90</th>
              <th>p99</th>
              <th>p99.9</th>
              <th>max</th>
            </tr>
          </thead>
          <tbody>
            {COMMANDS.map(({ key, label }) => {
              const h = engine.latency_ns[key];
              return (
                <tr key={key}>
                  <td>{label}</td>
                  <td>{fmtDuration(h.p50)}</td>
                  <td>{fmtDuration(h.p90)}</td>
                  <td>{fmtDuration(h.p99)}</td>
                  <td>{fmtDuration(h.p999)}</td>
                  <td>{fmtDuration(h.max)}</td>
                </tr>
              );
            })}
          </tbody>
        </table>

        <LatencyHistogramChart hist={engine.latency_ns.overall} />
      </div>

      <p className="panel-note">{engine.note}</p>
    </section>
  );
}

function Stat({ label, value }: { label: string; value: string }) {
  return (
    <div className="metric">
      <dt>{label}</dt>
      <dd>{value}</dd>
    </div>
  );
}

const WIDTH = 320;
const HEIGHT = 120;

// Bar chart of the overall latency histogram, with the p50 and p99 marked
function LatencyHistogramChart({ hist }: { hist: LatencyHistogram }) {
  const max = Math.max(1, ...hist.buckets);
  const barWidth = WIDTH / Math.max(1, hist.buckets.length);
  const xOf = (ns: number) => Math.min(WIDTH, (ns / hist.bucket_width_ns) * barWidth);
  const rangeEnd = hist.buckets.length * hist.bucket_width_ns;

  return (
    <figure className="latency-hist">
      <svg viewBox={`0 0 ${WIDTH} ${HEIGHT}`} role="img" aria-label="Overall latency histogram">
        {hist.buckets.map((count, i) => {
          const h = (count / max) * (HEIGHT - 4);
          return (
            <rect
              key={i}
              x={i * barWidth + 0.5}
              y={HEIGHT - h}
              width={Math.max(0.5, barWidth - 1)}
              height={h}
              className="latency-bar"
            />
          );
        })}
        <Marker x={xOf(hist.p50)} label="p50" />
        <Marker x={xOf(hist.p99)} label="p99" />
      </svg>
      <figcaption>
        Overall latency, 0 to {fmtDuration(rangeEnd)} ({fmtDuration(hist.bucket_width_ns)} buckets)
      </figcaption>
    </figure>
  );
}

function Marker({ x, label }: { x: number; label: string }) {
  return (
    <g className="latency-marker">
      <line x1={x} x2={x} y1={10} y2={HEIGHT} />
      <text x={x + 3} y={10}>
        {label}
      </text>
    </g>
  );
}
