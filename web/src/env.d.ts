interface ImportMetaEnv {
  readonly VITE_API_URL?: string;
  readonly VITE_MOCK_API?: string; // "true" to use the mock backend in dev
}

interface ImportMeta {
  readonly env: ImportMetaEnv;
}
