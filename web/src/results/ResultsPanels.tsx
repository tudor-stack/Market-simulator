import type { SimResult } from '../api/types';
import { AgentsTable } from './AgentsTable';
import { EnginePanel } from './EnginePanel';
import { MarketQualityPanel } from './MarketQualityPanel';
import { RealismPanel } from './RealismPanel';

interface Props {
  result: SimResult;
}

export function ResultsPanels({ result }: Props) {
  return (
    <div className="results">
      {result.warnings.length > 0 && (
        <section className="panel panel--wide panel--warning">
          <h3>Warnings</h3>
          <ul>
            {result.warnings.map((w) => (
              <li key={w.code}>
                <code>{w.code}</code> {w.message}
              </li>
            ))}
          </ul>
        </section>
      )}
      <MarketQualityPanel quality={result.market_quality} />
      <AgentsTable agents={result.agents} />
      <RealismPanel result={result} />
      <EnginePanel engine={result.engine} />
    </div>
  );
}
