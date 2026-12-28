import { describe, expect, it } from 'vitest';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import { applyPreset, matchPreset, PRESETS, type Preset } from './presets';
import { getPath, setPath, validateConfig } from './schema';

const preset = (id: string): Preset => PRESETS.find((p) => p.id === id)!;
const apply = (id: string) => applyPreset(schema, preset(id), defaultConfig);

describe('presets', () => {
  it.each(PRESETS.map((p) => [p.id, p] as const))('%s is valid', (_, p) => {
    expect(validateConfig(schema, applyPreset(schema, p, defaultConfig))).toEqual({});
  });

  it.each(PRESETS.map((p) => [p.id, p] as const))('%s only sets fields that exist', (_, p) => {
    const config = applyPreset(schema, p, defaultConfig);
    for (const [path, value] of Object.entries(p.set ?? {})) {
      const [head, ...rest] = path.split('.');
      const index = defaultConfig.populations.findIndex((pop) => pop.type === head);
      const full = index === -1 ? path : `populations[${index}].${rest.join('.')}`;
      expect(getPath(defaultConfig, full), full).toBeDefined();
      expect(getPath(config, full)).toBe(value);
      expect(getPath(defaultConfig, full), `${full} equals the default`).not.toBe(value);
    }
  });

  it('starts from the default market', () => {
    expect(apply('default')).toEqual(defaultConfig);
    expect(apply('no_market_makers').populations.map((p) => p.type)).toEqual(['noise', 'informed', 'momentum']);
  });

  it('replaces earlier edits but keeps seed, duration, burn-in and base candle', () => {
    let edited = setPath(defaultConfig, 'seed', 7);
    edited = setPath(edited, 'horizon_ns', 300e9);
    edited = setPath(edited, 'burn_in_ns', 10e9);
    edited = setPath(edited, 'rules.taker_fee_bps', 5);
    const config = applyPreset(schema, preset('thin_book'), edited);
    expect(config).toMatchObject({ seed: 7, horizon_ns: 300e9, burn_in_ns: 10e9, rules: { taker_fee_bps: 0.5 } });
  });
});

describe('matchPreset', () => {
  it('recognizes every preset, whatever the seed', () => {
    for (const p of PRESETS) {
      expect(matchPreset(schema, setPath(applyPreset(schema, p, defaultConfig), 'seed', 9))?.id).toBe(p.id);
    }
  });

  it('gives nothing once a market field is edited', () => {
    expect(matchPreset(schema, setPath(defaultConfig, 'rules.taker_fee_bps', 5))).toBeUndefined();
  });
});
