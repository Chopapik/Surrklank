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
});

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

// "FDD 3 + HDD 4" -> ["FDD 3", "HDD 4"]; "-" or nothing skips the track.
export const parseDevices = (text: string) =>
  text.trim() === '-' ? [] : text.split(/[+,]/).map((part) => part.trim()).filter((part) => part.length > 0);

export const arrangerLabel = (arranger: { variant: string; version: number }) =>
  `${arranger.variant} v${arranger.version}`;

export const formatTime = (seconds: number) =>
  `${Math.floor(seconds / 60)}:${String(Math.floor(seconds % 60)).padStart(2, '0')}`;
