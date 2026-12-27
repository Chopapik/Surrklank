import { readResponse } from '../../shared/http/readResponse';
import type { LaboratoryDeviceRequest } from './laboratory.types';

export async function playLaboratory(devices: LaboratoryDeviceRequest[]): Promise<void> {
  await readResponse(fetch('/api/laboratory/play', {
    method: 'POST', headers: { 'Content-Type': 'application/json' }, body: JSON.stringify({ devices }),
  }), 'Nie potwierdzono uruchomienia FDD. Sprawdź wpisane wartości i stan FDD, zanim spróbujesz ponownie.');
}
export async function stopLaboratory(device?: number): Promise<void> {
  await readResponse(fetch(device === undefined ? '/api/laboratory/stop/all' : '/api/laboratory/stop', {
    method: 'POST', headers: { 'Content-Type': 'application/json' },
    ...(device === undefined ? {} : { body: JSON.stringify({ device_type: 'fdd', device }) }),
  }), 'Nie potwierdzono zatrzymania FDD. Sprawdź ich stan i w razie potrzeby naciśnij STOP na panelu.');
}
