import { useState } from 'react';
import { useMutation } from '@tanstack/react-query';
import { controlStyle, sectionStyle } from '../../shared/ui/styles';
import { loadSong, remapSong } from './player.api';
import { arrangerLabel, formatTime, noteName, omissionLabels, parseDevices, ruleLabels, type PlayerSong } from './player.types';

// Music player (docs/decisions/music-player.md), step 1: the MIDI file is read and arranged in
// the backend (arranger A v1) and shown here; upload to the ESP32 and playback come next.
export function PlayerSection() {
  const [song, setSong] = useState<PlayerSong | null>(null);
  // Device text per track the user edited; other tracks keep the arranger's choice.
  const [edits, setEdits] = useState<Record<number, string>>({});
  const load = useMutation({
    mutationFn: loadSong,
    retry: false,
    onSuccess: (loaded) => { setSong(loaded); setEdits({}); },
  });
  const remap = useMutation({ mutationFn: remapSong, retry: false, onSuccess: setSong });
  const error = load.error ?? remap.error;
  const omitted = song ? Object.entries(song.summary.omitted) : [];

  return (
    <section className={sectionStyle}>
      <h2 className="text-[20px]">Odtwarzacz MIDI</h2>
      <p>Plik MIDI jest czytany jak przez syntezator i przydzielany do urządzeń przez aranżera
        {song ? ` ${arrangerLabel(song.arranger)}` : ' A'}: perkusja na HDD 1–3 jako uderzenia, wokal na LSM 1 i HDD 4 razem,
        pozostałe ścieżki na FDD 1–12, potem LSM 2–4, najpierw te z największą liczbą nut.
        Wysyłanie do ESP32 i granie jeszcze nie działa.</p>
      <label>Plik MIDI <input className={controlStyle} aria-label="Plik MIDI" type="file" accept=".mid,.midi,audio/midi"
        disabled={load.isPending}
        onChange={(event) => { const file = event.target.files?.[0]; if (file) load.mutate(file); }} /></label>
      {song && (
        <>
          <p>{song.name} · {formatTime(song.length_s)} · zakresy (nominalne, niezmierzone):{' '}
            {Object.entries(song.ranges_hz).map(([instrument, range]) => `${instrument} ${range} Hz`).join(', ')}</p>
          <table className="w-full text-left">
            <thead><tr><th>Ścieżka</th><th>Kanał</th><th>Nuty</th><th>Zakres</th><th>Urządzenia</th><th>Reguła</th></tr></thead>
            <tbody>{song.tracks.map((track) => (
              <tr key={track.index}>
                <td>{track.name}</td>
                <td>{track.channel}{track.drums ? ' (perkusja)' : ''}</td>
                <td>{track.note_count}</td>
                <td>{noteName(track.lowest_key)}–{noteName(track.highest_key)}</td>
                <td><input className={controlStyle + ' w-[160px]'} aria-label={`Urządzenia ${track.name}`}
                  value={edits[track.index] ?? track.devices.join(' + ')}
                  placeholder="-"
                  onChange={(event) => setEdits((current) => ({ ...current, [track.index]: event.target.value }))} /></td>
                <td>{track.rule ? ruleLabels[track.rule] ?? track.rule : track.note_count > 0 ? 'brak wolnego urządzenia' : '–'}</td>
              </tr>
            ))}</tbody>
          </table>
          <p>Wpisz np. „FDD 3” albo „LSM 1 + HDD 4”; „-” pomija ścieżkę. Jedno urządzenie gra jedną ścieżkę.</p>
          <button className={controlStyle} disabled={remap.isPending || Object.keys(edits).length === 0}
            onClick={() => remap.mutate(Object.entries(edits)
              .map(([track, text]) => ({ track: Number(track), devices: parseDevices(text) })))}>
            Zastosuj przypisanie
          </button>
          <button className={controlStyle} disabled={remap.isPending}
            onClick={() => { setEdits({}); remap.mutate([]); }}>Przywróć automatyczne</button>
          <p>Nuty źródłowe: {song.summary.source_notes} · bez zmian: {song.summary.as_written} ·
            przesunięte o oktawy: {song.summary.shifted} · skrócone: {song.summary.shortened}
            {omitted.length > 0 && ` · pominięte: ${omitted
              .map(([reason, count]) => `${omissionLabels[reason] ?? reason} ${count}`).join(', ')}`}</p>
        </>
      )}
      {error && <p role="alert">{error.message}</p>}
    </section>
  );
}
