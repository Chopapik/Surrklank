import { z } from 'zod';
import { isActive as isHddActive, type HddSnapshot } from '../hdd/hdd.types';
import { isLaboratoryActive, type LaboratoryMessage } from '../laboratory/laboratory.types';
import { isActive as isLsmActive, type LsmSnapshot } from '../lsm/lsm.types';
import { keyHz, type PreviewNote, type PreviewSound } from './preview';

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
  // How many devices the track can use: its largest chord (3 for drums: kick, snare, cymbals).
  parts: z.number().optional().default(1),
  // One list per part (part N = the N-th highest note of each chord): every device in it plays
  // the part; an empty list leaves the part out.
  devices: z.array(z.array(z.string())),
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

// Devices of one track: one list per part, in part order; an empty list leaves a part out.
export type TrackDevices = string[][];

// Trailing empty parts carry no meaning; dropping them keeps edits comparable with the backend.
export const trimDevices = (devices: TrackDevices): TrackDevices => {
  let end = devices.length;
  while (end > 0 && devices[end - 1].length === 0) end--;
  return devices.slice(0, end);
};

// The tracks mapped by hand in this song, in the shape the mapping editor keeps.
export function manualEdits(song: PlayerSong): Record<number, TrackDevices> {
  return Object.fromEntries(song.tracks
    .filter((track) => track.rule === 'manual' || track.rule === 'skipped')
    .map((track) => [track.index, track.devices]));
}

// The mapping file of one song: the same JSON the backend saves in data/player-mappings, so an
// exported file can be imported here or copied into that folder.
const mappingFileSchema = z.object({
  song: z.string(),
  arranger: z.string().optional(),
  // A part is a list of devices; files saved before doubling hold one device string or null per part.
  tracks: z.array(z.object({ track: z.number(), name: z.string(),
    devices: z.array(z.union([z.array(z.string()), z.string(), z.null()])) })),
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
  const overrides = file.tracks.flatMap((saved) => {
    const track = song.tracks.find((candidate) => candidate.index === saved.track && candidate.name === saved.name);
    if (!track) return [];
    const parts = saved.devices.map((part) => (part === null ? [] : typeof part === 'string' ? [part] : part));
    // Up to A v2 the devices of a tone track all played the same notes (the backend reads its
    // saved files the same way); drum lists were already kick, snare, cymbals.
    const doubled = (file.arranger === 'A v1' || file.arranger === 'A v2') && !track.drums;
    return [{ track: saved.track, devices: doubled ? [parts.flat()] : parts }];
  });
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

// The song holds the instruments and the ATX lock from PLAY until it is over and its drives are parked.
export const isSongHolding = (device: PlayerDevice | null) =>
  device !== null && ['preparing', 'playing', 'paused'].includes(device.state);

// The firmware refuses an upload while any Laboratory instrument is active, because writing
// the song to flash stalls motion; the UI blocks the button with the same rule.
export const isLaboratoryPlaying = (fdd: LaboratoryMessage, lsm: LsmSnapshot | null, hdd: HddSnapshot | null) =>
  fdd.devices.some((device) => isLaboratoryActive(device.state)) || isLsmActive(lsm)
  || isHddActive(hdd) || hdd?.beat.active === true;

// FDD engine errors (fdd::name in the firmware).
const fddErrorLabels: Record<string, string> = {
  track0_missing: 'nie wykryto czujnika TRACK0',
  track0_stuck: 'czujnik TRACK0 nie zwolnił się',
  return_timeout: 'przekroczony limit kroków powrotu do TRACK0',
  timing: 'spóźnione impulsy STEP (zegar nie nadążył)',
  aborted: 'przerwane',
  power_lost: 'zanik zasilania',
  prepare_timeout: 'minął czas na przygotowanie (30 s)',
};

const driveAdvice = 'Sprawdź napęd, jego zasilanie, linię SELECT i okablowanie, a potem kliknij „Graj”.';

// Why the song stopped in error, from PLR INFO; null while there is nothing to report.
export function describeFault(device: PlayerDevice): string | null {
  if (device.state !== 'error') return null;
  const drive = device.fault_device ? `FDD ${device.fault_device}` : 'napędu FDD';
  const detail = device.fault_error && device.fault_error !== 'none'
    ? `: ${fddErrorLabels[device.fault_error] ?? device.fault_error}` : '';
  switch (device.fault) {
    case 'homing':
      return device.fault_device
        ? `Bazowanie ${drive} przed utworem nie powiodło się${detail}. ${driveAdvice}`
        : 'Bazowanie napędów FDD przed utworem nie powiodło się (minął czas albo Laboratorium przerwało przygotowanie). Kliknij „Graj” jeszcze raz.';
    case 'hold':
      return 'Napędy FDD po bazowaniu nie przeszły w tryb utworu. Kliknij „Graj” jeszcze raz.';
    case 'drive':
      return `${drive} zgłosił błąd w trakcie grania${detail}. ${driveAdvice}`;
    case 'power':
      return 'Zanik zasilania instrumentów (ATX OFF albo PWR_OK LOW). Włącz ATX, zaczekaj na PWR_OK i kliknij „Graj”.';
    default:
      return 'Utwór przerwany; to firmware nie podaje przyczyny. Wgraj aktualne w widoku Serwis.';
  }
}

// GET /api/player/preview: notes as number arrays (see PlayerPreviewDto in the backend).
export const playerPreviewSchema = z.object({
  revision: z.number(),
  // [start s, length s, MIDI key, velocity, part]
  tracks: z.array(z.object({ index: z.number(), notes: z.array(z.array(z.number())) })),
  // [start s, length s, frequency Hz (0 for an HDD hit), HDD strength 1-10]
  plan: z.array(z.array(z.number())),
});
export type PlayerPreview = z.infer<typeof playerPreviewSchema>;

// The most parts shown per track; FDDs are the devices that play chords and there are 12, but
// wider tables stop fitting the page and real chords rarely have more notes.
export const maxParts = 8;

const drumSounds: PreviewSound[] = ['thud', 'kick', 'snare', 'cymbal'];

// One track as written in the file, or only one part of it. A part plays one note at a time,
// like its device: a note is cut when the next note of the part starts.
export function trackPreview(preview: PlayerPreview, track: PlayerTrack, part?: number): PreviewNote[] {
  const notes = (preview.tracks.find((candidate) => candidate.index === track.index)?.notes ?? [])
    .filter((note) => part === undefined || note[4] === part)
    .sort((a, b) => a[0] - b[0]);
  return notes.map(([start, length, key, velocity, notePart], index) => {
    const next = notes[index + 1];
    const cut = part !== undefined && !track.drums && next !== undefined && next[0] > start && next[0] < start + length;
    return {
      start,
      length: cut ? next[0] - start : length,
      frequency: keyHz(key),
      gain: velocity / 127,
      sound: track.drums ? drumSounds[notePart] ?? 'thud' : 'tone',
    };
  });
}

// Every tonal and drum track as written in the file.
export const songPreview = (preview: PlayerPreview, song: PlayerSong) =>
  song.tracks.flatMap((track) => trackPreview(preview, track));

// The plan: what the devices will play, at the shifted pitches.
export const planPreview = (preview: PlayerPreview): PreviewNote[] =>
  preview.plan.map(([start, length, frequency, strength]) => frequency > 0
    ? { start, length, frequency, gain: 0.7, sound: 'tone' }
    : { start, length: 0.06, frequency: 0, gain: strength / 10, sound: 'thud' });

// One row of the note map under the seek bar: when the notes of one part (or track) sound.
export interface NoteRow {
  label: string;
  // [start s, length s]
  notes: [number, number][];
}

// A track preview shows one row per part (chord note from the top, or drum piece); a part
// preview shows only that part.
export function trackRows(preview: PlayerPreview, track: PlayerTrack, part?: number): NoteRow[] {
  const notes = preview.tracks.find((candidate) => candidate.index === track.index)?.notes ?? [];
  const parts = part !== undefined ? [part]
    : track.drums ? [1, 2, 3, ...(notes.some((note) => note[4] === 0) ? [0] : [])]
      : Array.from({ length: Math.max(1, track.parts) }, (_, index) => index + 1);
  return parts.map((number) => ({
    label: number === 0 ? 'Inne' : partName(track, number),
    notes: notes.filter((note) => note[4] === number).map(([start, length]) => [start, length] as [number, number]),
  }));
}

// The whole song: one row per track with notes.
export const songRows = (preview: PlayerPreview, song: PlayerSong): NoteRow[] =>
  song.tracks.filter((track) => track.note_count > 0).map((track) => ({
    label: track.name,
    notes: (preview.tracks.find((candidate) => candidate.index === track.index)?.notes ?? [])
      .map(([start, length]) => [start, length] as [number, number]),
  }));

export const planRows = (preview: PlayerPreview): NoteRow[] =>
  [{ label: 'Plan', notes: preview.plan.map(([start, length]) => [start, length] as [number, number]) }];

export type PlayerTrack = z.infer<typeof playerTrackSchema>;
export type PlayerSong = z.infer<typeof playerSongSchema>;

const noteNames = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];

// MIDI note number to scientific pitch (60 = C4).
export const noteName = (key: number | null) =>
  key === null ? '–' : `${noteNames[key % 12]}${Math.floor(key / 12) - 1}`;

// Column and list labels of a part: drums have fixed parts, a chord counts from its top note.
export const drumPartNames = ['Stopa', 'Werbel', 'Talerze'];
export const partName = (track: PlayerTrack, part: number) =>
  track.drums ? drumPartNames[part - 1] ?? `Część ${part}` : `Nuta ${part}`;

export const ruleLabels: Record<string, string> = {
  drums: 'perkusja → uderzenia HDD',
  vocal: 'wokal → LSM 1',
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
