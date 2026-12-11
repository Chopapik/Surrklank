import type { FirmwareSnapshot } from './firmware.types';

const labels: Record<string, string> = {
  idle: 'Brak zadania',
  starting: 'Start',
  building: 'Kompilacja…',
  built: 'Skompilowano',
  usb_upload: 'Wgrywanie przez USB…',
  ble_upload: 'Wgrywanie przez BLE…',
  reconnecting: 'Ponowne łączenie z ESP32…',
  reconciling_flash: 'Sprawdzanie zapisu…',
  reconciled_transfer: 'Transfer potwierdzony',
  flash_reconciled: 'Zapis potwierdzony',
  verified_flash: 'Zapis zweryfikowany',
  complete: 'Gotowe',
  failed: 'Nieudane',
  cancelled: 'Przerwane',
  uncertain: 'Wynik niepewny: sprawdź wersję firmware przed ponowieniem',
};

export const firmwareStageLabel = (stage: string) => labels[stage] ?? stage;

// The snapshot keeps the last job across page reloads; its time tells a fresh result from an old one.
export function lastFirmwareAt(firmware: FirmwareSnapshot): string | null {
  const at = firmware.events.at(-1)?.at;
  return at ? new Date(at).toLocaleString('pl-PL') : null;
}
