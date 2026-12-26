import { useId, useRef, useState } from 'react';
import type { ApiSchema, SimConfig } from '../api/types';
import { CONFIG_FILE_NAME, configFromJson, configToJson, listPaths } from './configFile';
import { applyPreset, matchPreset, PRESETS } from './presets';
import { validateConfig } from './schema';

interface Props {
  schema: ApiSchema;
  config: SimConfig;
  canExport: boolean; // only a valid config is worth saving
  disabled: boolean;
  onLoad: (config: SimConfig) => void;
}

interface Message {
  error: boolean;
  lines: string[];
}

export function ScenarioPanel({ schema, config, canExport, disabled, onLoad }: Props) {
  const id = useId();
  const fileRef = useRef<HTMLInputElement>(null);
  const [message, setMessage] = useState<Message | null>(null);
  const current = matchPreset(schema, config);

  const choose = (presetId: string) => {
    const preset = PRESETS.find((p) => p.id === presetId);
    if (!preset) return;
    setMessage(null);
    onLoad(applyPreset(schema, preset, config));
  };

  const importFile = async (file: File) => {
    const result = configFromJson(schema, await file.text());
    if (!result.ok) {
      setMessage({ error: true, lines: [result.error] });
      return;
    }
    const invalid = Object.keys(validateConfig(schema, result.config));
    const lines = [`Loaded ${file.name}`];
    if (invalid.length > 0) lines.push(`Fix: ${listPaths(invalid)}`);
    if (result.missing.length > 0) lines.push(`Default used for: ${listPaths(result.missing)}`);
    if (result.unknown.length > 0) lines.push(`Ignored, not a parameter: ${listPaths(result.unknown)}`);
    setMessage({ error: invalid.length > 0, lines });
    onLoad(result.config);
  };

  return (
    <fieldset className="scenario" disabled={disabled}>
      <legend>Scenario</legend>
      <div className="field">
        <label htmlFor={id}>Start from</label>
        <select id={id} value={current?.id ?? ''} onChange={(e) => choose(e.target.value)}>
          {!current && <option value="">Custom</option>}
          {PRESETS.map((p) => (
            <option key={p.id} value={p.id}>
              {p.label}
            </option>
          ))}
        </select>
      </div>
      {current && <p className="field-hint">{current.description}</p>}

      <div className="scenario-actions">
        <button type="button" className="field-button" onClick={() => fileRef.current?.click()}>
          Import
        </button>
        <button
          type="button"
          className="field-button"
          disabled={!canExport}
          title={canExport ? undefined : 'Fix the highlighted fields first'}
          onClick={() => download(CONFIG_FILE_NAME, configToJson(config))}
        >
          Export
        </button>
        <input
          ref={fileRef}
          type="file"
          accept=".json,application/json"
          aria-label="Config file"
          hidden
          onChange={(e) => {
            const file = e.target.files?.[0];
            e.target.value = ''; // so the same file can be picked again
            if (file) void importFile(file);
          }}
        />
      </div>
      {message && (
        <div className={message.error ? 'field-error' : 'field-hint'} role="status">
          {message.lines.map((line) => (
            <p key={line}>{line}</p>
          ))}
        </div>
      )}
    </fieldset>
  );
}

function download(name: string, text: string) {
  const url = URL.createObjectURL(new Blob([text], { type: 'application/json' }));
  const link = document.createElement('a');
  link.href = url;
  link.download = name;
  link.click();
  URL.revokeObjectURL(url);
}
