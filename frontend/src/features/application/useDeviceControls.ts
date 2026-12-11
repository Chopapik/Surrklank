import { useLaboratoryStore } from '../laboratory/laboratory.store';
import { isLaboratoryActive } from '../laboratory/laboratory.types';
import { useAtx } from '../atx/useAtx';
import { useConnection } from '../connection/useConnection';
import { useDeviceSocket } from '../connection/useDeviceSocket';
import { useFirmware } from '../firmware/useFirmware';

// Coordinates controls whose availability depends on several features.
// Only long operations lock the controls: firmware maintenance and Laboratory motion.
// Short backend reservations (state refresh, ATX, SELECT, ping) are not a lock, because
// the backend queues a request for up to 2 s and answers 409 only if the device stays busy;
// locking on them made every control blink with each background refresh.
export function useDeviceControls() {
  const sendAction = useDeviceSocket();
  const atx = useAtx();
  const connectionState = useConnection();
  const firmwareState = useFirmware();
  const operation = connectionState.connection?.operation;
  const maintenance = firmwareState.firmware.busy || firmwareState.uploadPending || operation === 'firmware_update';
  const laboratoryActive = useLaboratoryStore((state) => state.snapshot.devices.some((device) => isLaboratoryActive(device.state)));
  const busy = maintenance || laboratoryActive;
  let busyReason: string | null = null;
  if (maintenance) {
    busyReason = 'Trwa aktualizacja firmware. Sterowanie ATX i inne operacje są teraz niedostępne.';
  } else if (laboratoryActive) {
    busyReason = 'Laboratorium pracuje. Zatrzymaj napędy i zaczekaj na zaparkowanie przed zmianą ATX lub firmware.';
  }

  const ping = connectionState.connection?.last_ping;
  let pingText = 'Ping uruchamia się tylko po kliknięciu.';
  if (ping) {
    pingText = ping.ok ? `Ostatni ping: ${ping.reply} · ${ping.rtt_ms} ms` : ping.error ?? '';
  }

  return { sendAction, atx, connectionState, firmwareState, busy, busyReason, pingText };
}
