import { useState } from 'react';
import { useMutation } from '@tanstack/react-query';
import { controlStyle, sectionStyle } from '../../shared/ui/styles';
import { useConnectionStore } from '../connection/connection.store';
import { loadSong, playerCommand, remapSong, type PlayerCommand } from './player.api';
import { usePlayerStore } from './player.store';
import { DevicePicker } from './DevicePicker';
import {
  arrangerLabel, describeFault, exportMapping, formatTime, importMapping, manualEdits, noteName, omissionLabels, playerStateLabels, ruleLabels,
  type PlayerSong,
} from './player.types';

// Music player (docs/decisions/music-player.md): the MIDI file is read and arranged in the
// backend (arranger A) and shown here; the plan is sent to the ESP32, which plays it on
// its own clock. The state below comes from PLR INFO over the WebSocket.
export function PlayerSection({ busy }: { busy: boolean }) {
  const [song, setSong] = useState<PlayerSong | null>(null);
  // Devices per track the user changed; other tracks keep the arranger's choice.
  const [edits, setEdits] = useState<Record<number, string[]>>({});
  const [imported, setImported] = useState<string | null>(null);
  const [importError, setImportError] = useState<string | null>(null);
  const load = useMutation({
    mutationFn: loadSong,
    retry: false,
    // A mapping saved for this file comes back as manual tracks; keep them as edits so the
    // next change sends them again instead of dropping them.
    onSuccess: (loaded) => { setSong(loaded); setEdits(manualEdits(loaded)); setImported(null); setImportError(null); },
  });
  const remap = useMutation({
    mutationFn: remapSong,
    retry: false,
    onSuccess: (mapped) => { setSong(mapped); setEdits(manualEdits(mapped)); },
  });
  const connection = useConnectionStore((state) => state.connection);
  const socketState = useConnectionStore((state) => state.socketState);
  const device = usePlayerStore((state) => state.device);
  const command = useMutation({ mutationFn: playerCommand, retry: false });
  const error = load.error ?? remap.error ?? command.error;
  const omitted = song ? Object.entries(song.summary.omitted) : [];
  const changed = song !== null && JSON.stringify(edits) !== JSON.stringify(manualEdits(song));
  const devicesOf = (track: PlayerSong['tracks'][number]) => edits[track.index] ?? track.devices;
  // Applying freezes every track with notes as it is shown, so a device freed by a change stays
  // free: otherwise the arranger hands it to the busiest automatic track again (a broken FDD 1
  // would come back on every apply). A track shown without a device is saved as skipped.
  const frozen = (current: PlayerSong) => current.tracks.filter((track) => track.note_count > 0)
    .map((track) => ({ track: track.index, devices: devicesOf(track) }));
  // A device picked for one track leaves the track that played it, so no device plays two tracks.
  const pick = (current: PlayerSong, index: number, devices: string[]) => setEdits((previous) => {
    const next = { ...previous, [index]: devices };
    for (const other of current.tracks) {
      if (other.index === index) continue;
      const own = previous[other.index] ?? other.devices;
      if (own.some((device) => devices.includes(device)))
        next[other.index] = own.filter((device) => !devices.includes(device));
    }
    return next;
  });
  const live = socketState === 'ready' && connection?.connected === true && device !== null;
  const state = device?.state ?? 'empty';
  // The song holds the instruments from PLAY until it is over and its drives are parked.
  const holding = state === 'preparing' || state === 'playing' || state === 'paused';
  const uploaded = device?.uploaded ?? null;
  const stale = song !== null && uploaded !== null && uploaded.revision !== song.revision;
  const can = (allowed: boolean) => !live || busy || command.isPending || !allowed;
  const run = (name: PlayerCommand) => command.mutate(name);

  const download = (current: PlayerSong) => {
    const url = URL.createObjectURL(new Blob([exportMapping(current)], { type: 'application/json' }));
    const link = document.createElement('a');
    link.href = url;
    link.download = `${current.name}.json`;
    link.click();
    URL.revokeObjectURL(url);
  };

  // The imported file replaces the whole manual mapping and is saved like "Zastosuj przypisanie".
  const upload = async (file: File, current: PlayerSong) => {
    setImported(null);
    setImportError(null);
    try {
      const { overrides, ignored, otherSong } = importMapping(await file.text(), current);
      remap.mutate(overrides);
      setImported(`Wczytano ${overrides.length} ścieżek z ${file.name}`
        + (ignored > 0 ? `; pominięto ${ignored}, które nie pasują do tego pliku MIDI` : '')
        + (otherSong ? ' (plik był zapisany dla innego utworu)' : '') + '.');
    } catch {
      setImportError(`${file.name} nie jest plikiem przypisania (JSON z polami song i tracks).`);
    }
  };

  return (
    <section className={sectionStyle}>
      <h2 className="text-[20px]">Odtwarzacz MIDI</h2>
      <p>Plik MIDI jest czytany jak przez syntezator i przydzielany do urządzeń przez aranżera
        {song ? ` ${arrangerLabel(song.arranger)}` : ' A'}: perkusja na HDD 1–3 jako uderzenia (HDD gra tylko perkusję), wokal na LSM 1,
        pozostałe ścieżki na FDD 1–12, potem LSM 2–4, najpierw te z największą liczbą nut.
        Po wysłaniu ESP32 gra utwór na własnym zegarze; granie potrzebuje ATX ON i wolnych instrumentów.
        Odtwarzanie nie było jeszcze sprawdzone na sprzęcie.</p>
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
                <td><DevicePicker trackName={track.name} drums={track.drums} devices={devicesOf(track)}
                  usedBy={new Map(song.tracks.filter((other) => other.index !== track.index)
                    .flatMap((other) => devicesOf(other).map((device) => [device, other.name] as const)))}
                  onChange={(devices) => pick(song, track.index, devices)} /></td>
                <td>{track.rule ? ruleLabels[track.rule] ?? track.rule : track.note_count > 0 ? 'brak wolnego urządzenia' : '–'}</td>
              </tr>
            ))}</tbody>
          </table>
          <p>Wybierz urządzenie z listy; „+” dodaje kolejne urządzenie, które gra tę samą ścieżkę, „×” je usuwa,
            „pomiń ścieżkę” ją wyłącza. Jedno urządzenie gra jedną ścieżkę: wybranie urządzenia innej ścieżki
            zabiera je tamtej (bez urządzeń zostaje pominięta). „Zastosuj przypisanie” zapisuje wszystkie ścieżki
            tak, jak są pokazane, więc zwolnione urządzenie (np. niesprawny FDD 1) zostaje wolne.</p>
          <button className={controlStyle} disabled={remap.isPending || !changed}
            onClick={() => remap.mutate(frozen(song))}>
            Zastosuj przypisanie
          </button>
          <button className={controlStyle} disabled={remap.isPending}
            onClick={() => { setEdits({}); remap.mutate([]); }}>Przywróć automatyczne</button>{' '}
          <button className={controlStyle} disabled={Object.keys(manualEdits(song)).length === 0}
            onClick={() => download(song)}>Eksportuj JSON</button>{' '}
          <label>Importuj JSON <input className={controlStyle} aria-label="Importuj JSON" type="file"
            accept=".json,application/json" disabled={remap.isPending}
            onChange={(event) => {
              const file = event.target.files?.[0];
              event.target.value = '';
              if (file) void upload(file, song);
            }} /></label>
          {imported && <p>{imported}</p>}
          {importError && <p role="alert">{importError}</p>}
          <p>{song.mapping_file
            ? `Przypisanie ręczne zapisane w ${song.mapping_file}; wraca przy każdym wczytaniu pliku o tej nazwie.`
            : 'Przypisanie automatyczne. „Zastosuj przypisanie” zapisuje ręczne zmiany do pliku JSON dla tego pliku MIDI.'}
            {' '}„Eksportuj JSON” pobiera ręczne przypisanie, „Importuj JSON” wczytuje je z pliku i zapisuje.
            {song.mapping_ignored > 0 && ` Pominięto ${song.mapping_ignored} zapisanych ścieżek, które nie pasują już do pliku MIDI.`}</p>
          <p>Nuty źródłowe: {song.summary.source_notes} · bez zmian: {song.summary.as_written} ·
            przesunięte o oktawy: {song.summary.shifted} · skrócone: {song.summary.shortened}
            {omitted.length > 0 && ` · pominięte: ${omitted
              .map(([reason, count]) => `${omissionLabels[reason] ?? reason} ${count}`).join(', ')}`}</p>
        </>
      )}
      <h3>Na ESP32</h3>
      {!live ? <p>Połącz firmware z odtwarzaczem (PLR).</p> : (
        <p>{uploaded ? `${uploaded.name} · ${arrangerLabel(uploaded.arranger)} · ${uploaded.notes} nut` : 'Utwór bez opisu'}
          {' · '}stan: {playerStateLabels[state]}
          {state !== 'empty' && ` · ${formatTime(device.position_ms / 1000)} / ${formatTime(device.length_ms / 1000)}`}
          {state !== 'empty' && ` · zagrane nuty: ${device.started}, odrzucone: ${device.refused}`}</p>
      )}
      {live && describeFault(device) && <p role="alert">Utwór przerwany. {describeFault(device)}</p>}
      {live && device.refused > 0 && (
        <p>Silniki odrzuciły {device.refused} nut (na przykład uderzenie HDD w czasie odpoczynku cewki); utwór grał dalej.</p>
      )}
      {uploaded && (uploaded.dropped > 0 || uploaded.clipped > 0) && (
        <p>Przy zaokrągleniu do milisekund pominięto {uploaded.dropped} nut (zbyt krótkie albo nakładające się),
          skrócono do 60 s: {uploaded.clipped}.</p>
      )}
      {stale && <p>Tabela różni się od utworu na ESP32; wyślij go ponownie.</p>}
      <button className={controlStyle} disabled={can(song !== null && !holding)} onClick={() => run('upload')}>
        Wyślij do ESP32
      </button>{' '}
      <button className={controlStyle}
        disabled={can(state === 'loaded' || state === 'done' || state === 'error' || state === 'paused')}
        onClick={() => run('play')}>{state === 'paused' ? 'Wznów' : 'Graj'}</button>{' '}
      <button className={controlStyle} disabled={can(state === 'playing')} onClick={() => run('pause')}>Pauza</button>{' '}
      <button className={controlStyle} disabled={can(state === 'playing' || state === 'paused')}
        onClick={() => run('restart')}>Od początku</button>{' '}
      <button className={controlStyle} disabled={!live || !holding || command.isPending} onClick={() => run('stop')}>
        Stop
      </button>
      {error && <p role="alert">{error.message}</p>}
    </section>
  );
}
