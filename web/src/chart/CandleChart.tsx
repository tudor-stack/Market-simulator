import { useEffect, useRef } from 'react';
import {
  CandlestickSeries,
  ColorType,
  createChart,
  HistogramSeries,
  type IChartApi,
  type ISeriesApi,
  type UTCTimestamp,
} from 'lightweight-charts';
import type { Bar } from './aggregate';
import { formatSimTime, nsToChartTime, priceDecimals } from './format';

const UP = '#26a69a';
const DOWN = '#ef5350';

interface Props {
  bars: Bar[];
  intervalNs: number;
  priceScale: number;
  tickSize: number;
  follow?: boolean;
}

export function CandleChart({ bars, intervalNs, priceScale, tickSize, follow = false }: Props) {
  const containerRef = useRef<HTMLDivElement>(null);
  const chartRef = useRef<IChartApi | null>(null);
  const candlesRef = useRef<ISeriesApi<'Candlestick'> | null>(null);
  const volumeRef = useRef<ISeriesApi<'Histogram'> | null>(null);

  useEffect(() => {
    const chart = createChart(containerRef.current!, {
      autoSize: true,
      layout: {
        background: { type: ColorType.Solid, color: 'transparent' },
        textColor: '#9ca3af',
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

    volumeRef.current = chart.addSeries(HistogramSeries, {
      priceScaleId: 'volume',
      priceFormat: { type: 'volume' },
      lastValueVisible: false,
      priceLineVisible: false,
    });
    chart.priceScale('volume').applyOptions({ scaleMargins: { top: 0.8, bottom: 0 } });

    chartRef.current = chart;
    return () => {
      chart.remove();
      chartRef.current = null;
    };
  }, []);

  useEffect(() => {
    const chart = chartRef.current!;
    const withTenths = intervalNs < 1e9;
    const label = (time: unknown) => formatSimTime(time as number, withTenths);
    chart.applyOptions({
      localization: { timeFormatter: label },
      timeScale: { timeVisible: true, tickMarkFormatter: label },
    });
    candlesRef.current!.applyOptions({
      priceFormat: {
        type: 'price',
        precision: priceDecimals(priceScale),
        minMove: tickSize / priceScale,
      },
    });
  }, [intervalNs, priceScale, tickSize]);

  useEffect(() => {
    const toPrice = (ticks: number) => ticks / priceScale;
    candlesRef.current!.setData(
      bars.map((b) => ({
        time: nsToChartTime(b.t) as UTCTimestamp,
        open: toPrice(b.o),
        high: toPrice(b.h),
        low: toPrice(b.l),
        close: toPrice(b.c),
      })),
    );
    volumeRef.current!.setData(
      bars.map((b) => ({
        time: nsToChartTime(b.t) as UTCTimestamp,
        value: b.v,
        color: b.c >= b.o ? `${UP}80` : `${DOWN}80`,
      })),
    );
    if (follow) chartRef.current!.timeScale().fitContent();
  }, [bars, priceScale, follow]);

  useEffect(() => {
    chartRef.current!.timeScale().fitContent();
  }, [intervalNs]);

  return <div ref={containerRef} className="candle-chart" />;
}
