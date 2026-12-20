import { readResponse } from '../../shared/http/readResponse';
import { playerSongSchema, type PlayerSong } from './player.types';

export async function loadSong(file: File): Promise<PlayerSong> {
  const form = new FormData();
  form.append('file', file);
  const response = await fetch('/api/player/song', { method: 'POST', body: form });
  return playerSongSchema.parse(await readResponse(response, 'Nie udało się wczytać pliku MIDI'));
}

// Overrides: tracks mapped by hand; an empty device list skips the track.
export async function remapSong(overrides: { track: number; devices: string[] }[]): Promise<PlayerSong> {
  const response = await fetch('/api/player/mapping', {
    method: 'PUT',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ overrides }),
  });
  return playerSongSchema.parse(await readResponse(response, 'Nie udało się zmienić przypisania'));
}
