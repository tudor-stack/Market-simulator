import { describe, expect, it } from 'vitest';
import { setPath } from '../config/schema';
import { defaultConfig } from '../defaultConfig';
import { mockSchema as schema } from '../mocks/schema';
import { addRun, emptyHistory, MAX_RUNS, pickBaseline, pickedRuns, pickOther } from './history';
import { finishedResult, partialResult } from './testRuns';

const result = finishedResult(defaultConfig);

// n runs with taker fees 1, 2, 3...
function runs(n: number) {
  let history = emptyHistory;
  for (let fee = 1; fee <= n; fee++) {
    history = addRun(history, schema, setPath(defaultConfig, 'rules.taker_fee_bps', fee), result);
  }
  return history;
}
const ids = (n: number) => {
  const picked = pickedRuns(runs(n));
  return picked && [picked.baseline.id, picked.other.id];
};

describe('addRun', () => {
  it('records what changed since the run before', () => {
    const { runs: saved } = runs(2);
    expect(saved[0].changes).toBeNull();
    expect(saved[1].changes?.map((c) => c.path)).toEqual(['rules.taker_fee_bps']);
  });

  it('compares the newest run with a baseline that stays put', () => {
    expect(ids(1)).toBeNull();
    expect(ids(2)).toEqual([1, 2]);
    expect(ids(4)).toEqual([1, 4]);
  });

  it('keeps the last runs and moves the baseline when it drops out', () => {
    const history = runs(MAX_RUNS + 1);
    expect(history.runs.map((r) => r.id)).toEqual([2, 3, 4, 5, 6]);
    expect(history.baselineId).toBe(2);
  });

  it('ignores a run that did not complete', () => {
    expect(addRun(emptyHistory, schema, defaultConfig, partialResult(defaultConfig))).toBe(emptyHistory);
  });
});

describe('picking runs', () => {
  it('changes one side', () => {
    expect(pickBaseline(runs(3), 2)).toMatchObject({ baselineId: 2, otherId: 3 });
    expect(pickOther(runs(3), 2)).toMatchObject({ baselineId: 1, otherId: 2 });
  });

  it('swaps when the run already has the other role', () => {
    expect(pickBaseline(runs(3), 3)).toMatchObject({ baselineId: 3, otherId: 1 });
    expect(pickOther(runs(3), 1)).toMatchObject({ baselineId: 3, otherId: 1 });
  });
});
