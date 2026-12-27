import { useMutation } from '@tanstack/react-query';
import { stopHdd } from '../hdd/hdd.api';
import { useHddStore } from '../hdd/hdd.store';
import { isActive as isHddActive } from '../hdd/hdd.types';
import { stopLaboratory } from '../laboratory/laboratory.api';
import { useLaboratoryStore } from '../laboratory/laboratory.store';
import { isLaboratoryActive } from '../laboratory/laboratory.types';
import { stopLsm } from '../lsm/lsm.api';
import { useLsmStore } from '../lsm/lsm.store';
import { isActive as isLsmActive } from '../lsm/lsm.types';
import { playerCommand } from '../player/player.api';
import { usePlayerStore } from '../player/player.store';
import { isSongHolding } from '../player/player.types';
import { stopOutputs } from '../service/service.api';
import { useServiceStore } from '../service/service.store';

// One Stop for everything the connected firmware supports. BLE takes one command at a time, so
// what is reported as playing goes first; the rest follows, because a report can be 0.5 s old.
// The song goes before FDD, as in the panel STOP, so it cannot start the drives again.
async function stopAll() {
  const player = usePlayerStore.getState().device;
  const fdd = useLaboratoryStore.getState().snapshot;
  const lsm = useLsmStore.getState().snapshot;
  const hdd = useHddStore.getState().snapshot;
  const stops = [
    { name: 'utwór', supported: player !== null, active: isSongHolding(player), run: () => playerCommand('stop') },
    { name: 'FDD', supported: true, active: fdd.devices.some((device) => isLaboratoryActive(device.state)), run: () => stopLaboratory() },
    { name: 'LSM', supported: lsm !== null, active: isLsmActive(lsm), run: () => stopLsm() },
    { name: 'HDD', supported: hdd !== null, active: isHddActive(hdd) || hdd?.beat.active === true, run: () => stopHdd() },
    { name: 'wyjścia serwisowe', supported: useServiceStore.getState().snapshot !== null, active: true, run: stopOutputs },
  ].filter((stop) => stop.supported);
  const failed: string[] = [];
  for (const stop of [...stops.filter(({ active }) => active), ...stops.filter(({ active }) => !active)]) {
    // One failed stop must not keep the others from being sent.
    try { await stop.run(); } catch { failed.push(stop.name); }
  }
  if (failed.length > 0)
    throw new Error(`Nie potwierdzono zatrzymania: ${failed.join(', ')}. Sprawdź instrumenty i kliknij „Stop wszystko” jeszcze raz albo naciśnij STOP na panelu.`);
}

export function useStopAll() {
  const mutation = useMutation({ mutationFn: stopAll, retry: false });
  return { stop: () => mutation.mutate(), pending: mutation.isPending, error: mutation.error?.message };
}
