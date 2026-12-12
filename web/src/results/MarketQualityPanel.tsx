import type { MarketQuality } from '../api/types';
import { fmtDuration, fmtNum, fmtPct } from './format';

interface Props {
  quality: MarketQuality | null;
}

export function MarketQualityPanel({ quality }: Props) {
  return (
    <section className="panel">
      <h3>Market quality</h3>
      {quality ? (
        <dl className="metrics">
          <Metric label="Time-weighted spread" value={`${fmtNum(quality.time_weighted_spread_ticks)} ticks`} />
          <Metric label="Effective spread" value={`${fmtNum(quality.effective_spread_bps)} bps`} />
          <Metric label="Realized spread" value={`${fmtNum(quality.realized_spread_bps)} bps`} />
          <Metric
            label="Adverse selection"
            value={`${fmtNum(quality.effective_spread_bps - quality.realized_spread_bps)} bps`}
            hint="effective - realized spread"
          />
          <Metric label="Price efficiency (RMSE vs V)" value={`${fmtNum(quality.price_efficiency_rmse)} ticks`} />
          <Metric label="Realized volatility" value={fmtNum(quality.realized_volatility, 5)} />
          <Metric label="Fill ratio" value={fmtPct(quality.fill_ratio)} />
          <Metric label="Median time to fill" value={fmtDuration(quality.median_time_to_fill_ns)} />
        </dl>
      ) : (
        <p className="panel-empty">Available when the run completes</p>
      )}
    </section>
  );
}

function Metric({ label, value, hint }: { label: string; value: string; hint?: string }) {
  return (
    <div className="metric">
      <dt title={hint}>{label}</dt>
      <dd>{value}</dd>
    </div>
  );
}
