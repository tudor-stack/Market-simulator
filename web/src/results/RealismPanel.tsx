import { useMemo, useState } from 'react';
import type { SimResult } from '../api/types';
import { fmtInt, fmtNum, fmtPct, fmtSigned } from './format';
import { imbalancePairs, measureImbalance, PAIRS_NEEDED, type ImbalanceCheck } from './imbalance';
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
const PLUS_MINUS = '\u00b1';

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
        <RealismResult series={result.series} factor={interval.ns / baseNs} interval={interval.label} />
      ) : (
        <p className="panel-empty">Available when the run completes</p>
      )}
    </section>
  );
}

interface RealismResultProps {
  series: SimResult['series'];
  factor: number; // buckets per return
  interval: string;
}

function RealismResult({ series, factor, interval }: RealismResultProps) {
  const returns = useMemo(() => logReturns(series.mid, factor), [series, factor]);
  const realism = useMemo(() => measureRealism(returns), [returns]);
  const imbalance = useMemo(() => measureImbalance(imbalancePairs(series, factor)), [series, factor]);

  if (!realism) {
    return (
      <p className="panel-empty">
        {returns.length} returns: too few to tell anything, or the price never moved. Run longer or choose a shorter
        interval.
      </p>
    );
  }
  const undecided = [realism.fatTails, realism.unpredictable, realism.clustering].some((c) => c.verdict === 'unknown');
  const needed = [
    ...(undecided && returns.length < RETURNS_NEEDED
      ? [`The first three checks need about ${fmtInt(RETURNS_NEEDED)}.`]
      : []),
    ...(imbalance?.verdict === 'unknown' && returns.length < PAIRS_NEEDED
      ? [`The imbalance check needs about ${fmtInt(PAIRS_NEEDED)}.`]
      : []),
  ];
  return (
    <>
      <Checks realism={realism} imbalance={imbalance} interval={interval} />
      <AutocorrelationChart realism={realism} interval={interval} />
      {imbalance && <ImbalanceChart check={imbalance} interval={interval} />}
      <p className="panel-note">
        {fmtInt(realism.returns)} returns of the mid, {fmtPct(realism.zeros)} of them zero.
        {needed.length > 0 && ` ${needed.join(' ')} Run longer or choose a shorter interval.`}
      </p>
    </>
  );
}

const VERDICTS: Record<Verdict, string> = { yes: 'Yes', no: 'No', unknown: 'Too short to tell' };

interface ChecksProps {
  realism: Realism;
  imbalance: ImbalanceCheck | null;
  interval: string;
}

function Checks({ realism: { fatTails, unpredictable, clustering }, imbalance, interval }: ChecksProps) {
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
          {imbalance && (
            <Check
              name="Imbalance predicts the next move"
              hint="With more buyers than sellers waiting, the price is more likely to rise"
              verdict={imbalance.verdict}
              measured={`Correlation ${fmtSigned(imbalance.correlation)} with the move over the next ${interval}`}
              compare="Real markets: positive, and strongest over short intervals"
            />
          )}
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

// 1, 2 or 5 times a power of ten
function niceStep(range: number, count: number): number {
  const raw = range / count;
  const power = 10 ** Math.floor(Math.log10(raw));
  return power * (raw / power > 5 ? 10 : raw / power > 2 ? 5 : raw / power > 1 ? 2 : 1);
}

function ImbalanceChart({ check: { levels }, interval }: { check: ImbalanceCheck; interval: string }) {
  const [hover, setHover] = useState<number | null>(null);
  const ends = levels.flatMap(({ move, half }) => [move - half, move + half]);
  const lowest = Math.min(0, ...ends);
  const highest = Math.max(0, ...ends);
  const step = niceStep(highest - lowest || 1, 4);
  const low = Math.floor(lowest / step);
  const high = Math.ceil(highest / step);
  const digits = Math.max(0, -Math.floor(Math.log10(step) + 1e-9));
  const ticks = Array.from({ length: high - low + 1 }, (_, i) => low + i);

  const width = WIDTH - LEFT - RIGHT;
  const x = (imbalance: number) => LEFT + ((imbalance + 1) / 2) * width;
  const y = (move: number) => TOP + ((high - move / step) / (high - low)) * (HEIGHT - TOP - BOTTOM);
  const line = levels.map((l, i) => `${i === 0 ? 'M' : 'L'}${x(l.imbalance)},${y(l.move)}`).join('');
  const shown = hover === null ? null : levels[hover];

  return (
    <figure className="realism-chart">
      <figcaption>
        <span>Average move over the next {interval}, ticks, with its 95% interval</span>
        {shown && (
          <span>
            After imbalance {fmtSigned(shown.imbalance)}: {fmtSigned(shown.move, digits + 1)} {PLUS_MINUS}{' '}
            {fmtNum(shown.half, digits + 1)}
          </span>
        )}
      </figcaption>
      <div className="table-scroll">
        <svg
          viewBox={`0 0 ${WIDTH} ${HEIGHT}`}
          role="img"
          aria-label={`Average move of the price after five levels of imbalance: ${levels
            .map((l) => `${fmtSigned(l.imbalance)}: ${fmtSigned(l.move, digits + 1)}`)
            .join(', ')}`}
        >
          {ticks.map((t) => (
            <g key={t}>
              <line
                className={t === 0 ? 'realism-zero' : 'realism-grid'}
                x1={LEFT}
                x2={WIDTH - RIGHT}
                y1={y(t * step)}
                y2={y(t * step)}
              />
              <text x={LEFT - 8} y={y(t * step) + 4} textAnchor="end">
                {(t * step).toFixed(digits)}
              </text>
            </g>
          ))}
          {[-1, -0.5, 0, 0.5, 1].map((v) => (
            <text
              key={v}
              x={x(v)}
              y={HEIGHT - BOTTOM + 16}
              textAnchor={v === 1 ? 'end' : v === -1 ? 'start' : 'middle'}
            >
              {v === -1 ? '-1, only sellers' : v === 1 ? '1, only buyers' : v}
            </text>
          ))}
          <text x={LEFT + width / 2} y={HEIGHT - 6} textAnchor="middle">
            Imbalance of the top 5 levels before the move, in five equal groups
          </text>
          <path className="realism-line" style={{ stroke: RETURNS_COLOR }} d={line} />
          {levels.map((l, i) => (
            <g key={i} onPointerEnter={() => setHover(i)} onPointerLeave={() => setHover(null)}>
              <path
                className="realism-interval"
                d={`M${x(l.imbalance)},${y(l.move - l.half)}V${y(l.move + l.half)}M${x(l.imbalance) - 5},${y(l.move - l.half)}h10M${x(l.imbalance) - 5},${y(l.move + l.half)}h10`}
              />
              <circle cx={x(l.imbalance)} cy={y(l.move)} r={hover === i ? 6 : 4} fill={RETURNS_COLOR} />
              <circle cx={x(l.imbalance)} cy={y(l.move)} r={16} fill="transparent" />
            </g>
          ))}
        </svg>
      </div>
    </figure>
  );
}
