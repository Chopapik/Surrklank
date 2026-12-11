import { useState } from 'react';
import { controlStyle, sectionStyle } from '../../shared/ui/styles';
import { useBusTest } from '../diagnostics/useBusTest';
import { bit, bridgeLabels, bridgeState, bridgeStates, fddLines, ledTestLabels, ledTestModes, lineAsserted, type BridgeState } from './service.types';

const switchLines = fddLines.filter((line) => line !== 'DIR');
// The chosen LED test reads as a pushed-in button, in the Web 1.0 style.
const pressedStyle = `${controlStyle} aria-pressed:[border-style:inset] aria-pressed:font-bold`;
import { useServiceMode } from './useServiceMode';

// Manual bring-up controls (docs/FIRMWARE.md#service-mode). Controls appear only
// while firmware reports the mode on; ESP32 snapshots own every displayed state.
export function ServiceSection({ busy, fddCount }: { busy: boolean; fddCount: number }) {
  const service = useServiceMode();
  const busTest = useBusTest();
  // 20 steps at 20 Hz last a second and are clearly audible in both directions.
  const [count, setCount] = useState(20);
  const [rate, setRate] = useState(20);
  const snapshot = service.snapshot;
  const drives = Array.from({ length: fddCount }, (_, index) => index + 1);
  // Firmware reports one bridge pair per actuator slot of the chain, reserved ones included.
  const slots = Array.from({ length: snapshot ? snapshot.bridges.length / 2 : 0 }, (_, index) => index + 1);
  const stepValid = Number.isInteger(count) && count >= 1 && count <= 200 && Number.isInteger(rate) && rate >= 1 && rate <= 300;

  return (
    <section className={sectionStyle}>
      <h2 className="text-[20px]">Tryb serwisowy</h2>
      <p>Ręczne sterowanie liniami stacji i cewkami do uruchamiania płytek, bez sprawdzania TRACK0, na własną odpowiedzialność.
        Kończy się po wyłączeniu ATX lub utracie PWR_OK, rozłączeniu BLE i restarcie ESP32. Wyklucza Laboratorium.</p>
      <button className={controlStyle} role="switch" aria-label="Tryb serwisowy" aria-checked={service.active === true}
        disabled={service.active === null || busy || service.modePending}
        onClick={() => service.setActive(!service.active)}>
        {service.active === null ? 'Niedostępny' : service.active ? 'Tryb serwisowy włączony' : 'Tryb serwisowy wyłączony'}
      </button>
      {service.active === null && <p>Wymaga połączenia z firmware obsługującym tryb serwisowy.</p>}
      {service.error && <p role="alert">{service.error}</p>}

      {service.active && (
        <>
          <button className={controlStyle} onClick={service.stop}>Zwolnij wszystkie wyjścia</button>

          <h3 className="text-[18px] mt-[16px]">Stacje FDD</h3>
          <p>Zaznaczona linia jest aktywna (stan niski). Stacja reaguje tylko na swój wiersz: DS1 zapala jej diodę.
            Do tyłu jedzie w stronę ścieżki 0. Wejścia odświeżają się co 0,5 s.</p>
          <label>Kroki <input className={controlStyle + ' w-[90px]'} aria-label="Liczba kroków" type="number" min="1" max="200"
            value={count} onChange={(event) => setCount(Number(event.target.value))} /></label>
          <label>Hz <input className={controlStyle + ' w-[90px]'} aria-label="Częstotliwość kroków" type="number" min="1" max="300"
            value={rate} onChange={(event) => setRate(Number(event.target.value))} /></label>
          <table className="w-full text-left">
            <thead><tr><th>FDD</th>{switchLines.map((line) => <th key={line}>{line}</th>)}<th>Ruch głowicy</th><th>TRACK0</th><th>WP</th></tr></thead>
            <tbody>{drives.map((device) => (
              <tr key={device}>
                <td>{device}</td>
                {switchLines.map((line) => (
                  <td key={line}><input type="checkbox" aria-label={`${line} FDD ${device}`}
                    checked={snapshot ? lineAsserted(snapshot, device, line) : false}
                    disabled={!snapshot}
                    onChange={(event) => service.setLine(device, line, event.target.checked)} /></td>
                ))}
                <td><button className={controlStyle} disabled={!stepValid} aria-label={`Do tyłu FDD ${device}`}
                  onClick={() => service.move(device, false, count, rate)}>◀ Do tyłu</button>
                  <button className={controlStyle} disabled={!stepValid} aria-label={`Do przodu FDD ${device}`}
                  onClick={() => service.move(device, true, count, rate)}>Do przodu ▶</button>
                  {snapshot && (snapshot.steps[device - 1] ?? 0) > 0 && <span> zostało {snapshot.steps[device - 1]}</span>}</td>
                <td>{snapshot ? (bit(snapshot.track0, device - 1) ? 'aktywny' : '—') : '?'}</td>
                <td>{snapshot ? (bit(snapshot.write_protect, device - 1) ? 'aktywny' : '—') : '?'}</td>
              </tr>
            ))}</tbody>
          </table>

          <h3 className="text-[18px] mt-[16px]">Aktuatory (DRV8833)</h3>
          <p>Przód i Tył wracają na Luz po 2 s. Błąd ULT usypia slot. Test diod blokuje sloty.</p>
          <table className="w-full text-left">
            <thead><tr><th>Slot</th><th>EEP</th><th>Mostek A</th><th>Mostek B</th><th>ULT</th></tr></thead>
            <tbody>{slots.map((slot) => snapshot && !bit(snapshot.installed, slot - 1) ? (
              <tr key={slot}>
                <td>Moduł {Math.ceil(slot / 4)} M{(slot - 1) % 4 + 1}</td>
                <td colSpan={4}>zarezerwowany (brak DRV8833)</td>
              </tr>
            ) : (
              <tr key={slot}>
                <td>Moduł {Math.ceil(slot / 4)} M{(slot - 1) % 4 + 1}</td>
                <td><input type="checkbox" aria-label={`EEP slot ${slot}`} disabled={!snapshot}
                  checked={snapshot ? bit(snapshot.eep, slot - 1) : false}
                  onChange={(event) => service.setEep(slot, event.target.checked)} /></td>
                {(['A', 'B'] as const).map((side) => (
                  <td key={side}>
                    <select className={controlStyle} aria-label={`Mostek ${side} slot ${slot}`}
                      disabled={!snapshot || !bit(snapshot.eep, slot - 1)}
                      value={snapshot ? bridgeState(snapshot, slot, side) : 'COAST'}
                      onChange={(event) => service.setBridge(slot, side, event.target.value as BridgeState)}>
                      {bridgeStates.map((state) => <option key={state} value={state}>{bridgeLabels[state]}</option>)}
                    </select>
                  </td>
                ))}
                <td>{snapshot ? (snapshot.faults < 0 ? '?' : bit(snapshot.faults, slot - 1) ? 'błąd' : 'ok') : '?'}</td>
              </tr>
            ))}</tbody>
          </table>

          <h3 className="text-[18px] mt-[16px]">Test magistrali</h3>
          <p>BUS TEST przesuwa wzór przez rejestry modułów: diody D1–D3 migają na zmianę. Wyjście z trybu kończy test.</p>
          <button className={controlStyle} role="switch" aria-label="Test magistrali" aria-checked={busTest.active === true}
            disabled={busTest.active === null || busTest.pending}
            onClick={() => busTest.set(!busTest.active)}>
            {busTest.active ? 'Test włączony' : 'Test wyłączony'}
          </button>
          {busTest.error && <p role="alert">{busTest.error}</p>}

          <h3 className="text-[18px] mt-[16px]">Test diod</h3>
          <p>Płytki LED za ostatnim modułem aktuatorów. Po kolei: HDD1–HDD8, potem LSM1–LSM4, co 0,25 s.
            Wszystkie: każda dioda świeci. Miganie: wszystkie naraz, 1 s świecą, 1 s nie.
            Wszystkie sloty są wtedy uśpione. Nie działa razem z testem magistrali.</p>
          <div role="group" aria-label="Test diod" className="flex flex-wrap gap-[8px]">
            <button className={pressedStyle} aria-pressed={!snapshot?.led_test} disabled={!snapshot}
              onClick={() => service.setLedTest(false)}>Wyłączony</button>
            {ledTestModes.map((mode, index) => (
              <button key={mode} className={pressedStyle} aria-pressed={snapshot?.led_test === true && snapshot.led_mode === index + 1}
                disabled={!snapshot} onClick={() => service.setLedTest(true, mode)}>{ledTestLabels[mode]}</button>
            ))}
          </div>
        </>
      )}
    </section>
  );
}
