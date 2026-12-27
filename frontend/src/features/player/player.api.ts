import type { z } from 'zod';
import { readResponse } from '../../shared/http/readResponse';
import { playerPreviewSchema, playerSongSchema, type PlayerPreview, type PlayerSong, type TrackDevices } from './player.types';

function parse<T>(schema: z.ZodType<T>, data: unknown): T {
  const result = schema.safeParse(data);
  if (!result.success) throw new Error('Strona i aplikacja są w różnych wersjach. Uruchom aplikację ponownie i odśwież stronę.');
  return result.data;
}

export async function loadSong(file: File): Promise<PlayerSong> {
  const form = new FormData();
  form.append('file', file);
  const response = fetch('/api/player/song', { method: 'POST', body: form });
  return parse(playerSongSchema, await readResponse(response, 'Nie udało się wczytać pliku MIDI. Wybierz plik .mid do 1 MB.'));
}

// The song the backend still holds, or null (404) when no file was loaded since it started.
export async function currentSong(): Promise<PlayerSong | null> {
  const request = fetch('/api/player/song')
    .then((response) => (response.status === 404 ? new Response('null') : response));
  return parse(playerSongSchema.nullable(), await readResponse(request, 'Nie udało się przywrócić utworu. Wczytaj plik MIDI ponownie.'));
}

// Overrides: tracks mapped by hand, devices positional per part (null leaves a part out);
// an empty device list skips the track.
export async function remapSong(overrides: { track: number; devices: TrackDevices }[]): Promise<PlayerSong> {
  const response = fetch('/api/player/mapping', {
    method: 'PUT',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ overrides }),
  });
  return parse(playerSongSchema, await readResponse(response, 'Nie udało się zmienić przypisania. Kliknij „Zastosuj przypisanie” jeszcze raz.'));
}

export async function loadPreview(): Promise<PlayerPreview> {
  const response = fetch('/api/player/preview');
  return parse(playerPreviewSchema, await readResponse(response, 'Nie udało się pobrać nut do podglądu. Wczytaj plik MIDI ponownie.'));
}

// The ESP32 side; PLR INFO snapshots over the WebSocket own the displayed state.
export type PlayerCommand = 'upload' | 'play' | 'pause' | 'restart' | 'stop';
const commandErrors: Record<PlayerCommand, string> = {
  upload: 'Nie potwierdzono wysłania utworu. Sprawdź stan utworu, zanim spróbujesz ponownie.',
  play: 'Nie potwierdzono uruchomienia utworu. Sprawdź stan utworu, zanim spróbujesz ponownie.',
  pause: 'Nie potwierdzono pauzy. Sprawdź stan utworu, zanim spróbujesz ponownie.',
  restart: 'Nie potwierdzono powrotu na początek. Sprawdź stan utworu, zanim spróbujesz ponownie.',
  stop: 'Nie potwierdzono zatrzymania utworu. Kliknij „Stop wszystko” albo naciśnij STOP na panelu.',
};
export async function playerCommand(command: PlayerCommand): Promise<void> {
  const response = fetch(`/api/player/${command}`, { method: 'POST' });
  await readResponse(response, commandErrors[command]);
}
