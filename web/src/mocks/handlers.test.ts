import { setupServer } from 'msw/node';
import { afterAll, afterEach, beforeAll, describe, expect, it, vi } from 'vitest';
import {
  ApiError,
  cancelSimulation,
  getResult,
  getSchema,
  getStatus,
  submitSimulation,
} from '../api/client';
import { defaultConfig } from '../defaultConfig';
import { handlers } from './handlers';

// Runs the real API client against the mock handlers in Node. Only Date is
// faked, so the mock's notion of "now" can be moved forward instantly.
const server = setupServer(...handlers);

beforeAll(() => server.listen({ onUnhandledFrame: 'error' }));
afterAll(() => server.close());
afterEach(() => vi.useRealTimers());

function freezeClock() {
  vi.useFakeTimers({ toFake: ['Date'] });
  vi.setSystemTime(0);
  return (ms: number) => vi.setSystemTime(ms);
}

async function apiError(promise: Promise<unknown>): Promise<ApiError> {
  const e = await promise.catch((err: unknown) => err);
  expect(e).toBeInstanceOf(ApiError);
  return e as ApiError;
}

describe('mock API', () => {
  it('serves the parameter schema', async () => {
    const schema = await getSchema();
    expect(schema.params.map((p) => p.path)).toContain('rules.taker_fee_bps');
  });

  it('runs a simulation from submit to completed result', async () => {
    const setTime = freezeClock();
    const { run_id } = await submitSimulation(defaultConfig);
    expect((await getStatus(run_id)).status).toBe('queued');

    setTime(3_300); // 300 ms queued + half of the 6 s run
    expect(await getStatus(run_id)).toMatchObject({ status: 'running', progress: 0.5 });
    const partial = await getResult(run_id);
    expect(partial.complete).toBe(false);
    expect(partial.candles.t).toHaveLength(300);

    setTime(6_300);
    expect((await getStatus(run_id)).status).toBe('completed');
    const final = await getResult(run_id);
    expect(final.complete).toBe(true);
    expect(final.candles.t).toHaveLength(600);
    expect(final.market_quality).not.toBeNull();
  });

  it.each([
    ['horizon_ns', { horizon_ns: 1 }],
    ['burn_in_ns', { burn_in_ns: 31e9 }],
    ['base_interval_ns', { base_interval_ns: 150e6 }],
    ['populations', { populations: [] }],
  ])('rejects an invalid %s with a field-level 400', async (field, patch) => {
    const e = await apiError(submitSimulation({ ...defaultConfig, ...patch }));
    expect(e.httpStatus).toBe(400);
    expect(e.field).toBe(field);
  });

  it('reports the burn-in of the config', async () => {
    const { run_id } = await submitSimulation({ ...defaultConfig, burn_in_ns: 5e9 });
    expect((await getResult(run_id)).meta.burn_in_ns).toBe(5e9);
  });

  it('cancels a run and discards its result', async () => {
    const { run_id } = await submitSimulation(defaultConfig);
    expect(await cancelSimulation(run_id)).toEqual({ run_id, status: 'cancelled' });
    expect((await getStatus(run_id)).status).toBe('cancelled');

    const e = await apiError(getResult(run_id));
    expect(e.httpStatus).toBe(404);
  });

  it('leaves a completed run alone when it is cancelled', async () => {
    const setTime = freezeClock();
    const { run_id } = await submitSimulation(defaultConfig);
    setTime(6_300);
    expect(await cancelSimulation(run_id)).toEqual({ run_id, status: 'completed' });
    expect((await getResult(run_id)).complete).toBe(true);
  });

  it('returns not_found for an unknown run', async () => {
    const e = await apiError(getStatus('r_missing'));
    expect(e.httpStatus).toBe(404);
    expect(e.code).toBe('not_found');
  });
});
