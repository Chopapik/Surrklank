import { useEffect, useRef, useState } from 'react';
import { useMutation } from '@tanstack/react-query';
import { controlStyle, sectionStyle } from '../../shared/ui/styles';
import { useConnectionStore } from '../connection/connection.store';
import { useHddStore } from '../hdd/hdd.store';
import { useLaboratoryStore } from '../laboratory/laboratory.store';
import { useLsmStore } from '../lsm/lsm.store';
import { loadPreview, loadSong, playerCommand, remapSong, type PlayerCommand } from './player.api';
import { usePlayerStore } from './player.store';
import { NoteMap, rowColors } from './NoteMap';
import { PartPicker } from './PartPicker';
import { playPreview, previewPosition, seekPreview, stopPreview, type PreviewNote } from './preview';
import {
  arrangerLabel, describeFault, drumPartNames, exportMapping, formatTime, importMapping, isLaboratoryPlaying, isSongHolding, manualEdits, maxParts, noteName,
  omissionLabels, partName, planPreview, planRows, playerStateLabels, ruleLabels, songPreview, songRows, trackPreview,
  trackRows, trimDevices, type NoteRow, type PlayerPreview, type PlayerSong, type TrackDevices,
} from './player.types';

// Music player (docs/decisions/music-player.md): the MIDI file is read and arranged in the
// backend (arranger A) and shown here; the plan is sent to the ESP32, which plays it on
// its own clock. The state below comes from PLR INFO over the WebSocket.
export function PlayerSection({ busy }: { busy: boolean }) {
  const [song, setSong] = useState<PlayerSong | null>(null);
  // Devices per track the user changed (positional, one per part); other tracks keep the arranger's choice.
  const [edits, setEdits] = useState<Record<number, TrackDevices>>({});
  // The preview playing now ("plan", "song", "t<track>" or "t<track>p<part>"), its notes per revision.
  const [playing, setPlaying] = useState<string | null>(null);
  const [previewError, setPreviewError] = useState<string | null>(null);
  const preview = useRef<PlayerPreview | null>(null);
  // The one seek bar of the page, in song seconds: where the playing preview is, and where the
  // next preview starts. Preview only for now; the ESP32 song position may use it later.
  const [position, setPosition] = useState(0);
  // The note map under the bar: the rows of the last preview started (kept after it stops).
  const [rows, setRows] = useState<NoteRow[]>([]);
  // While the bar is moved by hand, the playing preview must not pull it back.
  const seeking = useRef<ReturnType<typeof setTimeout> | null>(null);
  useEffect(() => stopPreview, []);
  useEffect(() => {
    if (playing === null) return;
    const timer = setInterval(() => {
      const now = previewPosition();
      if (now !== null && seeking.current === null) setPosition(now);
    }, 200);
    return () => clearInterval(timer);
  }, [playing]);
  // Every move of the bar restarts the sound, so a drag seeks only once it pauses for 150 ms.
  const seek = (seconds: number) => {
    setPosition(seconds);
    if (seeking.current !== null) clearTimeout(seeking.current);
    seeking.current = setTimeout(() => { seeking.current = null; seekPreview(seconds); }, 150);
  };
  const [imported, setImported] = useState<string | null>(null);
  const [importError, setImportError] = useState<string | null>(null);
  const load = useMutation({
    mutationFn: loadSong,
    retry: false,
    // A mapping saved for this file comes back as manual tracks; keep them as edits so the
    // next change sends them again instead of dropping them.
    onSuccess: (loaded) => {
      stopPreview();
      setPlaying(null);
      setPosition(0);
      setRows([]);
      setSong(loaded); setEdits(manualEdits(loaded)); setImported(null); setImportError(null);
    },
  });
  const remap = useMutation({
    mutationFn: remapSong,
    retry: false,
    onSuccess: (mapped) => { setSong(mapped); setEdits(manualEdits(mapped)); },
  });
  const connection = useConnectionStore((state) => state.connection);
  const socketState = useConnectionStore((state) => state.socketState);
  const device = usePlayerStore((state) => state.device);
  const laboratoryPlaying = isLaboratoryPlaying(useLaboratoryStore((state) => state.snapshot),
    useLsmStore((state) => state.snapshot), useHddStore((state) => state.snapshot));
  const command = useMutation({ mutationFn: playerCommand, retry: false });
  const error = load.error ?? remap.error ?? command.error;
  const omitted = song ? Object.entries(song.summary.omitted) : [];
  const changed = song !== null && JSON.stringify(edits) !== JSON.stringify(manualEdits(song));
  const devicesOf = (track: PlayerSong['tracks'][number]) => edits[track.index] ?? track.devices;
  // Applying freezes every track with notes as it is shown, so a device freed by a change stays
  // free: otherwise the arranger hands it to the busiest automatic track again (a broken FDD 1
  // would come back on every apply). A track shown without a device is saved as skipped.
  const frozen = (current: PlayerSong) => current.tracks.filter((track) => track.note_count > 0)
    .map((track) => ({ track: track.index, devices: trimDevices(devicesOf(track)) }));
  // A device picked for one part leaves the track that played it, so no device plays two
  // tracks; the other track keeps its other parts in place.
  const pick = (current: PlayerSong, index: number, part: number, devices: string[]) => setEdits((previous) => {
    const track = current.tracks.find((candidate) => candidate.index === index);
    const own = [...(previous[index] ?? track?.devices ?? [])];
    while (own.length < part) own.push([]);
    own[part - 1] = devices;
    const next = { ...previous, [index]: trimDevices(own) };
    for (const other of current.tracks) {
      const theirs = previous[other.index] ?? other.devices;
      if (other.index !== index && theirs.some((list) => list.some((device) => devices.includes(device))))
        next[other.index] = trimDevices(theirs.map((list) => list.filter((device) => !devices.includes(device))));
    }
    return next;
  });
  const columns = song === null ? 1 : Math.min(maxParts,
    Math.max(1, ...song.tracks.filter((track) => track.note_count > 0).map((track) => track.parts)));

  // A second press of the playing preview stops it; another preview replaces it. The notes come
  // from the backend once per revision, so the plan preview follows the applied mapping.
  type Build = (notes: PlayerPreview) => PreviewNote[];
  type Rows = (notes: PlayerPreview) => NoteRow[];
  const listen = async (id: string, build: Build, rowsOf: Rows) => {
    if (playing === id) { stopPreview(); setPlaying(null); return; }
    setPreviewError(null);
    try {
      const notes = preview.current?.revision === song?.revision && preview.current ? preview.current : await loadPreview();
      preview.current = notes;
      setRows(rowsOf(notes));
      // A preview starts where the bar points; at the end the bar goes back to the start.
      playPreview(build(notes), () => {
        setPlaying((now) => (now === id ? null : now));
        setPosition(0);
      }, position);
      setPlaying(id);
    } catch (problem) {
      setPlaying(null);
      setPreviewError(problem instanceof Error ? problem.message : 'Podgląd nie działa w tej przeglądarce');
    }
  };
  const previewButton = (id: string, label: string, build: Build, rowsOf: Rows, text = '▶') => (
    <button className={controlStyle} aria-label={label} title={label} onClick={() => void listen(id, build, rowsOf)}>
      {playing === id ? '■' : text}
    </button>
  );
  const live = socketState === 'ready' && connection?.connected === true && device !== null;
  const state = device?.state ?? 'empty';
  const holding = isSongHolding(device);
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

  // Both ways of dropping the manual mapping ask first, because the saved file cannot be restored.
  const mayDropMapping = (current: PlayerSong, question: string) =>
    (current.mapping_file === null && !changed) || window.confirm(question);

  // The imported file replaces the whole manual mapping and is saved like "Zastosuj przypisanie".
  const upload = async (file: File, current: PlayerSong) => {
    setImported(null);
    setImportError(null);
    try {
      const { overrides, ignored, otherSong } = importMapping(await file.text(), current);
      // Sending no tracks would delete the saved mapping instead of importing anything.
      if (overrides.length === 0) {
        setImportError(`Żadna ścieżka z ${file.name} nie pasuje do tego pliku MIDI. Przypisanie zostało bez zmian.`);
        return;
      }
      if (!mayDropMapping(current, `Zastąpić ręczne przypisanie utworu ${current.name} plikiem ${file.name}? Tego nie można cofnąć.`)) return;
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
        Jedno urządzenie gra najwyższą nutę akordu; kolejne urządzenia ścieżki grają kolejne nuty akordu.
        Po wysłaniu ESP32 gra utwór na własnym zegarze; granie potrzebuje ATX ON i wolnych instrumentów.
        Odtwarzanie nie było jeszcze sprawdzone na sprzęcie.</p>
      <label>Plik MIDI <input className={controlStyle} aria-label="Plik MIDI" type="file" accept=".mid,.midi,audio/midi"
        disabled={load.isPending}
        onChange={(event) => { const file = event.target.files?.[0]; if (file) load.mutate(file); }} /></label>
      {song && (
        <>
          <p>{song.name} · {formatTime(song.length_s)} · zakresy (nominalne, niezmierzone):{' '}
            {Object.entries(song.ranges_hz).map(([instrument, range]) => `${instrument} ${range} Hz`).join(', ')}</p>
          <p>Podgląd w przeglądarce (fala prostokątna, podobna do brzęczenia FDD):{' '}
            {previewButton('song', 'Podgląd oryginału', (notes) => songPreview(notes, song),
              (notes) => songRows(notes, song), '▶ Oryginał')}
            {previewButton('plan', 'Podgląd planu', planPreview, planRows, '▶ Plan (jak zagrają urządzenia)')}
            {playing && <button className={controlStyle} onClick={() => { stopPreview(); setPlaying(null); }}>■ Zatrzymaj</button>}
          </p>
          <div className="grid grid-cols-[180px_1fr] gap-x-[12px] items-center max-w-[1000px]">
            <label htmlFor="player-position">Pozycja podglądu<br />{formatTime(position)} / {formatTime(song.length_s)}</label>
            <input id="player-position" className="w-full" type="range" aria-label="Pozycja podglądu"
              min={0} max={Math.ceil(song.length_s)} step={0.1} value={Math.min(position, Math.ceil(song.length_s))}
              onChange={(event) => seek(Number(event.target.value))} />
            {/* Legend and map keep their height while empty, so the table below does not jump. */}
            <ul className="h-[96px] overflow-y-auto text-[12px] list-none p-0 m-0" aria-label="Legenda mapy nut">
              {rows.map((row, index) => (
                <li key={index} className="whitespace-nowrap overflow-hidden text-ellipsis">
                  <span className="inline-block w-[10px] h-[10px] mr-[6px]"
                    style={{ background: rowColors[index % rowColors.length] }} />{row.label}
                </li>
              ))}
            </ul>
            <NoteMap rows={rows} lengthS={Math.ceil(song.length_s)} onSeek={seek} />
          </div>
          {previewError && <p role="alert">{previewError}</p>}
          <table className="w-full text-left">
            <thead><tr>
              <th>Podgląd</th><th>Ścieżka</th><th>Kanał</th><th>Nuty</th><th>Akord</th><th>Zakres</th>
              {Array.from({ length: columns }, (_, column) => (
                <th key={column}>Nuta {column + 1}{column === 0 ? ' (najwyższa)' : ''}</th>
              ))}
              <th>Reguła</th>
            </tr></thead>
            <tbody>{song.tracks.map((track) => {
              const devices = devicesOf(track);
              const usedBy = new Map(song.tracks.filter((other) => other.index !== track.index)
                .flatMap((other) => devicesOf(other).flat().map((device) => [device, other.name] as const)));
              const parts = track.note_count > 0 ? Math.min(track.parts, maxParts) : 0;
              return (
                <tr key={track.index}>
                  <td>{track.note_count > 0
                    && previewButton(`t${track.index}`, `Podgląd ścieżki ${track.name}`, (notes) => trackPreview(notes, track),
                      (notes) => trackRows(notes, track))}</td>
                  <td>{track.name}</td>
                  <td>{track.channel}{track.drums ? ' (perkusja)' : ''}</td>
                  <td>{track.note_count}</td>
                  <td>{track.drums || track.note_count === 0 ? '–' : track.parts}</td>
                  <td>{noteName(track.lowest_key)}–{noteName(track.highest_key)}</td>
                  {Array.from({ length: columns }, (_, column) => {
                    const part = column + 1;
                    if (column >= parts) return <td key={column} />;
                    const label = `${partName(track, part)} ${track.name}`;
                    return (
                      <td key={column} className="whitespace-nowrap">
                        {track.drums && <div className="text-[12px]">{drumPartNames[column]}</div>}
                        <PartPicker label={label} drums={track.drums} devices={devices[column] ?? []}
                          ownOthers={devices.filter((_, index) => index !== column).flat()} usedBy={usedBy}
                          onChange={(chosen) => pick(song, track.index, part, chosen)} />
                        {previewButton(`t${track.index}p${part}`, `Podgląd ${label}`,
                          (notes) => trackPreview(notes, track, part), (notes) => trackRows(notes, track, part))}
                      </td>
                    );
                  })}
                  <td>{track.rule ? ruleLabels[track.rule] ?? track.rule : track.note_count > 0 ? 'brak wolnego urządzenia' : '–'}</td>
                </tr>
              );
            })}</tbody>
          </table>
          <p>Każda kolumna „Nuta” to jedna część ścieżki: Nuta 1 gra najwyższą nutę każdego akordu ścieżki, Nuta 2 następną
            niższą i tak dalej („Akord” mówi, ile nut ścieżka gra naraz najwięcej). Pojedyncze nuty melodii trafiają
            do Nuty 1. W jednej komórce można zaznaczyć kilka urządzeń: wszystkie grają tę nutę razem
            (podwojenie). Perkusja ma stałe części: stopa, werbel, talerze. „–” zostawia część bez urządzenia;
            ścieżka bez urządzeń jest pominięta. Jedno urządzenie gra jedną część jednej ścieżki: wybranie urządzenia innej ścieżki
            zabiera je tamtej. ▶ przy ścieżce gra ją całą tak, jak jest w pliku; ▶ przy nucie gra tylko tę część,
            jedną nutę naraz, w oryginalnej wysokości. Suwak „Pozycja podglądu” przeskakuje w grającym podglądzie,
            a bez grania ustawia miejsce, od którego ▶ zacznie. Pod suwakiem mapa nut ostatniego podglądu: jeden kolorowy
            wiersz na nutę akordu (albo na ścieżkę przy „Oryginał”); kliknięcie w mapę przeskakuje w to miejsce. „Plan” gra ostatnio zastosowane przypisanie z przesunięciami
            o oktawy. „Wyczyść wszystkie” ustawia „–” we wszystkich polach (do zapisania przez „Zastosuj przypisanie”),
            żeby zacząć przypisanie od zera. „Zastosuj przypisanie” zapisuje wszystkie ścieżki tak, jak są pokazane, więc zwolnione
            urządzenie (np. niesprawny FDD 1) zostaje wolne.</p>
          <button className={controlStyle} disabled={remap.isPending || !changed}
            onClick={() => remap.mutate(frozen(song))}>
            Zastosuj przypisanie
          </button>
          <button className={controlStyle} disabled={remap.isPending || !changed}
            onClick={() => setEdits(manualEdits(song))}>Cofnij zmiany</button>
          <button className={controlStyle} disabled={remap.isPending}
            onClick={() => setEdits(Object.fromEntries(song.tracks.filter((track) => track.note_count > 0)
              .map((track) => [track.index, []])))}>Wyczyść wszystkie</button>{' '}
          <button className={controlStyle} disabled={remap.isPending}
            onClick={() => {
              if (mayDropMapping(song, `Usunąć ręczne przypisanie utworu ${song.name} i wrócić do automatycznego? Tego nie można cofnąć.`)) remap.mutate([]);
            }}>Przywróć automatyczne</button>{' '}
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
      {live && changed && <p>Masz niezastosowane zmiany w tabeli. Zanim wyślesz utwór, kliknij „Zastosuj przypisanie” albo „Cofnij zmiany”.</p>}
      {stale && !changed && <p>Tabela różni się od utworu na ESP32; wyślij go ponownie.</p>}
      {live && laboratoryPlaying && !holding && (
        <p>Laboratorium gra: zatrzymaj FDD, LSM i HDD przed wysłaniem utworu, bo zapis do pamięci ESP32 przerywa granie.</p>
      )}
      <button className={controlStyle} disabled={can(song !== null && !changed && !remap.isPending && !holding && !laboratoryPlaying)} onClick={() => run('upload')}>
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
