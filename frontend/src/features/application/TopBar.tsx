import logo from '../../shared/ui/logo.svg';
import { controlStyle, stopStyle } from '../../shared/ui/styles';
import { usePlayerStore } from '../player/player.store';
import { formatTime, isSongHolding, playerStateLabels } from '../player/player.types';
import type { useDeviceControls } from './useDeviceControls';
import { useStopAll } from './useStopAll';
import { views, type ViewId } from './useView';

// A light only repeats the word beside it, so screen readers skip it.
function Led({ light }: { light: 'on' | 'off' | 'fault' }) {
  return <i className="led" data-light={light} aria-hidden="true" />;
}

// Always on screen: connection, power, what plays, Stop and the view links. Failures that matter
// in every view are shown here too, because the section that caused them may be hidden.
export function TopBar({ view, controls }: { view: ViewId; controls: ReturnType<typeof useDeviceControls> }) {
  const { sendAction, atx, connectionState, busy, maintenance, atxLocked, busyReason } = controls;
  const { connection, ready, connected, statusLabel, socketLabel } = connectionState;
  const device = usePlayerStore((state) => state.device);
  const stopAll = useStopAll();
  const song = connected && isSongHolding(device) ? device : null;
  const idleNote = !ready ? socketLabel
    : connected ? 'Nic nie gra.'
      : connection?.discovery === 'unavailable' && !connection.error
        ? 'Bluetooth jest niedostępny. Włącz go w ustawieniach komputera i kliknij „Połącz”.'
      : 'Połącz ESP32, żeby sterować instrumentami. Plik MIDI i podgląd działają bez niego.';

  return (
    <header className="topbar sticky top-0 z-20">
      {connected && connection?.service && (
        <p role="alert" className="font-bold">
          TRYB SERWISOWY WŁĄCZONY: blokady zdjęte, sterowanie ręczne na własną odpowiedzialność.
        </p>
      )}
      <div className="flex flex-wrap items-center gap-x-[18px]">
        <h1 className="m-0 flex items-center gap-[9px]"><img src={logo} alt="" width="34" height="34" />Surrklank</h1>
        <span><Led light={connected ? 'on' : ready && connection?.state === 'error' ? 'fault' : 'off'} />ESP32: <b className="mr-[8px]">{statusLabel}</b>
          <button className={controlStyle} disabled={!ready || busy} onClick={() => sendAction(connected ? 'disconnect' : 'connect')}>
            {connected ? 'Rozłącz' : 'Połącz'}
          </button>
        </span>
        <span><Led light={atx.on !== true ? 'off' : connection?.pwr_ok === false ? 'fault' : 'on'} />ATX: <b className="mr-[8px]">{atx.on === null ? 'nieznany' : atx.on ? 'włączony' : 'wyłączony'}</b>
          <button className={controlStyle} role="switch" aria-label="Zasilanie ATX"
            aria-checked={atx.on === true} aria-describedby={busyReason ? 'device-busy-reason' : undefined}
            disabled={atx.on === null || atxLocked || atx.pending}
            onClick={() => atx.setState(atx.on ? 'off' : 'on')}>
            {atx.on ? 'Wyłącz' : 'Włącz'}
          </button>
        </span>
        <button className={stopStyle + ' stop-all ml-auto'} disabled={!connected || maintenance || stopAll.pending}
          onClick={stopAll.stop}>Stop wszystko</button>
      </div>
      {/* One line in every state, so the page does not move when something starts or ends. */}
      <p className="display mt-[8px] mb-0">
        {song && <span>Utwór: {song.uploaded?.name ?? 'bez nazwy'} · {playerStateLabels[song.state]} · {formatTime(song.position_ms / 1000)} / {formatTime(song.length_ms / 1000)}. </span>}
        {busyReason ? <span id="device-busy-reason" role="status">{busyReason}</span> : idleNote}
      </p>
      {connection?.error && <p role="alert">{connection.error}</p>}
      {atx.error && <p role="alert">{atx.error}</p>}
      {stopAll.error && <p role="alert">{stopAll.error}</p>}
      {atx.on === true && connection?.pwr_ok === false && (
        <p role="alert">Brak zasilania głównego (PWR_OK LOW). Moduły są odłączone, a granie przerwane; uruchom je ponownie po powrocie zasilania.</p>
      )}
      <nav className="tabs" aria-label="Widoki">{views.map(({ id, label }) => (
        <a key={id} href={`#${id}`} aria-current={id === view ? 'page' : undefined}>{label}</a>
      ))}</nav>
    </header>
  );
}
