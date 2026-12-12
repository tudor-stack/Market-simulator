import { StrictMode } from 'react'
import { createRoot } from 'react-dom/client'
import './index.css'
import App from './App.tsx'

// In dev with VITE_MOCK_API=true, requests to /api are answered by the mock
// backend in src/mocks. The import is dynamic so the mock never ships in a
// production build.
async function enableMocking() {
  if (!import.meta.env.DEV || import.meta.env.VITE_MOCK_API !== 'true') return
  const { worker } = await import('./mocks/browser')
  await worker.start({ onUnhandledFrame: 'bypass' })
}

enableMocking().then(() => {
  createRoot(document.getElementById('root')!).render(
    <StrictMode>
      <App />
    </StrictMode>,
  )
})
