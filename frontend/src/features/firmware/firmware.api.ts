import { readResponse } from '../../shared/http/readResponse';
import {
  firmwareSnapshotSchema,
  serialPortsSchema,
  type FirmwareSnapshot,
  type SerialPort,
} from './firmware.types';

export async function listFirmwarePorts(): Promise<SerialPort[]> {
  const response = fetch('/api/firmware/ports');
  const ports = serialPortsSchema.safeParse(await readResponse(response, 'Nie udało się odczytać portów USB. Podłącz ESP32 i odśwież stronę.'));
  if (!ports.success) throw new Error('Lista portów USB jest nieczytelna. Uruchom aplikację ponownie i odśwież stronę.');
  return ports.data;
}

export async function startFirmwareUpload(port: string): Promise<FirmwareSnapshot> {
  const response = fetch('/api/firmware/usb', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ isolatedHardwareConfirmed: true, port }),
  });
  const firmware = firmwareSnapshotSchema.safeParse(await readResponse(response, 'Nie udało się rozpocząć wgrywania firmware. Sprawdź kabel USB i port, a potem spróbuj ponownie.'));
  if (!firmware.success) {
    throw new Error('Nie wiadomo, czy wgrywanie firmware ruszyło. Sprawdź stan w sekcji Firmware, zanim spróbujesz ponownie.');
  }
  return firmware.data;
}
