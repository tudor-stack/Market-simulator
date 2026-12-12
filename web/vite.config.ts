import react from '@vitejs/plugin-react'
import { defineConfig } from 'vitest/config'

// https://vite.dev/config/
export default defineConfig({
  plugins: [react()],
  test: {
    environment: 'node',
    // The API client needs an absolute base URL outside the browser
    env: { VITE_API_URL: 'http://localhost' },
  },
})
