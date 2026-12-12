import type {
  ApiErrorBody,
  ApiSchema,
  CancelResponse,
  SimConfig,
  SimResult,
  SimStatus,
  SubmitResponse,
} from './types';

// Empty by default: requests go to the same origin (`/api/...`).
const BASE_URL = import.meta.env.VITE_API_URL ?? '';

export class ApiError extends Error {
  readonly httpStatus: number;
  readonly code: string;
  readonly field: string | undefined;

  constructor(httpStatus: number, body: ApiErrorBody) {
    super(body.message);
    this.name = 'ApiError';
    this.httpStatus = httpStatus;
    this.code = body.code;
    this.field = body.field;
  }
}

async function request<T>(method: string, path: string, body?: unknown): Promise<T> {
  const res = await fetch(`${BASE_URL}${path}`, {
    method,
    headers: body === undefined ? undefined : { 'Content-Type': 'application/json' },
    body: body === undefined ? undefined : JSON.stringify(body),
  });

  if (!res.ok) {
    throw new ApiError(res.status, await readError(res));
  }
  return (await res.json()) as T;
}

// Expects `{ "error": { code, message, field? } }`; falls back to the HTTP
// status if the body is missing or has another shape.
async function readError(res: Response): Promise<ApiErrorBody> {
  try {
    const data = (await res.json()) as { error?: ApiErrorBody };
    if (data.error) return data.error;
  } catch {
    // body was not JSON
  }
  return { code: `http_${res.status}`, message: res.statusText || `HTTP ${res.status}` };
}

const run = (id: string) => `/api/simulations/${encodeURIComponent(id)}`;

export function getSchema(): Promise<ApiSchema> {
  return request('GET', '/api/schema');
}

export function submitSimulation(config: SimConfig): Promise<SubmitResponse> {
  return request('POST', '/api/simulations', config);
}

export function getStatus(id: string): Promise<SimStatus> {
  return request('GET', run(id));
}

// `from`: index of the first base bucket to return (0 = everything).
export function getResult(id: string, from = 0): Promise<SimResult> {
  const query = from > 0 ? `?from=${from}` : '';
  return request('GET', `${run(id)}/result${query}`);
}

export function cancelSimulation(id: string): Promise<CancelResponse> {
  return request('DELETE', run(id));
}
