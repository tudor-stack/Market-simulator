import type { ApiSchema } from '../api/types';
// The same file the C++ server embeds, so mock and server always agree
import schema from '../../../api/schema.json';

export const mockSchema = schema as unknown as ApiSchema;
