import { http, HttpResponse } from 'msw';
import type { ApiErrorBody, SimConfig } from '../api/types';
import { FakeSimulation } from './fakeSim';
import { mockSchema } from './schema';

const MIN_HORIZON_NS = 60e9;
const MAX_HORIZON_NS = 86_400e9;
const BASE_INTERVAL_NS = 100e6;

const runs = new Map<string, FakeSimulation>();
let nextRun = 1;

function error(status: number, body: ApiErrorBody) {
  return HttpResponse.json({ error: body }, { status });
}

function notFound(id: string) {
  return error(404, { code: 'not_found', message: `no simulation with id ${id}` });
}

// Covers the checks the frontend needs to exercise, not the full schema.
function validate(config: SimConfig): ApiErrorBody | null {
  if (config.horizon_ns < MIN_HORIZON_NS || config.horizon_ns > MAX_HORIZON_NS) {
    return {
      code: 'out_of_range',
      field: 'horizon_ns',
      message: 'must be between 1 minute and 24 hours',
    };
  }
  if (config.burn_in_ns < 0 || config.burn_in_ns > config.horizon_ns / 2) {
    return {
      code: 'out_of_range',
      field: 'burn_in_ns',
      message: 'must be at most half the duration',
    };
  }
  if (config.base_interval_ns <= 0 || config.base_interval_ns % BASE_INTERVAL_NS !== 0) {
    return {
      code: 'invalid_value',
      field: 'base_interval_ns',
      message: 'must be a positive multiple of 100ms',
    };
  }
  if (config.populations.length === 0) {
    return { code: 'required', field: 'populations', message: 'add at least one population' };
  }
  return null;
}

export const handlers = [
  http.get('*/api/schema', () => HttpResponse.json(mockSchema)),

  http.post('*/api/simulations', async ({ request }) => {
    const config = (await request.json()) as SimConfig;
    const invalid = validate(config);
    if (invalid) return error(400, invalid);

    const id = `r_mock${nextRun++}`;
    runs.set(id, new FakeSimulation(id, config, Date.now()));
    return HttpResponse.json({ run_id: id }, { status: 202 });
  }),

  http.get('*/api/simulations/:id', ({ params }) => {
    const id = String(params.id);
    const sim = runs.get(id);
    return sim ? HttpResponse.json(sim.status(Date.now())) : notFound(id);
  }),

  http.get('*/api/simulations/:id/result', ({ params, request }) => {
    const id = String(params.id);
    const sim = runs.get(id);
    // Cancelled runs discard their partial results
    if (!sim || sim.isCancelled()) return notFound(id);

    const raw = new URL(request.url).searchParams.get('from') ?? '0';
    const from = Number(raw);
    if (!/^\d+$/.test(raw) || !Number.isSafeInteger(from)) {
      return error(400, {
        code: 'invalid_value',
        field: 'from',
        message: 'must be a non-negative integer',
      });
    }
    return HttpResponse.json(sim.result(Date.now(), from));
  }),

  http.delete('*/api/simulations/:id', ({ params }) => {
    const id = String(params.id);
    const sim = runs.get(id);
    if (!sim) return notFound(id);
    sim.cancel(Date.now());
    return HttpResponse.json(sim.status(Date.now()));
  }),
];
