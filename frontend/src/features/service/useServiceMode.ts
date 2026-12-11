import { useMutation } from '@tanstack/react-query';
import { useConnectionStore } from '../connection/connection.store';
import { useServiceStore } from './service.store';
import { setBridge, setEep, setFddLine, setLedTest, setServiceMode, stepDrive, stopOutputs } from './service.api';
import type { LedTestMode } from './service.types';

const riskQuestion =
  'Tryb serwisowy zdejmuje blokady: brak sprawdzania TRACK0 i ręczne sterowanie stacjami oraz cewkami. ' +
  'Używasz go na własną odpowiedzialność. Włączyć?';

export function useServiceMode() {
  const connection = useConnectionStore((state) => state.connection);
  const socketState = useConnectionStore((state) => state.socketState);
  const snapshot = useServiceStore((state) => state.snapshot);
  const live = socketState === 'ready' && connection?.connected === true;
  // null: firmware without service mode or no connection.
  const active = live ? connection?.service ?? null : null;
  const mode = useMutation({ mutationFn: setServiceMode, retry: false });
  const command = useMutation({
    mutationFn: async (run: () => Promise<void>) => run(),
    retry: false,
  });

  function setActive(enabled: boolean) {
    if (enabled && !window.confirm(riskQuestion)) return;
    command.reset();
    mode.mutate(enabled);
  }
  const run = (action: () => Promise<void>) => command.mutate(action);

  return {
    active,
    snapshot: active ? snapshot : null,
    setActive,
    modePending: mode.isPending,
    setLine: (device: number, line: Parameters<typeof setFddLine>[0]['line'], asserted: boolean) =>
      run(() => setFddLine({ device, line, asserted })),
    // DIR is set before every train, because an unchecked DIR silently meant
    // "outward" and users read it as "no direction" (docs/FIRMWARE.md#service-mode).
    move: (device: number, forward: boolean, count: number, rateHz: number) => run(async () => {
      await setFddLine({ device, line: 'DIR', asserted: forward });
      await stepDrive({ device, count, rateHz });
    }),
    setEep: (slot: number, enabled: boolean) => run(() => setEep({ slot, enabled })),
    setBridge: (slot: number, side: 'A' | 'B', state: Parameters<typeof setBridge>[0]['state']) =>
      run(() => setBridge({ slot, side, state })),
    setLedTest: (enabled: boolean, mode?: LedTestMode) => run(() => setLedTest(enabled, mode)),
    stop: () => run(stopOutputs),
    error: mode.error?.message ?? command.error?.message,
  };
}
