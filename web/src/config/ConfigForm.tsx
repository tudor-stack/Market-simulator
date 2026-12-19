import type { AgentType, Allocation, Population, SimConfig, Threading } from '../api/types';
import { NumberField } from './NumberField';
import { countPath, type ConfigErrors } from './validate';

const MINUTE_NS = 60e9;

const HORIZONS: { label: string; ns: number }[] = [
  { label: '1 min', ns: MINUTE_NS },
  { label: '5 min', ns: 5 * MINUTE_NS },
  { label: '15 min', ns: 15 * MINUTE_NS },
  { label: '1 h', ns: 60 * MINUTE_NS },
  { label: '6 h', ns: 360 * MINUTE_NS },
  { label: '24 h', ns: 1_440 * MINUTE_NS },
];

const AGENT_LABELS: Record<AgentType, string> = {
  noise: 'Noise traders',
  market_maker: 'Market makers',
  informed: 'Informed traders',
  momentum: 'Momentum traders',
};

interface Props {
  config: SimConfig;
  errors: ConfigErrors;
  disabled: boolean;
  onChange: (config: SimConfig) => void;
  onRandomSeed: () => void;
  onReset: () => void;
}

// Edits the parameters that matter most for an experiment. Everything else
// (latencies, strategy parameters, instrument details) keeps the defaults.
export function ConfigForm({ config, errors, disabled, onChange, onRandomSeed, onReset }: Props) {
  const set = <K extends keyof SimConfig>(key: K, value: SimConfig[K]) =>
    onChange({ ...config, [key]: value });

  const setCount = (type: AgentType, count: number) =>
    set(
      'populations',
      config.populations.map((p): Population => (p.type === type ? { ...p, count } : p)),
    );

  return (
    <form className="config-form" onSubmit={(e) => e.preventDefault()}>
      <fieldset disabled={disabled}>
        <legend>Simulation</legend>
        <div className="field-row">
          <NumberField
            label="Seed"
            value={config.seed}
            step={1}
            error={errors.seed}
            onChange={(seed) => set('seed', seed)}
            hint="Same seed and config give the same result"
          />
          <button type="button" className="field-button" onClick={onRandomSeed}>
            Random
          </button>
        </div>
        <div className="field">
          <label htmlFor="horizon">Duration</label>
          <select
            id="horizon"
            value={config.horizon_ns}
            onChange={(e) => set('horizon_ns', Number(e.target.value))}
          >
            {HORIZONS.map((h) => (
              <option key={h.ns} value={h.ns}>
                {h.label}
              </option>
            ))}
          </select>
        </div>
      </fieldset>

      <fieldset disabled={disabled}>
        <legend>Market</legend>
        <NumberField
          label="Initial price"
          unit="ticks"
          step={1}
          value={config.instrument.initial_price}
          error={errors['instrument.initial_price']}
          onChange={(initial_price) => set('instrument', { ...config.instrument, initial_price })}
        />
        <NumberField
          label="Volatility"
          unit="/ s"
          step={0.0001}
          value={config.fundamental.volatility_per_sec}
          error={errors['fundamental.volatility_per_sec']}
          onChange={(volatility_per_sec) =>
            set('fundamental', { ...config.fundamental, volatility_per_sec })
          }
          hint="Per-second volatility of the hidden value V(t)"
        />
        <NumberField
          label="Jump rate"
          unit="/ s"
          step={0.01}
          value={config.fundamental.jump_rate_per_sec}
          error={errors['fundamental.jump_rate_per_sec']}
          onChange={(jump_rate_per_sec) =>
            set('fundamental', { ...config.fundamental, jump_rate_per_sec })
          }
          hint="Average number of sudden jumps in V(t) per second"
        />
        <NumberField
          label="Jump size"
          unit="ticks"
          step={1}
          value={config.fundamental.jump_size}
          error={errors['fundamental.jump_size']}
          onChange={(jump_size) => set('fundamental', { ...config.fundamental, jump_size })}
        />
      </fieldset>

      <fieldset disabled={disabled}>
        <legend>Agents</legend>
        {config.populations.map((p) => (
          <NumberField
            key={p.type}
            label={AGENT_LABELS[p.type]}
            step={1}
            value={p.count}
            error={errors[countPath(p.type)]}
            onChange={(count) => setCount(p.type, count)}
          />
        ))}
        {errors.populations && <p className="field-error">{errors.populations}</p>}
      </fieldset>

      <fieldset disabled={disabled}>
        <legend>Rules</legend>
        <div className="field">
          <label htmlFor="allocation">Allocation</label>
          <select
            id="allocation"
            value={config.rules.allocation}
            onChange={(e) =>
              set('rules', { ...config.rules, allocation: e.target.value as Allocation })
            }
          >
            <option value="price_time">Price-time (FIFO)</option>
            <option value="pro_rata">Pro-rata</option>
          </select>
        </div>
        <NumberField
          label="Maker fee"
          unit="bps"
          step={0.1}
          value={config.rules.maker_fee_bps}
          error={errors['rules.maker_fee_bps']}
          onChange={(maker_fee_bps) => set('rules', { ...config.rules, maker_fee_bps })}
          hint="Negative = rebate paid to makers"
        />
        <NumberField
          label="Taker fee"
          unit="bps"
          step={0.1}
          value={config.rules.taker_fee_bps}
          error={errors['rules.taker_fee_bps']}
          onChange={(taker_fee_bps) => set('rules', { ...config.rules, taker_fee_bps })}
        />
      </fieldset>

      <fieldset disabled={disabled}>
        <legend>Engine</legend>
        <div className="field">
          <label htmlFor="threading">Threading</label>
          <select
            id="threading"
            value={config.engine.threading}
            onChange={(e) => set('engine', { threading: e.target.value as Threading })}
          >
            <option value="A">A: monolithic, one thread</option>
            <option value="B">B: pipelined, SPSC rings</option>
            <option value="C">C: sharded engines</option>
            <option value="D">D: shared book + mutex</option>
          </select>
        </div>
      </fieldset>

      <button type="button" className="link-button" onClick={onReset} disabled={disabled}>
        Reset to defaults
      </button>
    </form>
  );
}
