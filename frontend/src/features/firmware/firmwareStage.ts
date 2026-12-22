import type { FirmwareSnapshot } from './firmware.types';

const labels: Record<string, string> = {
  idle: 'Brak zadania',
  starting: 'Start',
  building: 'Kompilacja…',
  built: 'Skompilowano',
  usb_upload: 'Wgrywanie przez USB…',
  reconnecting: 'Ponowne łączenie z ESP32…',
  complete: 'Gotowe',
  failed: 'Nieudane',
  cancelled: 'Przerwane',
};

export const firmwareStageLabel = (stage: string) => labels[stage] ?? stage;

// The snapshot keeps the last job across page reloads; its time tells a fresh result from an old one.
export function lastFirmwareAt(firmware: FirmwareSnapshot): string | null {
  const at = firmware.events.at(-1)?.at;
  return at ? new Date(at).toLocaleString('pl-PL') : null;
}
