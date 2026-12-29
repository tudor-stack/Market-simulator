import { useId, useState, type ReactNode } from 'react';
import type { AgentType, ApiSchema, ParamSpec, Population, SimConfig } from '../api/types';
import { NumberField } from './NumberField';
import {
  defaultDistribution,
  defaultPopulation,
  getPath,
  join,
  kindSpec,
  setPath,
  type ConfigErrors,
} from './schema';

// Shared by every field: where the value lives and how to change it
interface FieldContext {
  schema: ApiSchema;
  config: SimConfig;
  errors: ConfigErrors;
  set: (path: string, value: unknown) => void;
  // For values the fields are showing being replaced wholesale (a new
  // distribution kind): NumberField keeps its own text, so the form remounts
  replace: (path: string, value: unknown) => void;
}

// The label of a setting, marked when the simulation doesn't use it yet
function specLabel(spec: ParamSpec): ReactNode {
  if (!spec.no_effect_yet) return spec.label;
  return (
    <>
      {spec.label}{' '}
      <span className="field-tag" title="You can change it, but the simulated market stays the same until the matching engine is connected">
        no effect yet
      </span>
    </>
  );
}

function SelectField({
  label,
  value,
  choices,
  error,
  hint,
  onChange,
}: {
  label: ReactNode;
  value: unknown;
  choices: { label: string; value: number | string }[];
  error?: string;
  hint?: string;
  onChange: (value: number | string) => void;
}) {
  const id = useId();
  const index = choices.findIndex((c) => c.value === value);
  return (
    <div className={`field${error ? ' field--invalid' : ''}`}>
      <label htmlFor={id} title={hint}>
        {label}
      </label>
      <select id={id} value={index} onChange={(e) => onChange(choices[Number(e.target.value)].value)}>
        {index === -1 && <option value={-1}>{String(value)}</option>}
        {choices.map((c, i) => (
          <option key={String(c.value)} value={i}>
            {c.label}
          </option>
        ))}
      </select>
      {error && <span className="field-error">{error}</span>}
    </div>
  );
}

function ParamField({ spec, path, ctx }: { spec: ParamSpec; path: string; ctx: FieldContext }) {
  const value = getPath(ctx.config, path);
  const error = ctx.errors[path];

  if (spec.type === 'distribution' && spec.family) {
    return <DistributionField spec={spec} path={path} ctx={ctx} />;
  }
  if (spec.type === 'bool') {
    return (
      <label className="field field--check" title={spec.description}>
        <input type="checkbox" checked={value === true} onChange={(e) => ctx.set(path, e.target.checked)} />
        <span>{specLabel(spec)}</span>
        {error && <span className="field-error">{error}</span>}
      </label>
    );
  }
  if (spec.choices) {
    return (
      <SelectField
        label={specLabel(spec)}
        value={value}
        choices={spec.choices}
        error={error}
        hint={spec.description}
        onChange={(v) => ctx.set(path, v)}
      />
    );
  }
  return (
    <NumberField
      label={specLabel(spec)}
      unit={spec.unit}
      step={spec.type === 'int' ? 1 : undefined}
      value={value as number}
      error={error}
      hint={spec.description}
      onChange={(v) => ctx.set(path, v)}
    />
  );
}

function DistributionField({ spec, path, ctx }: { spec: ParamSpec; path: string; ctx: FieldContext }) {
  const family = spec.family!;
  const kind = getPath(ctx.config, join(path, 'kind')) as string;
  const kinds = ctx.schema.distributions[family];
  const current = kindSpec(ctx.schema, family, kind);
  return (
    <div className="distribution">
      <SelectField
        label={spec.label}
        value={kind}
        choices={kinds.map((k) => ({ label: k.label, value: k.kind }))}
        error={ctx.errors[join(path, 'kind')]}
        hint={spec.description}
        onChange={(next) => ctx.replace(path, defaultDistribution(ctx.schema, family, next as string))}
      />
      <div className="distribution-params">
        {current?.params.map((p) => (
          <ParamField key={p.path} spec={p} path={join(path, p.path)} ctx={ctx} />
        ))}
      </div>
    </div>
  );
}

// Collapsed, unless it holds an error when the form appears (an imported file).
// Later errors don't force it open or shut while it is being edited.
function Section({ title, paths, ctx, children }: SectionProps) {
  const [open] = useState(() =>
    Object.keys(ctx.errors).some((e) => paths.some((p) => e === p || e.startsWith(`${p}.`))),
  );
  return (
    <details open={open}>
      <summary>{title}</summary>
      {children}
    </details>
  );
}

interface SectionProps {
  title: string;
  paths: string[]; // field paths shown inside
  ctx: FieldContext;
  children: ReactNode;
}

interface PopulationProps {
  index: number;
  ctx: FieldContext;
  onRemove: () => void;
}

function PopulationEditor({ index, ctx, onRemove }: PopulationProps) {
  const base = `populations[${index}]`;
  const pop = ctx.config.populations[index];
  const agent = ctx.schema.agents.find((a) => a.type === pop.type);
  const [count, ...latencies] = ctx.schema.population;
  return (
    <div className="population">
      <div className="population-head">
        <strong title={agent?.description}>{agent?.label ?? pop.type}</strong>
        <button type="button" className="link-button" onClick={onRemove}>
          Remove
        </button>
      </div>
      <ParamField spec={count} path={join(base, count.path)} ctx={ctx} />
      <Section title="Strategy" paths={[join(base, 'params')]} ctx={ctx}>
        {agent?.params.map((p) => (
          <ParamField key={p.path} spec={p} path={join(base, `params.${p.path}`)} ctx={ctx} />
        ))}
      </Section>
      <Section title="Latency" paths={latencies.map((p) => join(base, p.path))} ctx={ctx}>
        {latencies.map((p) => (
          <ParamField key={p.path} spec={p} path={join(base, p.path)} ctx={ctx} />
        ))}
      </Section>
    </div>
  );
}

function AddPopulation({ schema, onAdd }: { schema: ApiSchema; onAdd: (type: AgentType) => void }) {
  const id = useId();
  const [type, setType] = useState<AgentType>(schema.agents[0].type);
  return (
    <div className="field-row">
      <div className="field">
        <label htmlFor={id}>New population</label>
        <select id={id} value={type} onChange={(e) => setType(e.target.value as AgentType)}>
          {schema.agents.map((a) => (
            <option key={a.type} value={a.type}>
              {a.label}
            </option>
          ))}
        </select>
      </div>
      <button type="button" className="field-button" onClick={() => onAdd(type)}>
        Add
      </button>
    </div>
  );
}

interface Props {
  schema: ApiSchema;
  config: SimConfig;
  errors: ConfigErrors;
  disabled: boolean;
  onChange: (config: SimConfig) => void;
  // For edits that replace values the fields are showing
  onReplace: (config: SimConfig) => void;
  onRandomSeed: () => void;
  onReset: () => void;
}

// The whole form is generated from the parameter schema served by the API.
export function SchemaForm(props: Props) {
  const { schema, config, errors, disabled, onChange, onReplace, onRandomSeed, onReset } = props;
  const ctx: FieldContext = {
    schema,
    config,
    errors,
    set: (path, value) => onChange(setPath(config, path, value)),
    replace: (path, value) => onReplace(setPath(config, path, value)),
  };

  const setPopulations = (populations: Population[]) => onReplace({ ...config, populations });

  return (
    <form className="config-form" onSubmit={(e) => e.preventDefault()}>
      {schema.groups.map((group) => (
        <fieldset key={group.id} disabled={disabled}>
          <legend>{group.label}</legend>
          {schema.params
            .filter((p) => p.group === group.id)
            .map((p) =>
              p.path === 'seed' ? (
                <div className="field-row" key={p.path}>
                  <ParamField spec={p} path={p.path} ctx={ctx} />
                  <button type="button" className="field-button" onClick={onRandomSeed}>
                    Random
                  </button>
                </div>
              ) : (
                <ParamField key={p.path} spec={p} path={p.path} ctx={ctx} />
              ),
            )}
        </fieldset>
      ))}

      <fieldset disabled={disabled}>
        <legend>Agents</legend>
        {config.populations.map((_, i) => (
          <PopulationEditor
            key={i}
            index={i}
            ctx={ctx}
            onRemove={() => setPopulations(config.populations.filter((_, j) => j !== i))}
          />
        ))}
        {errors.populations && <p className="field-error">{errors.populations}</p>}
        <AddPopulation
          schema={schema}
          onAdd={(type) => setPopulations([...config.populations, defaultPopulation(schema, type)])}
        />
      </fieldset>

      <button type="button" className="link-button" onClick={onReset} disabled={disabled}>
        Reset to defaults
      </button>
    </form>
  );
}
