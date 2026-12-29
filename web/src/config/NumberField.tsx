import { useId, useState, type ReactNode } from 'react';

interface Props {
  label: ReactNode;
  value: number;
  onChange: (value: number) => void; // NaN while the text is not a number
  error?: string;
  unit?: string;
  step?: number;
  disabled?: boolean;
  hint?: string;
}

// Keeps the typed text locally so partial input like "0." or "-" is not
// overwritten while editing. To reset the field, remount it (change `key`).
export function NumberField({ label, value, onChange, error, unit, step, disabled, hint }: Props) {
  const id = useId();
  const [text, setText] = useState(Number.isFinite(value) ? String(value) : '');

  return (
    <div className={`field${error ? ' field--invalid' : ''}`}>
      <label htmlFor={id} title={hint}>
        {label}
      </label>
      <div className="field-input">
        <input
          id={id}
          type="number"
          inputMode="decimal"
          value={text}
          step={step ?? 'any'}
          disabled={disabled}
          aria-invalid={error ? true : undefined}
          onChange={(e) => {
            setText(e.target.value);
            onChange(e.target.value.trim() === '' ? NaN : Number(e.target.value));
          }}
        />
        {unit && <span className="field-unit">{unit}</span>}
      </div>
      {error && <span className="field-error">{error}</span>}
    </div>
  );
}
