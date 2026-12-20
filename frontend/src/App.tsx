import { useLaboratory } from './features/laboratory/useLaboratory';
import { stateLabels } from './features/laboratory/laboratory.types';
import { useDeviceControls } from './features/application/useDeviceControls';
import { useDrives } from './features/drives/useDrives';
import { selectLines, type SelectLine } from './features/drives/drives.api';
import { describeActuators } from './features/atx/power';
import { ServiceSection } from './features/service/ServiceSection';
import { HddSection } from './features/hdd/HddSection';
import { LsmSection } from './features/lsm/LsmSection';
import { PlayerSection } from './features/player/PlayerSection';
import { AdvancedSettingsSection } from './features/settings/AdvancedSettingsSection';
import { controlStyle, preStyle, sectionStyle } from './shared/ui/styles';
import { firmwareStageLabel, lastFirmwareAt } from './features/firmware/firmwareStage';


export function App() {
  const laboratory = useLaboratory();
  const drives = useDrives();
  const { sendAction, atx, connectionState, firmwareState, busy, busyReason, pingText } = useDeviceControls();
  const { connection, ready, connected, statusLabel, socketLabel } = connectionState;
  const { firmware, ports, selectedPort, setSelectedPort, requestUpload, error, uploadPending } = firmwareState;

  return (
    <>
      {connected && connection?.service && (
        <p role="alert" className="sticky top-0 bg-white text-black font-bold p-[8px] m-0 z-10">
          TRYB SERWISOWY WŁĄCZONY: blokady zdjęte, sterowanie ręczne na własną odpowiedzialność.
        </p>
      )}
      <h1>Surrklank</h1>
      <small className="block min-h-[1.2em]">{socketLabel}</small>

      <section className={sectionStyle}>
        <h2 className="text-[20px] min-h-[1.2em]">{statusLabel}</h2>
        <button className={controlStyle} disabled={!ready || busy} onClick={() => sendAction('connect')}>
          Połącz
        </button>
        <button className={controlStyle} disabled={!ready || busy} onClick={() => sendAction('disconnect')}>
          Rozłącz
        </button>
        <button className={controlStyle} disabled={!ready || busy || !connected} onClick={() => sendAction('ping')}>
          Ping
        </button>
        <p>{pingText}</p>
        {connection?.error && <p>{connection.error}</p>}
        <small>Ostatni odczyt firmware</small>
        <pre className={preStyle}>{connection?.device ? JSON.stringify(connection.device, null, 2) : ''}</pre>
      </section>

      <section className={sectionStyle}>
        <h2 className="text-[20px]">Zasilanie ATX</h2>
        <button className={controlStyle} role="switch" aria-label="Zasilanie ATX"
          aria-checked={atx.on === true} aria-describedby={busyReason ? 'device-busy-reason' : undefined}
          disabled={atx.on === null || busy || atx.pending}
          onClick={() => atx.setState(atx.on ? 'off' : 'on')}>
          {atx.on === null ? 'Stan nieznany' : atx.on ? 'ATX włączony' : 'ATX wyłączony'}
        </button>
        {busyReason && <p id="device-busy-reason" role="status">{busyReason}</p>}
        <small>Stan wyjścia ESP32 sterującego tranzystorem, bez pomiaru napięcia.</small>
        {atx.error && <p role="alert">{atx.error}</p>}
        {atx.on === true && connection?.pwr_ok === false && (
          <p role="alert">Brak zasilania głównego (PWR_OK LOW). Moduły są odłączone, a granie przerwane; uruchom je ponownie po powrocie zasilania.</p>
        )}
        <p>PWR_OK: {connection?.pwr_ok == null ? '?' : connection.pwr_ok ? 'tak' : 'nie'}</p>
        {connected && describeActuators(connection?.actuator_faults ?? null).map((line) => <p key={line}>{line}</p>)}
      </section>

      <section className={sectionStyle}>
        <h2 className="text-[20px]">Laboratorium FDD</h2>
        <p>1–300 Hz · 1–60000 ms · Uruchom najpierw parkuje i sprawdza całą paczkę. Po upływie czasu głowica zostaje w miejscu. Ręczny Stop parkuje na TRACK0.</p>
        {!laboratory.snapshot.supported && <p>Połącz firmware obsługujący Laboratorium.</p>}
        <table className="w-full text-left">
          <thead><tr><th>Wybór</th><th>Hz</th><th>Czas [ms]</th><th>Stan</th><th>Ostatni TRACK0</th><th></th></tr></thead>
          <tbody>{laboratory.devices.map((entry) => {
            const state = laboratory.snapshot.devices.find((device) => device.device === entry.device);
            const available = ready && connected && laboratory.snapshot.available && !firmware.busy && !uploadPending;
            return <tr key={entry.device}>
              <td><label><input type="checkbox" checked={entry.selected} onChange={(event) => laboratory.update(entry.device, { selected: event.target.checked })} /> FDD {entry.device}</label></td>
              <td><input className={controlStyle + ' w-[100px]'} aria-label={`Hz FDD ${entry.device}`} type="number" min="1" max="300" step="0.001" value={entry.frequency_hz} onChange={(event) => laboratory.update(entry.device, { frequency_hz: Number(event.target.value) })} /></td>
              <td><input className={controlStyle + ' w-[110px]'} aria-label={`Czas FDD ${entry.device}`} type="number" min="1" max="60000" value={entry.duration_ms} onChange={(event) => laboratory.update(entry.device, { duration_ms: Number(event.target.value) })} /></td>
              <td>{stateLabels[state?.state ?? 'unknown']}{state?.message && <span> · {state.message}</span>}</td>
              <td>{state?.track0 == null ? '?' : state.track0 ? 'Tak' : 'Nie'}</td>
              <td><button className={controlStyle} disabled={!available || laboratory.stopping} onClick={() => laboratory.stop(entry.device)}>Stop FDD {entry.device}</button></td>
            </tr>;
          })}</tbody>
        </table>
        <button className={controlStyle} disabled={!ready || !connected || !laboratory.snapshot.available || !laboratory.snapshot.supported || connection?.service === true || firmware.busy || uploadPending || laboratory.pending || !laboratory.devices.some((device) => device.selected)} onClick={laboratory.start}>Uruchom zaznaczone FDD</button>
        <button className={controlStyle} disabled={!ready || !connected || !laboratory.snapshot.available || firmware.busy || uploadPending || laboratory.stopping} onClick={() => laboratory.stop(undefined)}>Stop wszystkie FDD</button>
        {connected && connection?.service && <p>Tryb serwisowy jest włączony: Laboratorium nie wystartuje, dopóki go nie wyłączysz.</p>}
        {laboratory.error && <p role="alert">{laboratory.error}</p>}
        <p>Licznik STEP i pozycja szacowana nie potwierdzają rzeczywistej liczby kroków głowicy.</p>
        <details><summary>Dane Laboratorium</summary><pre className={preStyle}>{JSON.stringify(laboratory.snapshot, null, 2)}</pre></details>
      </section>

      {/* FDD playing does not block LSM or HDD: they use separate output branches. */}
      <LsmSection busy={firmware.busy || uploadPending} />
      <HddSection busy={firmware.busy || uploadPending} />

      <PlayerSection busy={firmware.busy || uploadPending} />

      <section className={sectionStyle}>
        <h2 className="text-[20px]">Linie SELECT napędów</h2>
        <p>DS1 dla typowych napędów PC, DS0 dla napędów Amigi. Zmiana jest zapisywana w ESP32 i niedostępna, gdy cokolwiek gra.</p>
        {drives.lines === null ? <p>Połącz firmware obsługujący linie SELECT.</p> : drives.lines.map((line, index) => (
          <label key={index} className="inline-block mr-[12px]">FDD {index + 1}{' '}
            <select className={controlStyle} aria-label={`SELECT FDD ${index + 1}`} value={line}
              disabled={busy || drives.pending}
              onChange={(event) => drives.setLine({ device: index + 1, line: event.target.value as SelectLine })}>
              {selectLines.map((option) => <option key={option} value={option}>{option}</option>)}
            </select>
          </label>
        ))}
        {drives.error && <p role="alert">{drives.error}</p>}
      </section>

      <AdvancedSettingsSection busy={busy} />

      <ServiceSection busy={busy} fddCount={laboratory.devices.length} />

      <section className={sectionStyle}>
        <h2 className="text-[20px] min-h-[1.2em]">Firmware</h2>
        <select className={controlStyle} aria-label="Port USB" value={selectedPort} onChange={(event) => setSelectedPort(event.target.value)}>
          {ports.map((port) => <option key={port.port} value={port.port}>{port.port}</option>)}
        </select>
        <button className={controlStyle} disabled={!ready || busy} onClick={() => requestUpload('usb')}>
          Kompiluj i wgraj przez USB
        </button>
        <button className={controlStyle} disabled={!ready || busy} onClick={() => requestUpload('ota')}>
          Kompiluj i wgraj przez BLE OTA
        </button>
        <p>{firmwareStageLabel(firmware.stage)}{lastFirmwareAt(firmware) && <span> · {lastFirmwareAt(firmware)}</span>}</p>
        {(error || firmware.error) && <p role="alert">{error || firmware.error}</p>}
        <progress className="w-full accent-white" max="100" value={firmware.progress ?? 0} />
        <pre className={preStyle}>{firmware.result ? JSON.stringify(firmware.result, null, 2) : ''}</pre>
      </section>
    </>
  );
}
