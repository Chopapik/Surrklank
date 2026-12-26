import { describe, expect, it } from 'vitest';
import {
  importMapping, isLaboratoryPlaying, planPreview, trackPreview, trimDevices, type PlayerPreview, type PlayerSong, type PlayerTrack,
} from './player.types';

const track = (drums: boolean): PlayerTrack => ({
  index: 0, name: 'Guitar', channel: 1, program: null, drums, note_count: 3, lowest_key: 43, highest_key: 50,
  parts: 2, devices: [['FDD 1']], voice: 'tone', rule: 'busiest',
});

// [start, length, key, velocity, part]
const preview: PlayerPreview = {
  revision: 1,
  tracks: [{ index: 0, notes: [[0, 2, 50, 127, 1], [0, 2, 43, 127, 2], [1, 0.5, 52, 127, 1]] }],
  plan: [[0, 1, 146.8, 0], [0.5, 0, 0, 5]],
};

describe('player preview notes', () => {
  it('plays a whole track as written and one part one note at a time', () => {
    expect(trackPreview(preview, track(false)).map((note) => note.length)).toEqual([2, 2, 0.5]);
    // Part 1 like its device: the held top note is cut when the melody note starts.
    expect(trackPreview(preview, track(false), 1).map((note) => [note.start, note.length])).toEqual([[0, 1], [1, 0.5]]);
    expect(trackPreview(preview, track(false), 2).map((note) => Math.round(note.frequency))).toEqual([98]);
  });

  it('gives drum parts their own sounds and HDD hits in the plan a thud', () => {
    expect(trackPreview(preview, track(true)).map((note) => note.sound)).toEqual(['kick', 'snare', 'kick']);
    expect(planPreview(preview).map((note) => [note.sound, note.gain])).toEqual([['tone', 0.7], ['thud', 0.5]]);
  });

  it('drops trailing empty parts only', () => {
    expect(trimDevices([['FDD 1', 'LSM 2'], [], ['FDD 3'], [], []])).toEqual([['FDD 1', 'LSM 2'], [], ['FDD 3']]);
  });

  it('imports a file saved by A v1 with its doubled devices as one part', () => {
    const song = { tracks: [track(false), { ...track(true), index: 1, name: 'Drums' }] } as unknown as PlayerSong;
    const file = JSON.stringify({ song: 'demo', arranger: 'A v1', tracks: [
      { track: 0, name: 'Guitar', devices: ['LSM 1', 'FDD 10'] },
      { track: 1, name: 'Drums', devices: ['HDD 1', null, 'HDD 3'] }] });
    expect(importMapping(file, song).overrides).toEqual([
      { track: 0, devices: [['LSM 1', 'FDD 10']] }, { track: 1, devices: [['HDD 1'], [], ['HDD 3']] }]);
  });
});

describe('upload guard', () => {
  it('counts any active FDD, LSM or HDD, but not a finished one', () => {
    const fdd = (state: 'parked' | 'ready') => ({ type: 'laboratory' as const, available: true, supported: true,
      devices: [{ device_type: 'fdd' as const, device: 1, sequence: 1, batch: 1, state, frequency_hz: 100, duration_ms: 1000,
        elapsed_ms: 0, track0: true, left_track0: false, toward_zero: false, steps_issued: 0, return_steps: 0,
        position_estimate: 0, error_code: 0, message: null }] });
    const lsm = (state: string) => ({ drive: null,
      lsm: [{ state, error: 'none', frequency_hz: 100, duration_ms: 1000, elapsed_ms: 0, steps: 0 }] });
    const hdd = (state: string, active = false) => ({ state: [state], push_ms: [30], reversed: 0,
      beat: { active, bpm: 120, bars: 4, step: 1 } });
    expect(isLaboratoryPlaying(fdd('parked'), null, null)).toBe(false);
    expect(isLaboratoryPlaying(fdd('parked'), lsm('stopped'), hdd('idle'))).toBe(false);
    expect(isLaboratoryPlaying(fdd('ready'), null, null)).toBe(true);
    expect(isLaboratoryPlaying(fdd('parked'), lsm('playing'), null)).toBe(true);
    expect(isLaboratoryPlaying(fdd('parked'), null, hdd('hit'))).toBe(true);
    expect(isLaboratoryPlaying(fdd('parked'), null, hdd('idle', true))).toBe(true);
  });
});

describe('preview seek', () => {
  it('starts held tones at the seek point and drops earlier hits', async () => {
    const { notesFrom } = await import('./preview');
    const tone = { start: 1, length: 3, frequency: 110, gain: 1, sound: 'tone' as const };
    const hit = { start: 1.5, length: 0.06, frequency: 0, gain: 1, sound: 'thud' as const };
    const later = { ...tone, start: 5, length: 1 };
    expect(notesFrom([later, hit, tone], 2).map((note) => [note.start, note.length])).toEqual([[2, 2], [5, 1]]);
  });
});

describe('note map rows', () => {
  it('gives a track one row per part and a part preview one row', async () => {
    const { trackRows } = await import('./player.types');
    const rows = trackRows(preview, track(false));
    expect(rows.map((row) => [row.label, row.notes.length])).toEqual([['Nuta 1', 2], ['Nuta 2', 1]]);
    expect(trackRows(preview, track(false), 2)).toEqual([{ label: 'Nuta 2', notes: [[0, 2]] }]);
    expect(trackRows(preview, track(true)).map((row) => row.label)).toEqual(['Stopa', 'Werbel', 'Talerze']);
  });
});
