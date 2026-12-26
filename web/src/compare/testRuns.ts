// Finished runs for the tests, taken from the mock backend

import type { SimConfig, SimResult } from '../api/types';
import { FakeSimulation } from '../mocks/fakeSim';

export function finishedResult(config: SimConfig): SimResult {
  return new FakeSimulation('r_test', config, 0).result(3_600_000);
}

export function partialResult(config: SimConfig): SimResult {
  return new FakeSimulation('r_test', config, 0).result(2_000);
}
