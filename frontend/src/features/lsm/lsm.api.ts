import { readResponse } from '../../shared/http/readResponse';

async function send(method: 'POST' | 'PUT', path: string, body: unknown, fallback: string) {
  const response = await fetch(path, {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  // LSM INFO snapshots over the WebSocket own the displayed state.
  await readResponse(response, fallback);
}
const post = (path: string, body: unknown, fallback: string) => send('POST', path, body, fallback);

// The backend binds snake_case JSON (frequency_hz, duration_ms).
export type LsmDrive = 'wave' | 'full';
export const playLsm = ({ motors, frequencyHz, durationMs }: { motors: number[]; frequencyHz: number; durationMs: number }) =>
  post('/api/lsm/play', { motors, frequency_hz: frequencyHz, duration_ms: durationMs }, 'LSM start failed');
export const stopLsm = (motor?: number) =>
  motor === undefined ? post('/api/lsm/stop/all', {}, 'LSM stop failed') : post('/api/lsm/stop', { motor }, 'LSM stop failed');
// Stored in the ESP32 and used by every later LSM tone; refused while anything plays.
export const setLsmDrive = (drive: LsmDrive) => send('PUT', '/api/lsm/drive', { drive }, 'LSM coil drive change failed');
