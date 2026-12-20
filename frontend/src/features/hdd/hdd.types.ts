import { z } from 'zod';

// HDD INFO (docs/BLE-PROTOCOL.md): every list holds HDD 1-8 in order.
export const hddSnapshotSchema = z.object({
  state: z.array(z.string()),
  frequency_hz: z.array(z.number()),
  duration_ms: z.array(z.number()),
  elapsed_ms: z.array(z.number()),
  push_ms: z.array(z.number()),
  // Bit mask, bit 0 = HDD 1. An app process older than this page omits it; without
  // the default the whole state message would be rejected and the page would stay blank.
  reversed: z.number().optional().default(0),
  // Drives without a rubber band, same bit order; older firmware omits it.
  free: z.number().optional().default(0),
  beat: z.object({ active: z.boolean(), bpm: z.number(), bars: z.number(), step: z.number() }),
});
export type HddSnapshot = z.infer<typeof hddSnapshotSchema>;

export const hddDrives = [1, 2, 3, 4, 5, 6, 7, 8] as const;
export const stepsPerBar = 16;

export const isReversed = (snapshot: HddSnapshot | null, drive: number) =>
  ((snapshot?.reversed ?? 0) >> (drive - 1) & 1) === 1;
export const isFree = (snapshot: HddSnapshot | null, drive: number) =>
  ((snapshot?.free ?? 0) >> (drive - 1) & 1) === 1;
export const isActive = (snapshot: HddSnapshot | null) =>
  snapshot?.state.some((state) => ['playing', 'landing', 'beat', 'hit'].includes(state)) ?? false;

const stateLabels: Record<string, string> = {
  idle: 'Bezczynny', landing: 'Miękkie parkowanie', beat: 'W rytmie', hit: 'Uderza', stopped: 'Zatrzymany',
  fault: 'Błąd DRV8833 (ULT) albo moduł nie odpowiada', power_lost: 'Błąd: utrata zasilania',
};
export function describeDrive(snapshot: HddSnapshot | null, drive: number) {
  const state = snapshot?.state[drive - 1];
  if (!snapshot || state === undefined) return '?';
  if (state === 'playing')
    return `Gra · ${snapshot.frequency_hz[drive - 1]} Hz · ${snapshot.elapsed_ms[drive - 1]}/${snapshot.duration_ms[drive - 1]} ms`;
  return stateLabels[state] ?? state;
}

// Firmware counts started steps: 1-16 is bar 1.
export function describeBeat(snapshot: HddSnapshot | null) {
  if (!snapshot?.beat.active) return null;
  const { bpm, bars, step } = snapshot.beat;
  return `Rytm gra · ${bpm} BPM · takt ${Math.max(1, Math.ceil(step / stepsPerBar))}/${bars}`;
}

// Same bounds as the firmware (docs/FIRMWARE.md#hdd-laboratory).
export const hddLimits = { hz: 500, toneMs: 60000, pushMs: 2000, minToneUs: 400, toneUs: 5000, bpm: 999, bars: 999 } as const;
// The coil rests as long as it was pushed, so a hit this close to the last one is skipped;
// an exact match is skipped too, because the push ends a few microseconds late.
export const minHitGapMs = (pushMs: number) => pushMs * 2;
export const stepMs = (bpm: number) => 15000 / bpm;
// True when the pattern (repeated bar after bar) has hits closer than the coil allows.
export function skipsHits(steps: string, pushMs: number, bpm: number) {
  const hits = [...steps].flatMap((step, index) => (step === 'x' ? [index] : []));
  return hits.some((hit, index) => {
    const next = hits[index + 1] ?? hits[0] + stepsPerBar;
    return (next - hit) * stepMs(bpm) <= minHitGapMs(pushMs);
  });
}

// One string per drive, "x" hit and "." rest: a simple beat to start from.
export const emptyPattern = () => hddDrives.map(() => '.'.repeat(stepsPerBar));
export const defaultPattern = () => [
  'x...x...x...x...', '....x.......x...', '..x...x...x...x.', ...emptyPattern().slice(3),
];
// Style presets for the beat grid. They use only HDD 1-4 (module 1), because module 2
// (HDD 5-8) is not yet reliable; roles: HDD 1 low beat, HDD 2 backbeat, HDD 3 fast pulse,
// HDD 4 accents. Original patterns in each style, not copies of songs.
export const beatPresets = [
  {
    name: 'Rock', bpm: 120,
    rows: ['x.......x.x.....', '....x.......x...', 'x.x.x.x.x.x.x.x.', 'x...............'],
  },
  {
    name: 'Rap (boom bap)', bpm: 90,
    rows: ['x......x..x.....', '....x.......x...', 'x.x.x.x.x.x.x.x.', '..........x...x.'],
  },
  {
    name: 'Klasyczna (marsz)', bpm: 110,
    rows: ['x.......x.......', '....x.......x...', 'x.xxx.x.x.xxx.x.', 'x...............'],
  },
  {
    name: 'Radiohead (przesunięte akcenty)', bpm: 140,
    rows: ['x..x..x..x..x...', '....x.......x..x', 'x.xx.x.xx.x.x.xx', '..x.....x....x..'],
  },
] as const;
export const presetPattern = (rows: readonly string[]) => [...rows, ...emptyPattern().slice(rows.length)];

export const toggleStep = (pattern: string[], drive: number, step: number) => pattern.map((steps, index) =>
  index !== drive - 1 ? steps
    : steps.slice(0, step) + (steps[step] === 'x' ? '.' : 'x') + steps.slice(step + 1));
