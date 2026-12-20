import { readResponse } from '../../shared/http/readResponse';

async function send(method: 'POST' | 'PUT', path: string, body: unknown, fallback: string) {
  const response = await fetch(path, {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  // HDD INFO snapshots over the WebSocket own the displayed state.
  await readResponse(response, fallback);
}

const post = (path: string, body: unknown, fallback: string) => send('POST', path, body, fallback);

// The backend binds snake_case JSON.
export const playHdd = ({ drives, frequencyHz, durationMs, toneUs }:
  { drives: number[]; frequencyHz: number; durationMs: number; toneUs: number[] }) =>
  post('/api/hdd/play', { drives, frequency_hz: frequencyHz, duration_ms: durationMs, tone_us: toneUs }, 'HDD start failed');
export const hitHdd = (drives: number[], pushMs: number[]) =>
  post('/api/hdd/hit', { drives, push_ms: pushMs }, 'HDD hit failed');
export const startHddBeat = ({ bpm, bars, pattern, pushMs }: { bpm: number; bars: number; pattern: string[]; pushMs: number[] }) =>
  post('/api/hdd/beat', { bpm, bars, pattern, push_ms: pushMs }, 'HDD beat failed');
export const stopHdd = (drive?: number) =>
  drive === undefined ? post('/api/hdd/stop/all', {}, 'HDD stop failed') : post('/api/hdd/stop', { drive }, 'HDD stop failed');
export const setHddArm = (drive: number, free: boolean) =>
  send('PUT', '/api/hdd/arm', { drive, free }, 'HDD rubber change failed');
export const setHddDirection = (drive: number, reversed: boolean) =>
  send('PUT', '/api/hdd/direction', { drive, reversed }, 'HDD direction change failed');
