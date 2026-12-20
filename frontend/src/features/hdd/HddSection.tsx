import { useState } from 'react';
import { useMutation } from '@tanstack/react-query';
import { controlStyle, sectionStyle } from '../../shared/ui/styles';
import { useConnectionStore } from '../connection/connection.store';
import { hitHdd, playHdd, setHddArm, setHddDirection, startHddBeat, stopHdd } from './hdd.api';
import { useHddStore } from './hdd.store';
import {
  beatPresets, defaultPattern, describeBeat, describeDrive, emptyPattern, hddDrives, hddLimits, isActive, isFree, isReversed,
  presetPattern, skipsHits, stepsPerBar, toggleStep,
} from './hdd.types';

const inRange = (value: number, low: number, high: number) => Number.isInteger(value) && value >= low && value <= high;

// HDD Laboratory (docs/FIRMWARE.md#hdd-laboratory): voice coils on actuator modules
// 1-2. Tones land softly; hits and beats let the rubber slam the arm. A drive without
// a rubber plays two-way tones only.
export function HddSection({ busy }: { busy: boolean }) {
  const connection = useConnectionStore((state) => state.connection);
  const socketState = useConnectionStore((state) => state.socketState);
  const snapshot = useHddStore((state) => state.snapshot);
  const [selected, setSelected] = useState<number[]>([]);
  const [frequency, setFrequency] = useState(110);
  const [duration, setDuration] = useState(2000);
  const [pushMs, setPushMs] = useState<number[]>(hddDrives.map(() => 10));
  const [toneUs, setToneUs] = useState<number[]>(hddDrives.map(() => hddLimits.toneUs));
  const [bpm, setBpm] = useState(120);
  const [bars, setBars] = useState(4);
  const [pattern, setPattern] = useState(defaultPattern);
  const command = useMutation({ mutationFn: async (run: () => Promise<void>) => run(), retry: false });

  const live = socketState === 'ready' && connection?.connected === true && snapshot !== null;
  const service = connection?.service === true;
  const startable = live && !busy && !service && !command.isPending;
  const validTone = selected.length > 0 && frequency >= 1 && frequency <= hddLimits.hz &&
    inRange(duration, 1, hddLimits.toneMs) && toneUs.every((us) => inRange(us, hddLimits.minToneUs, hddLimits.toneUs));
  const settingsLocked = !live || busy || command.isPending || isActive(snapshot);
  // A drive without a rubber takes no hits: nothing would bring its arm back.
  const freeInBeat = hddDrives.filter((drive) => isFree(snapshot, drive) && pattern[drive - 1].includes('x'));
  const validPush = pushMs.every((ms) => inRange(ms, 1, hddLimits.pushMs));
  const validBeat = validPush && inRange(bpm, 1, hddLimits.bpm) && inRange(bars, 1, hddLimits.bars) &&
    pattern.some((steps) => steps.includes('x')) && freeInBeat.length === 0;
  // Only a note: long hits are allowed, but the ESP32 skips those the coil has no rest for.
  const skipping = validBeat ? hddDrives.filter((drive) => skipsHits(pattern[drive - 1], pushMs[drive - 1], bpm)) : [];
  const beat = describeBeat(snapshot);

  return (
    <section className={sectionStyle}>
      <h2 className="text-[20px]">Laboratorium HDD</h2>
      <p>Cewki głowic dysków, HDD 1–8 = moduły aktuatorów 1 i 2, gniazda M1–M2. Cewka wypycha ramię, gumka ściąga je
        do parkowania. Ton kończy się miękkim parkowaniem, uderzenie puszcza ramię, żeby stuknęło.</p>
      <p>Dysk bez gumki: ramię stoi tam, gdzie je ustawisz ręcznie (najlepiej na środku talerza), a ton pcha i ciągnie
        je na zmianę, więc drga w miejscu i nie uderza w końce. Taki dysk gra tylko tony, bez uderzeń i rytmu.</p>
      {!live && <p>Połącz firmware obsługujące HDD.</p>}
      <table className="w-full text-left">
        <thead><tr><th>Wybór</th><th>Siła [ms]</th><th>Moc tonu [µs]</th><th>Gumka</th><th>Kierunek cewki</th><th>Stan</th>
          <th></th></tr></thead>
        <tbody>{hddDrives.map((drive) => (
          <tr key={drive}>
            <td><label><input type="checkbox" checked={selected.includes(drive)}
              onChange={(event) => setSelected((current) => event.target.checked
                ? [...current, drive].sort((a, b) => a - b) : current.filter((value) => value !== drive))} /> HDD {drive}</label></td>
            <td><input className={controlStyle + ' w-[80px]'} aria-label={`Siła HDD ${drive}`} type="number" min="1"
              max={hddLimits.pushMs} value={pushMs[drive - 1]} onChange={(event) => setPushMs((current) => current.map(
                (ms, index) => index === drive - 1 ? Number(event.target.value) : ms))} /></td>
            <td><input className={controlStyle + ' w-[80px]'} aria-label={`Moc tonu HDD ${drive}`} type="number"
              min={hddLimits.minToneUs} max={hddLimits.toneUs} step="100" value={toneUs[drive - 1]}
              onChange={(event) => setToneUs((current) => current.map(
                (us, index) => index === drive - 1 ? Number(event.target.value) : us))} /></td>
            <td><select className={controlStyle} aria-label={`Gumka HDD ${drive}`}
              value={isFree(snapshot, drive) ? 'free' : 'rubber'} disabled={settingsLocked}
              onChange={(event) => {
                const free = event.target.value === 'free';
                command.mutate(() => setHddArm(drive, free));
              }}>
              <option value="rubber">Z gumką</option>
              <option value="free">Bez gumki</option>
            </select></td>
            <td><select className={controlStyle} aria-label={`Kierunek HDD ${drive}`}
              value={isReversed(snapshot, drive) ? 'reversed' : 'normal'}
              disabled={settingsLocked}
              onChange={(event) => {
                const reversed = event.target.value === 'reversed';
                command.mutate(() => setHddDirection(drive, reversed));
              }}>
              <option value="normal">Normalny</option>
              <option value="reversed">Odwrócony</option>
            </select></td>
            <td>{describeDrive(snapshot, drive)}</td>
            <td>
              <button className={controlStyle} disabled={!startable || !validPush || isFree(snapshot, drive)}
                onClick={() => command.mutate(() => hitHdd([drive], pushMs))}>Uderz HDD {drive}</button>
              <button className={controlStyle} disabled={!live || busy}
                onClick={() => command.mutate(() => stopHdd(drive))}>Stop HDD {drive}</button>
            </td>
          </tr>
        ))}</tbody>
      </table>
      <p>Siła to czas wypychania ramienia, 1–2000 ms: dłużej = dalej i głośniej. Działa dla uderzeń i rytmu, nie
        dla tonu. Długie wypychanie grzeje cewkę; po nim cewka odpoczywa tyle samo czasu.</p>
      <p>Moc tonu to najdłuższe wypchnięcie w tonie, 400–5000 µs: mniej = mniejsze drgania i ciszej. Zmniejsz ją, jeśli
        ramię bez gumki przy niskich nutach dochodzi do końca talerza.</p>
      <p>Jeśli przy uderzeniu ramię dociska się do parkowania, zamiast odskoczyć, zmień kierunek cewki. Kierunek i gumka
        są zapisywane w ESP32 i niedostępne, gdy cokolwiek gra.</p>
      <button className={controlStyle} disabled={!live || busy} onClick={() => command.mutate(() => stopHdd())}>
        Stop wszystkie HDD
      </button>

      <h3 className="text-[18px]">Ton</h3>
      <p>1–500 Hz · 1–60000 ms · jedna częstotliwość dla zaznaczonych, startują razem.</p>
      <label>Hz <input className={controlStyle + ' w-[100px]'} aria-label="Hz HDD" type="number" min="1" max={hddLimits.hz}
        step="0.001" value={frequency} onChange={(event) => setFrequency(Number(event.target.value))} /></label>{' '}
      <label>Czas [ms] <input className={controlStyle + ' w-[110px]'} aria-label="Czas HDD" type="number" min="1"
        max={hddLimits.toneMs} value={duration} onChange={(event) => setDuration(Number(event.target.value))} /></label>
      <div>
        <button className={controlStyle} disabled={!startable || !validTone}
          onClick={() => command.mutate(() => playHdd({ drives: selected, frequencyHz: frequency, durationMs: duration, toneUs }))}>
          Uruchom zaznaczone HDD
        </button>
      </div>

      <h3 className="text-[18px]">Rytm</h3>
      <p>Takt ma 16 kroków (szesnastki). Rytm odmierza ESP32, nie przeglądarka.</p>
      <p>Gotowy rytm:{' '}{beatPresets.map((preset) => (
        <button key={preset.name} className={controlStyle} onClick={() => {
          setPattern(presetPattern(preset.rows));
          setBpm(preset.bpm);
        }}>{preset.name}</button>
      ))}</p>
      <p>Gotowe rytmy używają HDD 1–4: 1 niski puls, 2 akcent na 2 i 4, 3 szybki puls, 4 dodatki. Ustawiają też BPM.</p>
      <div className="overflow-x-auto"><table>
        <thead><tr><th></th>{Array.from({ length: stepsPerBar }, (_, step) => <th key={step}>{step + 1}</th>)}</tr></thead>
        <tbody>{hddDrives.map((drive) => (
          <tr key={drive}>
            <th className="pr-[8px] whitespace-nowrap">HDD {drive}</th>
            {Array.from({ length: stepsPerBar }, (_, step) => (
              <td key={step} className={step % 4 === 0 ? 'pl-[10px]' : 'pl-[4px]'}><input type="checkbox"
                aria-label={`HDD ${drive} krok ${step + 1}`} checked={pattern[drive - 1][step] === 'x'}
                onChange={() => setPattern((current) => toggleStep(current, drive, step))} /></td>
            ))}
          </tr>
        ))}</tbody>
      </table></div>
      <label>BPM <input className={controlStyle + ' w-[80px]'} aria-label="BPM HDD" type="number" min="1" max={hddLimits.bpm}
        value={bpm} onChange={(event) => setBpm(Number(event.target.value))} /></label>{' '}
      <label>Takty <input className={controlStyle + ' w-[80px]'} aria-label="Takty HDD" type="number" min="1"
        max={hddLimits.bars}
        value={bars} onChange={(event) => setBars(Number(event.target.value))} /></label>
      <div>
        <button className={controlStyle} disabled={!startable || !validBeat}
          onClick={() => command.mutate(() => startHddBeat({ bpm, bars, pattern, pushMs }))}>Uruchom rytm HDD</button>
        <button className={controlStyle} onClick={() => setPattern(emptyPattern())}>Wyczyść rytm</button>
      </div>
      {freeInBeat.length > 0 && <p>HDD {freeInBeat.join(', ')} nie ma gumki, więc nie gra w rytmie. Usuń jego kroki.</p>}
      {skipping.length > 0 && <p>Przy {bpm} BPM siła jest dłuższa niż przerwa, więc część uderzeń wypadnie:
        HDD {skipping.join(', ')}.</p>}
      {beat && <p>{beat}</p>}
      {live && service && <p>Tryb serwisowy jest włączony: HDD nie wystartują, dopóki go nie wyłączysz.</p>}
      {command.error && <p role="alert">{command.error.message}</p>}
    </section>
  );
}
