import { useMutation } from '@tanstack/react-query';
import { readResponse } from '../../shared/http/readResponse';
import { useConnectionStore } from '../connection/connection.store';

async function setBusTest(enabled: boolean): Promise<void> {
  const response = fetch('/api/bus-test', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ enabled }),
  });
  await readResponse(response, 'Nie potwierdzono zmiany testu magistrali. Sprawdź jego stan, zanim spróbujesz ponownie.');
}

// BUS TEST lives in ESP32 and survives an app restart; ESP32 snapshots own the state.
export function useBusTest() {
  const connection = useConnectionStore((state) => state.connection);
  const socketState = useConnectionStore((state) => state.socketState);
  const active = socketState === 'ready' && connection?.connected ? connection.bus_test : null;
  const mutation = useMutation({ mutationFn: setBusTest, retry: false });
  return { active, set: mutation.mutate, pending: mutation.isPending, error: mutation.error?.message };
}
