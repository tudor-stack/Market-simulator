import type { AgentStats, AgentType } from '../api/types';
import { fmtInt, fmtNum, fmtPct, fmtSigned } from './format';

const NAMES: Record<AgentType, string> = {
  noise: 'Noise',
  market_maker: 'Market maker',
  informed: 'Informed',
  momentum: 'Momentum',
};

interface Props {
  agents: AgentStats[] | null;
}

export function AgentsTable({ agents }: Props) {
  return (
    <section className="panel panel--wide">
      <h3>Agents</h3>
      {agents ? (
        <div className="table-scroll">
          <table className="data-table">
            <thead>
              <tr>
                <th>Type</th>
                <th>Count</th>
                <th>P&amp;L total</th>
                <th>P&amp;L mean</th>
                <th>P&amp;L std</th>
                <th>P&amp;L p5 / p95</th>
                <th>Volume</th>
                <th>Fill ratio</th>
                <th title="Positive = paid, negative = rebate received">Fees</th>
                <th title="Average mid move 1 s after their fills; negative = adversely selected">
                  Markout 1s
                </th>
              </tr>
            </thead>
            <tbody>
              {agents.map((a) => (
                <tr key={a.type}>
                  <td>{NAMES[a.type]}</td>
                  <td>{fmtInt(a.count)}</td>
                  <td className={sign(a.pnl_total)}>{fmtSigned(a.pnl_total)}</td>
                  <td className={sign(a.pnl_mean)}>{fmtSigned(a.pnl_mean)}</td>
                  <td>{fmtNum(a.pnl_std)}</td>
                  <td>
                    {fmtNum(a.pnl_p5)} / {fmtNum(a.pnl_p95)}
                  </td>
                  <td>{fmtInt(a.volume)}</td>
                  <td>{fmtPct(a.fill_ratio)}</td>
                  <td>{fmtSigned(a.fees_paid)}</td>
                  <td className={sign(a.markout_1s_ticks)}>{fmtSigned(a.markout_1s_ticks)} ticks</td>
                </tr>
              ))}
            </tbody>
          </table>
        </div>
      ) : (
        <p className="panel-empty">Available when the run completes</p>
      )}
    </section>
  );
}

function sign(x: number): string | undefined {
  if (x > 0) return 'pos';
  if (x < 0) return 'neg';
  return undefined;
}
