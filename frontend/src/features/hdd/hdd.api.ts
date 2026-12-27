import { readResponse } from '../../shared/http/readResponse';

async function send(method: 'POST' | 'PUT', path: string, body: unknown, fallback: string) {
  const response = fetch(path, {
    method,
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  // HDD INFO snapshots over the WebSocket own the displayed state.
  await readResponse(response, fallback);
}

const post = (path: string, body: unknown, fallback: string) => send('POST', path, body, fallback);

// The backend binds snake_case JSON.
export const hitHdd = (drives: number[], pushMs: number[]) =>
  post('/api/hdd/hit', { drives, push_ms: pushMs }, 'Nie potwierdzono uderzenia HDD. Sprawdź siłę uderzenia i stan HDD, zanim spróbujesz ponownie.');
export const startHddBeat = ({ bpm, bars, pattern, pushMs }: { bpm: number; bars: number; pattern: string[]; pushMs: number[] }) =>
  post('/api/hdd/beat', { bpm, bars, pattern, push_ms: pushMs }, 'Nie potwierdzono startu rytmu. Sprawdź BPM, takty i stan HDD, zanim spróbujesz ponownie.');
const stopError = 'Nie potwierdzono zatrzymania HDD. Sprawdź ich stan i w razie potrzeby naciśnij STOP na panelu.';
export const stopHdd = (drive?: number) =>
  drive === undefined ? post('/api/hdd/stop/all', {}, stopError) : post('/api/hdd/stop', { drive }, stopError);
export const setHddDirection = (drive: number, reversed: boolean) =>
  send('PUT', '/api/hdd/direction', { drive, reversed }, 'Nie potwierdzono zmiany kierunku cewki. Sprawdź go w tabeli, zanim spróbujesz ponownie.');
