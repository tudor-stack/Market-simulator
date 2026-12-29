import { useState } from 'react';
import { formatParam } from '../compare/diffConfig';
import { labelEvery, niceTicks, trimDecimals } from './chartScale';
import { estimate, isClear, pairedDifference } from './stats';
import { paramName, perSeed, type SweepMetric, type SweepParam, type SweepPoint } from './sweep';

const WIDTH = 720;
const HEIGHT = 320;
const LEFT = 92;
const RIGHT = 24;
const TOP = 16;
const BOTTOM = 48;

export const PLUS_MINUS = '\u00b1';

interface Props {
  param: SweepParam;
  metric: SweepMetric;
  points: SweepPoint[];
}

// The metric against the parameter: the mean over the seeds, with its 95% interval
export function SweepChart({ param, metric, points }: Props) {
  const [hover, setHover] = useState<number | null>(null);
  const ys = points.map((p) => estimate(perSeed(metric, p).filter((v) => v !== null)));
  const known = ys.flatMap((e) => (e === null ? [] : [e.mean - (e.half ?? 0), e.mean + (e.half ?? 0)]));
  if (known.length === 0) return <div className="sweep-chart-empty">Waiting for the first result...</div>;

  // The x axis shows the whole range from the start, so dots don't move
  const first = points[0].value;
  const last = points.at(-1)!.value;
  const ticks = niceTicks(known);
  const tickLabels = trimDecimals(ticks.map((t) => metric.format(t)));
  const x = (value: number) => LEFT + ((value - first) / (last - first)) * (WIDTH - LEFT - RIGHT);
  const y = (value: number) =>
    HEIGHT - BOTTOM - ((value - ticks[0]) / (ticks.at(-1)! - ticks[0])) * (HEIGHT - TOP - BOTTOM);
  const every = labelEvery(points.length, 6);

  // The line stops where a run gave no value
  let path = '';
  ys.forEach((e, i) => {
    if (e === null) return;
    path += `${i > 0 && ys[i - 1] !== null ? 'L' : 'M'}${x(points[i].value)},${y(e.mean)}`;
  });

  const shown = hover === null ? null : ys[hover];
  return (
    <figure className="sweep-chart">
      <figcaption>
        {metric.group}: {metric.label}
        {shown !== null && hover !== null && (
          <>
            {' '}
            at {formatParam(param.spec, points[hover].value)}: <strong>{metric.format(shown.mean)}</strong>
            {shown.half !== null && ` ${PLUS_MINUS} ${metric.formatDiff(shown.half)} (${shown.n} seeds)`}
            {hover > 0 && <FromFirst metric={metric} param={param} points={points} index={hover} />}
          </>
        )}
      </figcaption>
      <div className="table-scroll">
        <svg
          viewBox={`0 0 ${WIDTH} ${HEIGHT}`}
          role="img"
          aria-label={`${metric.group}, ${metric.label}, against ${paramName(param)}. Values are in the table below.`}
        >
          {ticks.map((t, i) => (
            <g key={t}>
              <line className="sweep-grid" x1={LEFT} x2={WIDTH - RIGHT} y1={y(t)} y2={y(t)} />
              <text x={LEFT - 10} y={y(t) + 4} textAnchor="end">
                {tickLabels[i]}
              </text>
            </g>
          ))}
          {points.map((p, i) =>
            i % every === 0 ? (
              <text key={p.value} x={x(p.value)} y={HEIGHT - BOTTOM + 20} textAnchor="middle">
                {formatParam(param.spec, p.value)}
              </text>
            ) : null,
          )}
          <text className="sweep-axis" x={(LEFT + WIDTH - RIGHT) / 2} y={HEIGHT - 8} textAnchor="middle">
            {paramName(param)}
          </text>
          <path className="sweep-line" d={path} />
          {ys.map((e, i) =>
            e === null ? null : (
              <g key={points[i].value} onPointerEnter={() => setHover(i)} onPointerLeave={() => setHover(null)}>
                <circle className="sweep-hit" cx={x(points[i].value)} cy={y(e.mean)} r={18} />
                {e.half !== null && <Interval x={x(points[i].value)} top={y(e.mean + e.half)} bottom={y(e.mean - e.half)} />}
                <circle className="sweep-dot" cx={x(points[i].value)} cy={y(e.mean)} r={hover === i ? 7 : 5} />
              </g>
            ),
          )}
        </svg>
      </div>
    </figure>
  );
}

function Interval({ x, top, bottom }: { x: number; top: number; bottom: number }) {
  return <path className="sweep-interval" d={`M${x},${top}V${bottom}M${x - 6},${top}h12M${x - 6},${bottom}h12`} />;
}

function FromFirst({ metric, param, points, index }: Props & { index: number }) {
  const d = pairedDifference(perSeed(metric, points[index]), perSeed(metric, points[0]));
  if (d === null || d.half === null) return null;
  return (
    <>
      . From {formatParam(param.spec, points[0].value)}: {d.mean < 0 ? '-' : '+'}
      {metric.formatDiff(Math.abs(d.mean))} {PLUS_MINUS} {metric.formatDiff(d.half)}
      {isClear(d) ? '' : ', could be chance'}
    </>
  );
}
