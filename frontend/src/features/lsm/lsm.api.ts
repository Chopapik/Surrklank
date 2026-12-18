import { readResponse } from '../../shared/http/readResponse';

async function post(path: string, body: unknown, fallback: string) {
  const response = await fetch(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  // LSM INFO snapshots over the WebSocket own the displayed state.
  await readResponse(response, fallback);
}

// The backend binds snake_case JSON (frequency_hz, duration_ms).
export type LsmDrive = 'wave' | 'full';
export const playLsm = ({ motors, frequencyHz, durationMs, drive = 'wave' }:
  { motors: number[]; frequencyHz: number; durationMs: number; drive?: LsmDrive }) =>
  post('/api/lsm/play', { motors, frequency_hz: frequencyHz, duration_ms: durationMs, drive }, 'LSM start failed');
export const stopLsm = (motor?: number) =>
  motor === undefined ? post('/api/lsm/stop/all', {}, 'LSM stop failed') : post('/api/lsm/stop', { motor }, 'LSM stop failed');
