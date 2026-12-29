import { useMemo, useState } from 'react';
import type { SimResult } from '../api/types';
import { fmtInt, fmtNum, fmtPct, fmtSigned } from './format';
import {
  logReturns,
  measureRealism,
  returnIntervals,
  RETURNS_NEEDED,
  suggestInterval,
  type Realism,
  type Verdict,
} from './realism';

const RETURNS_COLOR = '#2a78d6';
const SIZE_COLOR = '#eb6834';

interface Props {
  result: SimResult;
}

// Whether the simulated price behaves like a real one
export function RealismPanel({ result }: Props) {
  const { base_interval_ns: baseNs, horizon_ns: horizonNs } = result.meta;
  const [picked, setPicked] = useState<number | null>(null); // ns; null: suggested
  const intervals = returnIntervals(baseNs);
  const interval = intervals.find((iv) => iv.ns === picked) ?? suggestInterval(intervals, horizonNs);

  return (
    <section className="panel panel--wide">
      <div className="realism-head">
        <h3>Market realism</h3>
        <div className="toolbar" role="group" aria-label="Return interval">
          {intervals.map((iv) => (
            <button
              key={iv.ns}
              className={iv.ns === interval.ns ? 'active' : undefined}
              aria-pressed={iv.ns === interval.ns}
              onClick={() => setPicked(iv.ns)}
            >
              {iv.label}
            </button>
          ))}
        </div>
      </div>

      {result.complete ? (
        <RealismResult mid={result.series.mid} factor={interval.ns / baseNs} interval={interval.label} />
      ) : (
        <p className="panel-empty">Available when the run completes</p>
      )}
    </section>
  );
}

interface RealismResultProps {
  mid: number[];
  factor: number; // buckets per return
  interval: string;
}

function RealismResult({ mid, factor, interval }: RealismResultProps) {
  const returns = useMemo(() => logReturns(mid, factor), [mid, factor]);
  const realism = useMemo(() => measureRealism(returns), [returns]);

  if (!realism) {
    return (
      <p className="panel-empty">
        {returns.length} returns: too few to tell anything, or the price never moved. Run longer or choose a shorter
        interval.
      </p>
    );
  }
  const undecided = [realism.fatTails, realism.unpredictable, realism.clustering].some((c) => c.verdict === 'unknown');
  return (
    <>
      <Checks realism={realism} />
      <AutocorrelationChart realism={realism} interval={interval} />
      <p className="panel-note">
        {fmtInt(realism.returns)} returns of the mid, {fmtPct(realism.zeros)} of them zero.
        {undecided && realism.returns < RETURNS_NEEDED && ` Every check needs about ${fmtInt(RETURNS_NEEDED)}: run longer.`}
      </p>
    </>
  );
}

const VERDICTS: Record<Verdict, string> = { yes: 'Yes', no: 'No', unknown: 'Too short to tell' };

function Checks({ realism: { fatTails, unpredictable, clustering } }: { realism: Realism }) {
  return (
    <div className="table-scroll">
      <table className="data-table realism-table">
        <thead>
          <tr>
            <th>Real markets have</th>
            <th className="realism-verdict">This run</th>
            <th>Measured</th>
          </tr>
        </thead>
        <tbody>
          <Check
            name="Fat tails"
            hint="Large moves are far more common than in a normal distribution"
            verdict={fatTails.verdict}
            measured={`Excess kurtosis ${fmtNum(fatTails.kurtosis)}`}
            compare={`Normal returns on this tick size: ${fmtNum(fatTails.fromTicks)}`}
          />
          <Check
            name="Unpredictable returns"
            hint="Past returns say almost nothing about the next one"
            verdict={unpredictable.verdict}
            measured={`Autocorrelation up to ${fmtSigned(unpredictable.correlation)}, at lag ${unpredictable.lag}`}
            compare="Real markets: close to 0"
          />
          <Check
            name="Volatility clustering"
            hint="Large moves follow large moves, for a long time"
            verdict={clustering.verdict}
            measured={`Autocorrelation of the size ${fmtSigned(clustering.correlation)}, over lags 11 to 20`}
            compare="Real markets: positive and slow to fade"
          />
        </tbody>
      </table>
    </div>
  );
}

interface CheckProps {
  name: string;
  hint: string;
  verdict: Verdict;
  measured: string;
  compare: string;
}

function Check({ name, hint, verdict, measured, compare }: CheckProps) {
  return (
    <tr>
      <td>
        {name}
        <span className="field-hint">{hint}</span>
      </td>
      <td className="realism-verdict">{VERDICTS[verdict]}</td>
      <td>
        {measured}
        <span className="field-hint">{compare}</span>
      </td>
    </tr>
  );
}

const WIDTH = 720;
const HEIGHT = 240;
const LEFT = 44;
const RIGHT = 12;
const TOP = 10;
const BOTTOM = 40;

function AutocorrelationChart({ realism, interval }: { realism: Realism; interval: string }) {
  const [lag, setLag] = useState<number | null>(null);
  const { acf, absAcf, acfBand } = realism;
  const all = [...acf, ...absAcf, ...acfBand, ...acfBand.map((b) => -b)];
  // Whole tenths; every second one is labelled when there are many
  const low = Math.floor(Math.min(...all) * 10);
  const high = Math.ceil(Math.max(...all) * 10);
  const step = high - low > 6 ? 2 : 1;
  const ticks = Array.from({ length: high - low + 1 }, (_, i) => low + i).filter((t) => t % step === 0);

  const width = WIDTH - LEFT - RIGHT;
  const x = (k: number) => LEFT + ((k - 1) / (acf.length - 1)) * width;
  const y = (v: number) => TOP + ((high / 10 - v) / ((high - low) / 10)) * (HEIGHT - TOP - BOTTOM);
  const line = (values: number[]) => values.map((v, i) => `${i === 0 ? 'M' : 'L'}${x(i + 1)},${y(v)}`).join('');

  const follow = (e: React.PointerEvent<SVGRectElement>) => {
    const box = e.currentTarget.getBoundingClientRect();
    const k = 1 + Math.round(((e.clientX - box.left) / box.width) * (acf.length - 1));
    setLag(Math.min(Math.max(k, 1), acf.length));
  };
  const at = (values: number[]) => (lag === null ? '' : ` ${fmtSigned(values[lag - 1])}`);

  return (
    <figure className="realism-chart">
      <figcaption>
        <span>{lag === null ? 'Autocorrelation' : `Lag ${lag}`}</span>
        <span>
          <i className="realism-key" style={{ background: RETURNS_COLOR }} />
          Returns{at(acf)}
        </span>
        <span>
          <i className="realism-key" style={{ background: SIZE_COLOR }} />
          Size of returns{at(absAcf)}
        </span>
        <span>
          <i className="realism-key realism-key--band" />
          Unpredictable returns, 95%
        </span>
      </figcaption>
      <div className="table-scroll">
        <svg
          viewBox={`0 0 ${WIDTH} ${HEIGHT}`}
          role="img"
          aria-label={`Autocorrelation of returns and of their size, lags 1 to ${acf.length}. The checks are in the table above.`}
        >
          {ticks.map((t) => (
            <g key={t}>
              <line
                className={t === 0 ? 'realism-zero' : 'realism-grid'}
                x1={LEFT}
                x2={WIDTH - RIGHT}
                y1={y(t / 10)}
                y2={y(t / 10)}
              />
              <text x={LEFT - 8} y={y(t / 10) + 4} textAnchor="end">
                {(t / 10).toFixed(1)}
              </text>
            </g>
          ))}
          <path
            className="realism-band"
            d={`${line(acfBand)}${acfBand.map((_, i) => `L${x(acf.length - i)},${y(-acfBand[acf.length - 1 - i])}`).join('')}Z`}
          />
          {[1, 10, 20, 30, 40, 50].map((k) => (
            <text key={k} x={x(k)} y={HEIGHT - BOTTOM + 16} textAnchor="middle">
              {k}
            </text>
          ))}
          <text x={LEFT + width / 2} y={HEIGHT - 6} textAnchor="middle">
            Lag, in steps of {interval}
          </text>
          <path className="realism-line" style={{ stroke: SIZE_COLOR }} d={line(absAcf)} />
          <path className="realism-line" style={{ stroke: RETURNS_COLOR }} d={line(acf)} />
          {lag !== null && (
            <g>
              <line className="realism-cursor" x1={x(lag)} x2={x(lag)} y1={TOP} y2={HEIGHT - BOTTOM} />
              <circle cx={x(lag)} cy={y(absAcf[lag - 1])} r={4} fill={SIZE_COLOR} />
              <circle cx={x(lag)} cy={y(acf[lag - 1])} r={4} fill={RETURNS_COLOR} />
            </g>
          )}
          <rect
            x={LEFT}
            y={TOP}
            width={width}
            height={HEIGHT - TOP - BOTTOM}
            fill="transparent"
            onPointerMove={follow}
            onPointerLeave={() => setLag(null)}
          />
        </svg>
      </div>
    </figure>
  );
}
