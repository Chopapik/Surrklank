import { z } from 'zod';

// GET/POST /api/player/song and PUT /api/player/mapping (snake_case from the backend).
export const playerTrackSchema = z.object({
  index: z.number(),
  name: z.string(),
  channel: z.number(),
  program: z.number().nullable(),
  drums: z.boolean(),
  note_count: z.number(),
  lowest_key: z.number().nullable(),
  highest_key: z.number().nullable(),
  devices: z.array(z.string()),
  voice: z.string().nullable(),
  rule: z.string().nullable(),
});

export const playerSongSchema = z.object({
  name: z.string(),
  // Raised by every new song or mapping; compared with player.uploaded.revision.
  revision: z.number(),
  length_s: z.number(),
  arranger: z.object({ variant: z.string(), version: z.number() }),
  tracks: z.array(playerTrackSchema),
  summary: z.object({
    source_notes: z.number(),
    as_written: z.number(),
    shifted: z.number(),
    shortened: z.number(),
    omitted: z.record(z.string(), z.number()),
  }),
  ranges_hz: z.record(z.string(), z.string()),
  // The JSON file holding this song's manual mapping (data/player-mappings), null without one.
  mapping_file: z.string().nullable().optional().default(null),
  // Saved tracks that no longer match the MIDI file and went back to the arranger.
  mapping_ignored: z.number().optional().default(0),
});

// `player` in the WebSocket state: the song on the ESP32 (PLR INFO), null without player firmware.
export const playerDeviceSchema = z.object({
  state: z.enum(['empty', 'loaded', 'preparing', 'playing', 'paused', 'done', 'error']),
  position_ms: z.number(),
  length_ms: z.number(),
  count: z.number(),
  started: z.number(),
  refused: z.number(),
  fault: z.string().nullable().optional().default(null),
  fault_device: z.number().nullable().optional().default(null),
  fault_error: z.string().nullable().optional().default(null),
  uploaded: z.object({
    name: z.string(),
    revision: z.number(),
    arranger: z.object({ variant: z.string(), version: z.number() }),
    notes: z.number(),
    dropped: z.number(),
    clipped: z.number(),
  }).nullable(),
});

// The tracks mapped by hand in this song, in the shape the mapping editor keeps.
export function manualEdits(song: PlayerSong): Record<number, string[]> {
  return Object.fromEntries(song.tracks
    .filter((track) => track.rule === 'manual' || track.rule === 'skipped')
    .map((track) => [track.index, track.devices]));
}

// The mapping file of one song: the same JSON the backend saves in data/player-mappings, so an
// exported file can be imported here or copied into that folder.
const mappingFileSchema = z.object({
  song: z.string(),
  arranger: z.string().optional(),
  tracks: z.array(z.object({ track: z.number(), name: z.string(), devices: z.array(z.string()) })),
});

export function exportMapping(song: PlayerSong): string {
  const edits = manualEdits(song);
  return JSON.stringify({
    song: song.name,
    arranger: arrangerLabel(song.arranger),
    tracks: song.tracks.filter((track) => track.index in edits)
      .map((track) => ({ track: track.index, name: track.name, devices: track.devices })),
  }, null, 2) + '\n';
}

// A saved track applies only while its index and name still match this song, because a
// file made for another MIDI file must not move devices to the wrong track.
export function importMapping(text: string, song: PlayerSong) {
  const file = mappingFileSchema.parse(JSON.parse(text));
  const overrides = file.tracks.filter((saved) =>
    song.tracks.some((track) => track.index === saved.track && track.name === saved.name))
    .map((saved) => ({ track: saved.track, devices: saved.devices }));
  return { overrides, ignored: file.tracks.length - overrides.length, otherSong: file.song !== song.name };
}

export type PlayerDevice = z.infer<typeof playerDeviceSchema>;

export const playerStateLabels: Record<PlayerDevice['state'], string> = {
  empty: 'brak utworu',
  loaded: 'gotowy',
  preparing: 'bazowanie FDD',
  playing: 'gra',
  paused: 'pauza',
  done: 'skończony',
  error: 'błąd (zatrzymany)',
};

// FDD engine errors (fdd::name in the firmware).
const fddErrorLabels: Record<string, string> = {
  track0_missing: 'nie wykryto czujnika TRACK0; sprawdź napęd, jego zasilanie, linię SELECT i okablowanie',
  track0_stuck: 'czujnik TRACK0 nie zwolnił się',
  return_timeout: 'przekroczony limit kroków powrotu do TRACK0',
  timing: 'spóźnione impulsy STEP (zegar nie nadążył)',
  aborted: 'przerwane',
  power_lost: 'zanik zasilania',
  prepare_timeout: 'minął czas na przygotowanie (30 s)',
};

// Why the song stopped in error, from PLR INFO; null while there is nothing to report.
export function describeFault(device: PlayerDevice): string | null {
  if (device.state !== 'error') return null;
  const drive = device.fault_device ? `FDD ${device.fault_device}` : 'napędu FDD';
  const detail = device.fault_error && device.fault_error !== 'none'
    ? `: ${fddErrorLabels[device.fault_error] ?? device.fault_error}` : '';
  switch (device.fault) {
    case 'homing':
      return device.fault_device
        ? `Bazowanie ${drive} przed utworem nie powiodło się${detail}.`
        : 'Bazowanie napędów FDD przed utworem nie powiodło się (minął czas albo Laboratorium przerwało przygotowanie).';
    case 'hold':
      return 'Napędy FDD po bazowaniu nie przeszły w tryb utworu.';
    case 'drive':
      return `${drive} zgłosił błąd w trakcie grania${detail}.`;
    case 'power':
      return 'Zanik zasilania instrumentów (ATX OFF albo PWR_OK LOW).';
    default:
      return 'Utwór przerwany; to firmware nie podaje przyczyny (wgraj aktualne).';
  }
}

export type PlayerTrack = z.infer<typeof playerTrackSchema>;
export type PlayerSong = z.infer<typeof playerSongSchema>;

const noteNames = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

// MIDI note number to scientific pitch (60 = C4).
export const noteName = (key: number | null) =>
  key === null ? '–' : `${noteNames[key % 12]}${Math.floor(key / 12) - 1}`;

export const ruleLabels: Record<string, string> = {
  drums: 'perkusja → uderzenia HDD',
  vocal: 'wokal → LSM + HDD razem',
  busiest: 'najwięcej nut najpierw',
  manual: 'ręcznie',
  skipped: 'pominięta ręcznie',
};

export const omissionLabels: Record<string, string> = {
  track_without_device: 'brak wolnego urządzenia',
  track_skipped: 'ścieżka pominięta',
  chord_reduced: 'niższa nuta akordu',
  out_of_range: 'poza zakresem',
  drum_sound_unmapped: 'dźwięk perkusji bez HDD',
  simultaneous_hit: 'równoczesne uderzenie',
};

// Every device of the ensemble, as the API writes it ("FDD 3"), grouped for the device lists.
const range = (instrument: string, count: number) =>
  Array.from({ length: count }, (_, index) => `${instrument} ${index + 1}`);
export const deviceGroups = [
  { instrument: 'FDD', devices: range('FDD', 12) },
  { instrument: 'LSM', devices: range('LSM', 4) },
  { instrument: 'HDD', devices: range('HDD', 8) },
];

export const arrangerLabel = (arranger: { variant: string; version: number }) =>
  `${arranger.variant} v${arranger.version}`;

export const formatTime = (seconds: number) =>
  `${Math.floor(seconds / 60)}:${String(Math.floor(seconds % 60)).padStart(2, '0')}`;
