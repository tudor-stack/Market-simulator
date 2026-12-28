import { http, HttpResponse } from 'msw';
import { setupServer } from 'msw/node';
import { afterAll, afterEach, beforeAll, describe, expect, it } from 'vitest';
import type { AgentStats, MarketQuality, SimConfig } from '../api/types';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import { runSweep, type SweepProgress } from './runSweep';
import { planSweep, sweepParams, type Sweep } from './sweep';

// A server that runs one simulation in three status polls. The spread it
// reports is the taker fee, so results can be told apart.
interface Run {
  config: SimConfig;
  polls: number;
  status: 'running' | 'completed' | 'cancelled' | 'failed';
}
let runs: Run[] = [];
let failAt: number | null = null; // taker fee of a run that fails
let overlapping = false;
let resultUrls: string[] = [];

const server = setupServer(
  http.post('*/api/simulations', async ({ request }) => {
    overlapping ||= runs.some((r) => r.status === 'running');
    runs.push({ config: (await request.json()) as SimConfig, polls: 0, status: 'running' });
    return HttpResponse.json({ run_id: String(runs.length - 1) }, { status: 202 });
  }),
  http.get('*/api/simulations/:id', ({ params }) => {
    const run = runs[Number(params.id)];
    if (++run.polls === 3) run.status = run.config.rules.taker_fee_bps === failAt ? 'failed' : 'completed';
    const error = run.status === 'failed' ? { code: 'simulation_failed', message: 'too many messages' } : undefined;
    return HttpResponse.json({ run_id: params.id, status: run.status, progress: run.polls / 3, error });
  }),
  http.get('*/api/simulations/:id/result', ({ params, request }) => {
    resultUrls.push(request.url);
    const quality = { realized_spread_bps: runs[Number(params.id)].config.rules.taker_fee_bps } as MarketQuality;
    return HttpResponse.json({ market_quality: quality, agents: [] as AgentStats[] });
  }),
  http.delete('*/api/simulations/:id', ({ params }) => {
    runs[Number(params.id)].status = 'cancelled';
    return HttpResponse.json({ run_id: params.id, status: 'cancelled' });
  }),
);
beforeAll(() => server.listen());
afterAll(() => server.close());
afterEach(() => {
  server.resetHandlers();
  runs = [];
  failAt = null;
  overlapping = false;
  resultUrls = [];
});

function sweepOf(count: number): Sweep {
  const param = sweepParams(schema, defaultConfig).find((p) => p.path === 'rules.taker_fee_bps')!;
  const plan = planSweep(schema, defaultConfig, param, { from: 1, to: count, runs: count });
  if (!plan.ok) throw new Error('bad sweep');
  return plan.sweep;
}

async function run(sweep: Sweep, signal = new AbortController().signal, onUpdate?: (p: SweepProgress) => void) {
  const updates: SweepProgress[] = [];
  await runSweep(
    sweep,
    signal,
    (p) => {
      updates.push(p);
      onUpdate?.(p);
    },
    0,
  );
  return updates;
}

describe('runSweep', () => {
  it('runs one config after another and collects each result under its value', async () => {
    const updates = await run(sweepOf(4));
    expect(overlapping).toBe(false);
    expect(runs.map((r) => r.config.rules.taker_fee_bps)).toEqual([1, 2, 3, 4]);
    expect(updates.at(-1)!.points.map((p) => [p.value, p.quality?.realized_spread_bps, p.error])).toEqual([
      [1, 1, null],
      [2, 2, null],
      [3, 3, null],
      [4, 4, null],
    ]);
  });

  it('reports progress that never goes back', async () => {
    const updates = await run(sweepOf(3));
    const total = updates.map((u) => u.current + u.progress);
    expect(total).toEqual([...total].sort((a, b) => a - b));
    expect(total[0]).toBe(0);
    expect(total.at(-1)).toBe(3);
    expect(updates.some((u) => u.progress > 0 && u.progress < 1)).toBe(true);
  });

  it('asks for the summary only, not for the series', async () => {
    await run(sweepOf(2));
    for (const url of resultUrls) expect(url).toMatch(/\/result\?from=600$/);
  });

  it('goes on after a run that failed', async () => {
    failAt = 2;
    const points = (await run(sweepOf(3))).at(-1)!.points;
    expect(points.map((p) => p.error)).toEqual([null, 'too many messages', null]);
    expect(points.map((p) => p.quality !== null)).toEqual([true, false, true]);
  });

  it('stops when the server is gone', async () => {
    server.use(http.get('*/api/simulations/:id', () => HttpResponse.error()));
    await expect(run(sweepOf(3))).rejects.toThrow();
    expect(runs).toHaveLength(1);
  });

  it('cancels the current run on the server and starts no other', async () => {
    const abort = new AbortController();
    await run(sweepOf(5), abort.signal, (p) => {
      if (p.current === 1 && p.progress > 0) abort.abort();
    });
    expect(runs.map((r) => r.status)).toEqual(['completed', 'cancelled']);
  });

  it('also cancels a run whose id arrives after the cancel', async () => {
    const abort = new AbortController();
    await run(sweepOf(3), abort.signal, () => abort.abort()); // before the first submit is answered
    expect(runs.map((r) => r.status)).toEqual(['cancelled']);
  });
});
