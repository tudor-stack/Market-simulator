import { useEffect, useMemo, useRef, useState } from 'react';
import {
  ColorType,
  createChart,
  LineSeries,
  type IChartApi,
  type ISeriesApi,
  type LineData,
  type UTCTimestamp,
} from 'lightweight-charts';
import { formatSimTime, nsToChartTime, priceDecimals } from '../chart/format';
import { fmtNum, fmtSigned } from '../results/format';
import { chartInterval, midPoints, type Point } from './compareRuns';
import type { SavedRun } from './history';

// Distinct with color blindness, and readable on the light and dark background
const BASELINE = '#2a78d6';
const OTHER = '#eb6834';

const toLine = (points: Point[]) =>
  points.map((p) => ({ time: nsToChartTime(p.t) as UTCTimestamp, value: p.price }));

interface Hover {
  time: number;
  baseline: number | null; // null where that run has already ended
  other: number | null;
}

// Mid price of two runs on the same axes. The legend shows the values under
// the crosshair.
export function CompareChart({ baseline, other }: { baseline: SavedRun; other: SavedRun }) {
  const containerRef = useRef<HTMLDivElement>(null);
  const chartRef = useRef<IChartApi | null>(null);
  const baselineRef = useRef<ISeriesApi<'Line'> | null>(null);
  const otherRef = useRef<ISeriesApi<'Line'> | null>(null);
  const [hover, setHover] = useState<Hover | null>(null);

  const intervalNs = chartInterval(baseline, other);
  const decimals = priceDecimals(baseline.meta.price_scale);
  const data = useMemo(
    () => ({ baseline: toLine(midPoints(baseline, intervalNs)), other: toLine(midPoints(other, intervalNs)) }),
    [baseline, other, intervalNs],
  );

  useEffect(() => {
    const chart = createChart(containerRef.current!, {
      autoSize: true,
      layout: { background: { type: ColorType.Solid, color: 'transparent' }, textColor: '#9ca3af' },
      grid: {
        vertLines: { visible: false },
        horzLines: { color: 'rgba(156, 163, 175, 0.15)' },
      },
      timeScale: { borderVisible: false },
      rightPriceScale: { borderVisible: false },
    });
    const line = { lineWidth: 2 as const, priceLineVisible: false, lastValueVisible: false };
    const a = chart.addSeries(LineSeries, { ...line, color: BASELINE });
    const b = chart.addSeries(LineSeries, { ...line, color: OTHER });
    chart.subscribeCrosshairMove((param) => {
      if (param.time === undefined) {
        setHover(null);
        return;
      }
      const at = (s: ISeriesApi<'Line'>) => (param.seriesData.get(s) as LineData | undefined)?.value ?? null;
      setHover({ time: param.time as number, baseline: at(a), other: at(b) });
    });
    chartRef.current = chart;
    baselineRef.current = a;
    otherRef.current = b;
    return () => {
      chart.remove();
      chartRef.current = null;
    };
  }, []);

  useEffect(() => {
    const chart = chartRef.current!;
    const label = (t: unknown) => formatSimTime(t as number, intervalNs < 1e9);
    chart.applyOptions({
      localization: { timeFormatter: label },
      timeScale: { timeVisible: true, tickMarkFormatter: label },
    });
    const priceFormat = { type: 'price' as const, precision: decimals, minMove: 1 / 10 ** decimals };
    baselineRef.current!.applyOptions({ priceFormat });
    otherRef.current!.applyOptions({ priceFormat });
    baselineRef.current!.setData(data.baseline);
    otherRef.current!.setData(data.other);
    chart.timeScale().fitContent();
  }, [data, decimals, intervalNs]);

  const value = (x: number | null | undefined) => (x == null ? '' : fmtNum(x, decimals));
  return (
    <>
      <div className="compare-legend">
        <LegendItem color={BASELINE} label={`#${baseline.id} baseline`} value={value(hover?.baseline)} />
        <LegendItem color={OTHER} label={`#${other.id} compared`} value={value(hover?.other)} />
        {hover && (
          <span>
            {hover.baseline !== null && hover.other !== null && (
              <>difference {fmtSigned(hover.other - hover.baseline, decimals)} </>
            )}
            at {formatSimTime(hover.time, intervalNs < 1e9)}
          </span>
        )}
      </div>
      <div
        ref={containerRef}
        className="compare-chart"
        role="img"
        aria-label={`Mid price of run ${baseline.id} and run ${other.id}`}
      />
    </>
  );
}

function LegendItem({ color, label, value }: { color: string; label: string; value: string }) {
  return (
    <span>
      <i style={{ background: color }} />
      {label} <b>{value}</b>
    </span>
  );
}
