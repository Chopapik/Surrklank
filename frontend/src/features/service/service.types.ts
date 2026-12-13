import { z } from 'zod';

// SVC INFO (docs/BLE-PROTOCOL.md#fff1-commands-and-replies). Asserted bits per drive follow the
// FDD line order; track0/write_protect/eep are masks, bit i = drive or slot i + 1;
// bridges has two letters per actuator slot of the whole chain; installed masks out
// reserved slots without a DRV8833 (docs/WIRING.md#actuator-chain-map).
export const serviceSnapshotSchema = z.object({
  service: z.boolean(),
  bus: z.boolean(),
  asserted: z.array(z.number()),
  steps: z.array(z.number()),
  track0: z.number(),
  write_protect: z.number(),
  eep: z.number(),
  bridges: z.string(),
  faults: z.number(),
  bus_test: z.boolean(),
  // Absent from firmware without LED boards support.
  led_test: z.boolean().optional().default(false),
  // 0 off, 1 running, 2 all, 3 blink, 4 fixed bits; absent from older firmware.
  led_mode: z.number().optional().default(0),
  // Absent from older firmware, which reported installed slots only: every slot.
  installed: z.number().optional().default(-1),
});
export type ServiceSnapshot = z.infer<typeof serviceSnapshotSchema>;

export const ledTestModes = ['running', 'all', 'blink'] as const;
export type LedTestMode = (typeof ledTestModes)[number];
export const ledTestLabels: Record<LedTestMode, string> = { running: 'Po kolei', all: 'Wszystkie', blink: 'Miganie 1 s' };

export const fddLines = ['DS0', 'DS1', 'DS2', 'MOTOR', 'DIR'] as const;
export type FddLine = (typeof fddLines)[number];
export const bridgeStates = ['COAST', 'FWD', 'REV', 'BRAKE'] as const;
export type BridgeState = (typeof bridgeStates)[number];
export const bridgeLabels: Record<BridgeState, string> = { COAST: 'Luz', FWD: 'Przód', REV: 'Tył', BRAKE: 'Hamulec' };
const bridgeLetters: Record<string, BridgeState> = { c: 'COAST', f: 'FWD', r: 'REV', b: 'BRAKE' };

export const lineAsserted = (snapshot: ServiceSnapshot, device: number, line: FddLine) =>
  ((snapshot.asserted[device - 1] ?? 0) >> fddLines.indexOf(line) & 1) === 1;
export const bit = (mask: number, index: number) => (mask >> index & 1) === 1;
export const bridgeState = (snapshot: ServiceSnapshot, slot: number, side: 'A' | 'B'): BridgeState =>
  bridgeLetters[snapshot.bridges[(slot - 1) * 2 + (side === 'A' ? 0 : 1)]] ?? 'COAST';
