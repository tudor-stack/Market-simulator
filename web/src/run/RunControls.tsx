import { isActive, type RunPhase } from './useSimulationRun';

interface Props {
  phase: RunPhase;
  progress: number;
  error: string | null;
  canRun?: boolean;
  onRun: () => void;
  onCancel: () => void;
}

const LABELS: Record<RunPhase, string> = {
  idle: 'Ready',
  submitting: 'Submitting...',
  queued: 'Queued',
  running: 'Running',
  completed: 'Completed',
  failed: 'Failed',
  cancelled: 'Cancelled',
};

export function RunControls({ phase, progress, error, canRun = true, onRun, onCancel }: Props) {
  const active = isActive(phase);
  const showProgress = phase === 'queued' || phase === 'running';

  return (
    <div className="run-controls">
      <button className="primary" onClick={onRun} disabled={active || !canRun}>
        Run
      </button>
      <button onClick={onCancel} disabled={!active}>
        Cancel
      </button>
      <span className={`run-status run-status--${phase}`}>
        {LABELS[phase]}
        {phase === 'running' && ` ${Math.round(progress * 100)}%`}
      </span>
      {showProgress && <progress max={1} value={phase === 'queued' ? undefined : progress} />}
      {error && <span className="run-error">{error}</span>}
    </div>
  );
}
