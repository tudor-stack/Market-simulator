import react from '@vitejs/plugin-react'
import { defineConfig } from 'vitest/config'

// https://vite.dev/config/
export default defineConfig({
  plugins: [react()],
  server: {
    // With VITE_MOCK_API=false, /api goes to the C++ server (api/)
    proxy: { '/api': 'http://127.0.0.1:8080' },
    // The mock imports api/schema.json from outside web/
    fs: { allow: ['..'] },
  },
  test: {
    environment: 'node',
    // The API client needs an absolute base URL outside the browser
    env: { VITE_API_URL: 'http://localhost' },
  },
})
