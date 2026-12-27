import { controlStyle } from '../../shared/ui/styles';
import { usePlayerStore } from '../player/player.store';
import { formatTime, isSongHolding, playerStateLabels } from '../player/player.types';
import type { useDeviceControls } from './useDeviceControls';
import { useStopAll } from './useStopAll';
import { views, type ViewId } from './useView';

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
    <header className="sticky top-0 z-20 bg-black [border-bottom:2px_solid_#fff] pt-[8px] pb-[8px]">
      {connected && connection?.service && (
        <p role="alert" className="bg-white text-black font-bold p-[8px] m-0">
          TRYB SERWISOWY WŁĄCZONY: blokady zdjęte, sterowanie ręczne na własną odpowiedzialność.
        </p>
      )}
      <div className="flex flex-wrap items-center gap-x-[18px]">
        <h1 className="text-[24px] m-0">Surrklank</h1>
        <span>ESP32: <b className="mr-[8px]">{statusLabel}</b>
          <button className={controlStyle} disabled={!ready || busy} onClick={() => sendAction(connected ? 'disconnect' : 'connect')}>
            {connected ? 'Rozłącz' : 'Połącz'}
          </button>
        </span>
        <span>ATX: <b className="mr-[8px]">{atx.on === null ? 'nieznany' : atx.on ? 'włączony' : 'wyłączony'}</b>
          <button className={controlStyle} role="switch" aria-label="Zasilanie ATX"
            aria-checked={atx.on === true} aria-describedby={busyReason ? 'device-busy-reason' : undefined}
            disabled={atx.on === null || atxLocked || atx.pending}
            onClick={() => atx.setState(atx.on ? 'off' : 'on')}>
            {atx.on ? 'Wyłącz' : 'Włącz'}
          </button>
        </span>
        <button className={controlStyle + ' font-bold ml-auto'} disabled={!connected || maintenance || stopAll.pending}
          onClick={stopAll.stop}>Stop wszystko</button>
      </div>
      {/* One line in every state, so the page does not move when something starts or ends. */}
      <p className="m-0 min-h-[1.2em]">
        {song && <span>Utwór: {song.uploaded?.name ?? 'bez nazwy'} · {playerStateLabels[song.state]} · {formatTime(song.position_ms / 1000)} / {formatTime(song.length_ms / 1000)}. </span>}
        {busyReason ? <span id="device-busy-reason" role="status">{busyReason}</span> : idleNote}
      </p>
      {connection?.error && <p className="m-0">{connection.error}</p>}
      {atx.error && <p role="alert" className="m-0">{atx.error}</p>}
      {stopAll.error && <p role="alert" className="m-0">{stopAll.error}</p>}
      {atx.on === true && connection?.pwr_ok === false && (
        <p role="alert" className="m-0">Brak zasilania głównego (PWR_OK LOW). Moduły są odłączone, a granie przerwane; uruchom je ponownie po powrocie zasilania.</p>
      )}
      <nav className="mt-[8px]" aria-label="Widoki">{views.map(({ id, label }) => (
        <a key={id} href={`#${id}`} aria-current={id === view ? 'page' : undefined}
          className="inline-block mr-[18px] py-[4px] text-white underline aria-[current=page]:no-underline aria-[current=page]:font-bold">
          {id === view && '» '}{label}
        </a>
      ))}</nav>
    </header>
  );
}
