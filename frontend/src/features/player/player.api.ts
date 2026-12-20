import { readResponse } from '../../shared/http/readResponse';
import { playerPreviewSchema, playerSongSchema, type PlayerPreview, type PlayerSong, type TrackDevices } from './player.types';

export async function loadSong(file: File): Promise<PlayerSong> {
  const form = new FormData();
  form.append('file', file);
  const response = await fetch('/api/player/song', { method: 'POST', body: form });
  return playerSongSchema.parse(await readResponse(response, 'Nie udało się wczytać pliku MIDI'));
}

// Overrides: tracks mapped by hand, devices positional per part (null leaves a part out);
// an empty device list skips the track.
export async function remapSong(overrides: { track: number; devices: TrackDevices }[]): Promise<PlayerSong> {
  const response = await fetch('/api/player/mapping', {
    method: 'PUT',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ overrides }),
  });
  return playerSongSchema.parse(await readResponse(response, 'Nie udało się zmienić przypisania'));
}

export async function loadPreview(): Promise<PlayerPreview> {
  const response = await fetch('/api/player/preview');
  return playerPreviewSchema.parse(await readResponse(response, 'Nie udało się pobrać nut do podglądu'));
}

// The ESP32 side; PLR INFO snapshots over the WebSocket own the displayed state.
export type PlayerCommand = 'upload' | 'play' | 'pause' | 'restart' | 'stop';
const commandErrors: Record<PlayerCommand, string> = {
  upload: 'Nie udało się wysłać utworu do ESP32',
  play: 'Nie udało się uruchomić utworu',
  pause: 'Nie udało się zatrzymać utworu',
  restart: 'Nie udało się wrócić na początek',
  stop: 'Nie udało się zakończyć utworu',
};
export async function playerCommand(command: PlayerCommand): Promise<void> {
  const response = await fetch(`/api/player/${command}`, { method: 'POST' });
  await readResponse(response, commandErrors[command]);
}
