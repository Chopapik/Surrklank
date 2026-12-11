import { readResponse } from '../../shared/http/readResponse';
import type { BridgeState, FddLine, LedTestMode } from './service.types';

async function send(method: 'PUT' | 'POST', path: string, body: unknown, fallback: string) {
  const response = await fetch(path, {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  // ESP32 snapshots (SVC INFO over the WebSocket) own the displayed state.
  await readResponse(response, fallback);
}

export const setServiceMode = (enabled: boolean) => send('PUT', '/api/service', { enabled }, 'Service mode request failed');
export const setFddLine = (request: { device: number; line: FddLine; asserted: boolean }) =>
  send('POST', '/api/service/fdd', request, 'FDD line request failed');
// The backend binds snake_case JSON (rate_hz).
export const stepDrive = ({ device, count, rateHz }: { device: number; count: number; rateHz: number }) =>
  send('POST', '/api/service/step', { device, count, rate_hz: rateHz }, 'STEP request failed');
export const setEep = (request: { slot: number; enabled: boolean }) =>
  send('POST', '/api/service/actuator/eep', request, 'EEP request failed');
export const setBridge = (request: { slot: number; side: 'A' | 'B'; state: BridgeState }) =>
  send('POST', '/api/service/actuator/bridge', request, 'Bridge request failed');
export const setLedTest = (enabled: boolean, mode: LedTestMode = 'running') =>
  send('POST', '/api/service/led-test', { enabled, mode }, 'LED test request failed');
export const stopOutputs = () => send('POST', '/api/service/stop', {}, 'Stop request failed');
