import { useState } from 'react';
import { useMutation } from '@tanstack/react-query';
import { compactStyle, controlStyle, primaryStyle, sectionStyle, stopStyle } from '../../shared/ui/styles';
import { useConnectionStore } from '../connection/connection.store';
import { playLsm, stopLsm } from './lsm.api';
import { useLsmStore } from './lsm.store';
import { describeMotor, lsmMotors } from './lsm.types';

// LSM Laboratory (docs/FIRMWARE.md#lsm-laboratory): optical-drive steppers on actuator
// module 3 M1-M4 (LSM 1-4), started separately from FDD batches.
export function LsmSection({ busy }: { busy: boolean }) {
  const connection = useConnectionStore((state) => state.connection);
  const socketState = useConnectionStore((state) => state.socketState);
  const snapshot = useLsmStore((state) => state.snapshot);
  const [selected, setSelected] = useState<number[]>([]);
  const [frequency, setFrequency] = useState(220);
  const [duration, setDuration] = useState(2000);
  const command = useMutation({ mutationFn: async (run: () => Promise<void>) => run(), retry: false });
  const live = socketState === 'ready' && connection?.connected === true && snapshot !== null;
  const settingsValid = frequency >= 1 && frequency <= 300 && Number.isInteger(duration) &&
    duration >= 1 && duration <= 60000;
  const valid = selected.length > 0 && settingsValid;
  const service = connection?.service === true;

  return (
    <section id="lsm" className={sectionStyle + ' lsm'}>
      <h2>LSM</h2>
      <p>Silniki krokowe z napędów optycznych bez karetki i krańcówki, LSM 1–4 = moduł aktuatorów 3, gniazda M1–M4.
        1–300 Hz · 1–60000 ms · wał kręci się w jedną stronę przez cały czas tonu, potem sterownik zasypia.
        Jedna częstotliwość dla zaznaczonych; startują razem, niezależnie od FDD.
        Sposób zasilania cewek ustawiasz w Ustawieniach.</p>
      {!live && <p>Połącz firmware obsługujące LSM.</p>}
      <table className="w-full text-left">
        <thead><tr><th>Wybór</th><th>Stan</th><th></th></tr></thead>
        <tbody>{lsmMotors.map((motor) => (
          <tr key={motor}>
            <td><label><input type="checkbox" checked={selected.includes(motor)}
              onChange={(event) => setSelected((current) => event.target.checked
                ? [...current, motor].sort((a, b) => a - b) : current.filter((value) => value !== motor))} /> LSM {motor}</label></td>
            <td>{describeMotor(snapshot?.lsm[motor - 1])}</td>
            <td>
              {/* One motor alone, so motors can start at different moments with the Hz and time below. */}
              <button className={compactStyle} disabled={!live || busy || service || !settingsValid || command.isPending}
                onClick={() => command.mutate(() => playLsm({ motors: [motor], frequencyHz: frequency, durationMs: duration }))}>
                Start LSM {motor}
              </button>{' '}
              <button className={compactStyle + ' stop'} disabled={!live || busy}
                onClick={() => command.mutate(() => stopLsm(motor))}>Stop LSM {motor}</button>
            </td>
          </tr>
        ))}</tbody>
      </table>
      <label>Hz <input className={controlStyle + ' w-[100px]'} aria-label="Hz LSM" type="number" min="1" max="300"
        step="0.001" value={frequency} onChange={(event) => setFrequency(Number(event.target.value))} /></label>{' '}
      <label>Czas [ms] <input className={controlStyle + ' w-[110px]'} aria-label="Czas LSM" type="number" min="1"
        max="60000" value={duration} onChange={(event) => setDuration(Number(event.target.value))} /></label>
      <div>
        <button className={primaryStyle} disabled={!live || busy || service || !valid || command.isPending}
          onClick={() => command.mutate(() => playLsm({ motors: selected, frequencyHz: frequency, durationMs: duration }))}>
          Uruchom zaznaczone LSM
        </button>
        <button className={stopStyle} disabled={!live || busy} onClick={() => command.mutate(() => stopLsm())}>
          Stop wszystkie LSM
        </button>
      </div>
      {live && service && <p>Tryb serwisowy jest włączony: LSM nie wystartują, dopóki go nie wyłączysz.</p>}
      {command.error && <p role="alert">{command.error.message}</p>}
    </section>
  );
}
