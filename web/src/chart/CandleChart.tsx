import { useEffect, useRef } from 'react';
import {
  BaselineSeries,
  CandlestickSeries,
  ColorType,
  createChart,
  HistogramSeries,
  LineSeries,
  LineStyle,
  type IChartApi,
  type ISeriesApi,
  type UTCTimestamp,
} from 'lightweight-charts';
import type { Series } from '../api/types';
import type { Bar } from './aggregate';
import { formatSimTime, nsToChartTime, priceDecimals } from './format';

const UP = '#26a69a';
const DOWN = '#ef5350';
const FUNDAMENTAL = '#f59e0b';
const MID = '#60a5fa';
const SPREAD = '#a78bfa';

export interface Overlays {
  fundamental: boolean; // V(t) line on the price pane
  mid: boolean; // mid price line on the price pane
  liquidity: boolean; // spread, depth and imbalance panes under the price
}

interface Props {
  bars: Bar[];
  series: Series; // sampled like the bars: index i belongs to bar i
  overlays: Overlays;
  intervalNs: number;
  priceScale: number; // ticks / priceScale = display price
  tickSize: number;
  follow?: boolean; // keep the whole run in view as bars are added
}

interface LiquiditySeries {
  spread: ISeriesApi<'Line'>;
  depthBid: ISeriesApi<'Line'>;
  depthAsk: ISeriesApi<'Line'>;
  imbalance: ISeriesApi<'Baseline'>;
}

const time = (b: Bar) => nsToChartTime(b.t) as UTCTimestamp;

// Price pane on top; with `liquidity`, three short panes below it share the
// time axis and zoom: spread, top-of-book depth, imbalance.
export function CandleChart({
  bars,
  series,
  overlays,
  intervalNs,
  priceScale,
  tickSize,
  follow = false,
}: Props) {
  const containerRef = useRef<HTMLDivElement>(null);
  const chartRef = useRef<IChartApi | null>(null);
  const candlesRef = useRef<ISeriesApi<'Candlestick'> | null>(null);
  const volumeRef = useRef<ISeriesApi<'Histogram'> | null>(null);
  const fundamentalRef = useRef<ISeriesApi<'Line'> | null>(null);
  const midRef = useRef<ISeriesApi<'Line'> | null>(null);
  const liquidityRef = useRef<LiquiditySeries | null>(null);
  const wasFollowingRef = useRef(false);

  // Create the chart and the price pane once
  useEffect(() => {
    const chart = createChart(containerRef.current!, {
      autoSize: true,
      layout: {
        background: { type: ColorType.Solid, color: 'transparent' },
        textColor: '#9ca3af',
        panes: { separatorColor: 'rgba(156, 163, 175, 0.25)' },
      },
      grid: {
        vertLines: { color: 'rgba(156, 163, 175, 0.15)' },
        horzLines: { color: 'rgba(156, 163, 175, 0.15)' },
      },
      timeScale: { borderVisible: false },
      rightPriceScale: { borderVisible: false },
    });

    candlesRef.current = chart.addSeries(CandlestickSeries, {
      upColor: UP,
      downColor: DOWN,
      borderVisible: false,
      wickUpColor: UP,
      wickDownColor: DOWN,
    });

    // Volume as an overlay in the bottom 20% of the price pane
    volumeRef.current = chart.addSeries(HistogramSeries, {
      priceScaleId: 'volume',
      priceFormat: { type: 'volume' },
      lastValueVisible: false,
      priceLineVisible: false,
    });
    chart.priceScale('volume').applyOptions({ scaleMargins: { top: 0.8, bottom: 0 } });

    fundamentalRef.current = chart.addSeries(LineSeries, {
      color: FUNDAMENTAL,
      lineWidth: 2,
      lineStyle: LineStyle.Dashed,
      title: 'V(t)',
      priceLineVisible: false,
      crosshairMarkerVisible: false,
    });

    midRef.current = chart.addSeries(LineSeries, {
      color: MID,
      lineWidth: 1,
      title: 'Mid',
      priceLineVisible: false,
      crosshairMarkerVisible: false,
    });

    chartRef.current = chart;
    return () => {
      chart.remove();
      chartRef.current = null;
      liquidityRef.current = null;
    };
  }, []);

  // Liquidity panes exist only while shown, so hiding them gives the space back
  useEffect(() => {
    const chart = chartRef.current!;
    if (overlays.liquidity && !liquidityRef.current) {
      const line = { lineWidth: 1 as const, priceLineVisible: false, lastValueVisible: true };
      liquidityRef.current = {
        spread: chart.addSeries(
          LineSeries,
          { ...line, color: SPREAD, title: 'Spread', priceFormat: { type: 'price', precision: 1, minMove: 0.1 } },
          1,
        ),
        depthBid: chart.addSeries(LineSeries, { ...line, color: UP, title: 'Bid depth', priceFormat: { type: 'volume' } }, 2),
        depthAsk: chart.addSeries(LineSeries, { ...line, color: DOWN, title: 'Ask depth', priceFormat: { type: 'volume' } }, 2),
        imbalance: chart.addSeries(
          BaselineSeries,
          {
            baseValue: { type: 'price', price: 0 },
            topLineColor: UP,
            bottomLineColor: DOWN,
            topFillColor1: `${UP}40`,
            topFillColor2: `${UP}05`,
            bottomFillColor1: `${DOWN}05`,
            bottomFillColor2: `${DOWN}40`,
            lineWidth: 1,
            title: 'Imbalance',
            priceLineVisible: false,
            priceFormat: { type: 'price', precision: 2, minMove: 0.01 },
          },
          3,
        ),
      };
      const panes = chart.panes();
      panes[0].setStretchFactor(3);
      for (const pane of panes.slice(1)) pane.setStretchFactor(1);
    } else if (!overlays.liquidity && liquidityRef.current) {
      for (const s of Object.values(liquidityRef.current)) chart.removeSeries(s);
      liquidityRef.current = null;
    }
  }, [overlays.liquidity]);

  useEffect(() => {
    fundamentalRef.current!.applyOptions({ visible: overlays.fundamental });
    midRef.current!.applyOptions({ visible: overlays.mid });
  }, [overlays.fundamental, overlays.mid]);

  // Axis labels and price precision depend on the interval and instrument
  useEffect(() => {
    const chart = chartRef.current!;
    const withTenths = intervalNs < 1e9;
    const label = (t: unknown) => formatSimTime(t as number, withTenths);
    chart.applyOptions({
      localization: { timeFormatter: label },
      timeScale: { timeVisible: true, tickMarkFormatter: label },
    });
    const priceFormat = {
      type: 'price' as const,
      precision: priceDecimals(priceScale),
      minMove: tickSize / priceScale,
    };
    candlesRef.current!.applyOptions({ priceFormat });
    fundamentalRef.current!.applyOptions({ priceFormat });
    midRef.current!.applyOptions({ priceFormat });
  }, [intervalNs, priceScale, tickSize]);

  // Push data whenever the bars change
  useEffect(() => {
    const toPrice = (ticks: number) => ticks / priceScale;
    candlesRef.current!.setData(
      bars.map((b) => ({ time: time(b), open: toPrice(b.o), high: toPrice(b.h), low: toPrice(b.l), close: toPrice(b.c) })),
    );
    volumeRef.current!.setData(
      bars.map((b) => ({ time: time(b), value: b.v, color: b.c >= b.o ? `${UP}80` : `${DOWN}80` })),
    );

    // One point per bar from a sampled column; extra values are ignored
    const points = (column: number[], scale = 1) =>
      bars.map((b, i) => ({ time: time(b), value: column[i] / scale }));
    fundamentalRef.current!.setData(points(series.fundamental, priceScale));
    midRef.current!.setData(points(series.mid, priceScale));

    const liquidity = liquidityRef.current;
    if (liquidity) {
      liquidity.spread.setData(points(series.spread_ticks));
      liquidity.depthBid.setData(points(series.depth_bid));
      liquidity.depthAsk.setData(points(series.depth_ask));
      liquidity.imbalance.setData(points(series.imbalance));
    }

    // Fit while following, and once more for the update that ends it (the
    // final result arrives together with the switch to follow = false)
    if (follow || wasFollowingRef.current) chartRef.current!.timeScale().fitContent();
    wasFollowingRef.current = follow;
  }, [bars, series, priceScale, follow, overlays.liquidity]);

  // Show the whole run again after switching interval
  useEffect(() => {
    chartRef.current!.timeScale().fitContent();
  }, [intervalNs]);

  return (
    <div
      ref={containerRef}
      className={`candle-chart${overlays.liquidity ? ' candle-chart--with-liquidity' : ''}`}
    />
  );
}
