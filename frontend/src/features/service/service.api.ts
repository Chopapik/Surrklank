import { readResponse } from '../../shared/http/readResponse';
import type { BridgeState, FddLine, LedTestMode } from './service.types';

async function send(method: 'PUT' | 'POST', path: string, body: unknown, fallback: string) {
  const response = fetch(path, {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  // ESP32 snapshots (SVC INFO over the WebSocket) own the displayed state.
  await readResponse(response, fallback);
}

export const setServiceMode = (enabled: boolean) => send('PUT', '/api/service', { enabled }, 'Nie potwierdzono zmiany trybu serwisowego. Sprawdź jego stan, zanim spróbujesz ponownie.');
export const setFddLine = (request: { device: number; line: FddLine; asserted: boolean }) =>
  send('POST', '/api/service/fdd', request, 'Nie potwierdzono zmiany linii FDD. Sprawdź jej stan, zanim spróbujesz ponownie.');
// The backend binds snake_case JSON (rate_hz).
export const stepDrive = ({ device, count, rateHz }: { device: number; count: number; rateHz: number }) =>
  send('POST', '/api/service/step', { device, count, rate_hz: rateHz }, 'Nie potwierdzono kroków FDD. Sprawdź wpisane wartości i napęd, zanim spróbujesz ponownie.');
export const setEep = (request: { slot: number; enabled: boolean }) =>
  send('POST', '/api/service/actuator/eep', request, 'Nie potwierdzono zmiany EEP. Sprawdź stan slotu, zanim spróbujesz ponownie.');
export const setBridge = (request: { slot: number; side: 'A' | 'B'; state: BridgeState }) =>
  send('POST', '/api/service/actuator/bridge', request, 'Nie potwierdzono zmiany mostka. Sprawdź stan slotu, zanim spróbujesz ponownie.');
export const setLedTest = (enabled: boolean, mode: LedTestMode = 'running') =>
  send('POST', '/api/service/led-test', { enabled, mode }, 'Nie potwierdzono zmiany testu LED. Sprawdź diody, zanim spróbujesz ponownie.');
export const stopOutputs = () => send('POST', '/api/service/stop', {}, 'Nie potwierdzono zwolnienia wyjść. Kliknij „Stop wszystko” albo naciśnij STOP na panelu.');
