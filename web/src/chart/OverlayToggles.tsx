import type { Overlays } from './CandleChart';

const OPTIONS: { key: keyof Overlays; label: string; hint: string }[] = [
  { key: 'fundamental', label: 'V(t)', hint: 'Hidden true value the informed traders estimate' },
  { key: 'mid', label: 'Mid', hint: 'Midpoint between best bid and best ask' },
  { key: 'liquidity', label: 'Liquidity', hint: 'Spread, top-of-book depth and imbalance panes' },
];

interface Props {
  value: Overlays;
  onChange: (value: Overlays) => void;
}

export function OverlayToggles({ value, onChange }: Props) {
  return (
    <div className="overlay-toggles" role="group" aria-label="Chart overlays">
      {OPTIONS.map(({ key, label, hint }) => (
        <label key={key} title={hint}>
          <input
            type="checkbox"
            checked={value[key]}
            onChange={(e) => onChange({ ...value, [key]: e.target.checked })}
          />
          {label}
        </label>
      ))}
    </div>
  );
}
