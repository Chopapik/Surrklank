// @vitest-environment jsdom
import { act, cleanup, configure, fireEvent, render, screen, waitFor, within } from '@testing-library/react';
import { QueryClient, QueryClientProvider } from '@tanstack/react-query';
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest';
import { App } from './App';
import { useConnectionStore } from './features/connection/connection.store';
import type { ConnectionSnapshot } from './features/connection/connection.types';
import type { FirmwareSnapshot } from './features/firmware/firmware.types';
import type { PlayerDevice } from './features/player/player.types';
import { usePlayerStore } from './features/player/player.store';
import { useLaboratoryStore } from './features/laboratory/laboratory.store';
import type { LaboratoryMessage } from './features/laboratory/laboratory.types';
import type { ServiceSnapshot } from './features/service/service.types';
import { useServiceStore } from './features/service/service.store';
import type { HddSnapshot } from './features/hdd/hdd.types';
import type { LsmSnapshot } from './features/lsm/lsm.types';

// Every view stays mounted and only one is visible; most tests check behavior, not the view.
configure({ defaultHidden: true });

class FakeWebSocket {
  static OPEN = 1;
  static instances: FakeWebSocket[] = [];
  readyState = FakeWebSocket.OPEN;
  onmessage: ((event: MessageEvent<string>) => void) | null = null;
  onclose: (() => void) | null = null;
  send = vi.fn();

  constructor(public url: string) {
    FakeWebSocket.instances.push(this);
  }

  receive(connection: ConnectionSnapshot, firmware: FirmwareSnapshot = idleFirmware, service: ServiceSnapshot | null = null,
    lsm: LsmSnapshot | null = null, hdd: HddSnapshot | null = null, player: PlayerDevice | null = null) {
    this.onmessage?.(new MessageEvent('message', {
      data: JSON.stringify({ type: 'state', connection, firmware, service, lsm, hdd, player }),
    }));
  }

  laboratory(message: LaboratoryMessage) {
    this.onmessage?.(new MessageEvent('message', { data: JSON.stringify(message) }));
  }

  close() {
    this.readyState = 3;
    this.onclose?.();
  }
}

const connected: ConnectionSnapshot = {
  state: 'connected', connected: true, error: null, session: 1,
  last_ping: null, device: null, events: [], mtu: 498, discovery: 'connected',
  atx_on: null, subscribed: false, operation: null,
  pwr_ok: null, actuator_faults: null, select_lines: null, bus_test: null, service: null,
};
const idleFirmware: FirmwareSnapshot = {
  stage: 'idle', progress: null, error: null, result: null, busy: false, events: [],
};
function laboratorySnapshot(state: 'parked' | 'playing' = 'parked', count = 8): LaboratoryMessage {
  return { type: 'laboratory', available: true, supported: true, devices: Array.from({ length: count }, (_, index) => ({
    device_type: 'fdd', device: index + 1, sequence: 1, batch: 1, state,
    frequency_hz: 220, duration_ms: 3000, elapsed_ms: 0, track0: state === 'parked',
    left_track0: false, toward_zero: true, steps_issued: 0, return_steps: 0,
    position_estimate: state === 'parked' ? 0 : 20, error_code: 0, message: null,
  })) };
}

function renderApp() {
  const client = new QueryClient({
    defaultOptions: { queries: { retry: false }, mutations: { retry: false } },
  });
  const view = render(<QueryClientProvider client={client}><App /></QueryClientProvider>);
  const socket = FakeWebSocket.instances.at(-1);
  if (!socket) throw new Error('WebSocket was not opened');
  return { ...view, socket };
}

async function establishConnection(socket: FakeWebSocket) {
  act(() => socket.receive(connected));
  await waitFor(() => expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(false));
}

// A connected page with a one-track song loaded; mappingFile is its saved manual mapping, if any.
async function loadDemoSong(mappingFile: string | null) {
  const song = {
    name: 'demo', revision: 1, length_s: 75, arranger: { variant: 'A', version: 3 },
    tracks: [{ index: 0, name: 'Bass', channel: 1, program: 33, drums: false, note_count: 40, lowest_key: 28,
      highest_key: 52, devices: [['FDD 1']], voice: 'tone', rule: mappingFile ? 'manual' : 'busiest' }],
    summary: { source_notes: 40, as_written: 40, shifted: 0, shortened: 0, omitted: {} },
    ranges_hz: { FDD: '50-200' }, mapping_file: mappingFile,
  };
  const fetchMock = vi.mocked(fetch);
  fetchMock.mockImplementation(async (url) => new Response(
    JSON.stringify(String(url).startsWith('/api/player/') ? song : []), { status: 200 }));
  const { socket } = renderApp();
  await establishConnection(socket);
  fireEvent.change(screen.getByLabelText('Plik MIDI'), { target: { files: [new File([new Uint8Array([0x4d])], 'demo.mid')] } });
  await waitFor(() => expect(screen.getByText(/demo · 1:15/)).toBeTruthy());
  const mappingCalls = () => fetchMock.mock.calls.filter(([url]) => url === '/api/player/mapping').map(([, init]) => init?.body);
  return { socket, mappingCalls };
}

const noSong = () => new Response(JSON.stringify({ message: 'Najpierw wczytaj plik MIDI.' }), { status: 404 });

// Answers the port list and the upload; returns the firmware requests only, because the page also asks for the held song.
function mockFirmware(ports: unknown[], upload: Response) {
  const fetchMock = vi.mocked(fetch);
  fetchMock.mockImplementation(async (url) => (url === '/api/player/song' ? noSong()
    : url === '/api/firmware/usb' ? upload : new Response(JSON.stringify(ports), { status: 200 })));
  return () => fetchMock.mock.calls.filter(([url]) => String(url).startsWith('/api/firmware/'));
}

describe('Surrklank interface', () => {
  beforeEach(() => {
    FakeWebSocket.instances = [];
    localStorage.clear();
    window.location.hash = '';
    useConnectionStore.setState({ connection: null, socketState: 'waiting', statusReady: false, lastKnownState: null });
    useServiceStore.setState({ snapshot: null });
    usePlayerStore.setState({ device: null });
    useLaboratoryStore.setState({ snapshot: { type: 'laboratory', available: false, supported: false, devices: [] } });
    vi.stubGlobal('WebSocket', FakeWebSocket);
    vi.stubGlobal('fetch', vi.fn(async (url: string) => (url === '/api/player/song' ? noSong() : new Response(JSON.stringify([]), { status: 200 }))));
  });

  afterEach(() => {
    cleanup();
    vi.unstubAllGlobals();
    vi.restoreAllMocks();
  });

  it('keeps browser readiness independent of ESP32 readiness', async () => {
    const { socket } = renderApp();
    act(() => socket.receive({ ...connected, state: 'connecting', connected: false }));
    expect(screen.queryByText('Łączenie z aplikacją…')).toBeNull();
    expect((screen.getByRole('button', { name: 'Kompiluj i wgraj przez USB' }) as HTMLButtonElement).disabled).toBe(false);
    expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(true);
  });

  it('ignores invalid WebSocket state without losing the last valid snapshot', async () => {
    const { socket } = renderApp();
    act(() => socket.onmessage?.(new MessageEvent('message', {
      data: JSON.stringify({ type: 'state', connection: {}, firmware: {} }),
    })));
    expect(useConnectionStore.getState().socketState).toBe('waiting');
    await establishConnection(socket);
    act(() => socket.onmessage?.(new MessageEvent('message', {
      data: JSON.stringify({ type: 'state', connection: { ...connected, connected: 'false' }, firmware: idleFirmware }),
    })));
    expect(useConnectionStore.getState().connection?.connected).toBe(true);
    expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(false);
  });

  it('updates ATX only from ESP32 snapshots and sends explicit state', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    const toggle = screen.getByRole('switch', { name: 'Zasilanie ATX' }) as HTMLButtonElement;
    expect(toggle.disabled).toBe(true);
    act(() => socket.receive({ ...connected, atx_on: false }));
    fireEvent.click(toggle);
    await waitFor(() => expect(fetch).toHaveBeenCalledWith('/api/atx', expect.objectContaining({
      method: 'PUT', body: JSON.stringify({ state: 'on' }),
    })));
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    act(() => socket.receive({ ...connected, atx_on: true }));
    expect(toggle.getAttribute('aria-checked')).toBe('true');
    act(() => socket.receive({ ...connected, atx_on: false }));
    expect(toggle.getAttribute('aria-checked')).toBe('false');
    act(() => socket.receive({ ...connected, atx_on: true }, { ...idleFirmware, busy: true }));
    expect(toggle.disabled).toBe(true);
    act(() => socket.receive({ ...connected, connected: false, state: 'disconnected', atx_on: null }));
    expect(toggle.disabled).toBe(true);
    expect(FakeWebSocket.instances).toHaveLength(1);
  });

  it('sends a batch without inventing playing state and keeps STOP available during preparation', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.laboratory(laboratorySnapshot()));
    let finish!: (response: Response) => void;
    vi.mocked(fetch).mockImplementationOnce(() => new Promise((resolve) => { finish = resolve; }));
    fireEvent.click(screen.getByRole('checkbox', { name: 'FDD 2' }));
    fireEvent.change(screen.getByRole('spinbutton', { name: 'Hz FDD 2' }), { target: { value: '110' } });
    fireEvent.click(screen.getByRole('button', { name: 'Uruchom zaznaczone FDD' }));
    await waitFor(() => expect(fetch).toHaveBeenCalledWith('/api/laboratory/play', expect.objectContaining({
      method: 'POST', body: JSON.stringify({ devices: [
        { device_type: 'fdd', device: 1, frequency_hz: 220, duration_ms: 3000 },
        { device_type: 'fdd', device: 2, frequency_hz: 110, duration_ms: 3000 },
      ] }),
    })));
    expect(useLaboratoryStore.getState().snapshot.devices[0].state).toBe('parked');
    expect((screen.getByRole('button', { name: 'Stop wszystkie FDD' }) as HTMLButtonElement).disabled).toBe(false);
    fireEvent.click(screen.getByRole('button', { name: 'Stop wszystkie FDD' }));
    await waitFor(() => expect(fetch).toHaveBeenCalledWith('/api/laboratory/stop/all', expect.objectContaining({ method: 'POST' })));
    finish(new Response(JSON.stringify({ batch: 1 }), { status: 202 }));
  });

  it('uses device state to block maintenance and sends individual STOP without stopping other devices locally', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.laboratory(laboratorySnapshot('playing')));
    expect((screen.getByRole('switch', { name: 'Zasilanie ATX' }) as HTMLButtonElement).disabled).toBe(true);
    expect((screen.getByRole('button', { name: 'Kompiluj i wgraj przez USB' }) as HTMLButtonElement).disabled).toBe(true);
    fireEvent.click(screen.getByRole('button', { name: 'Stop FDD 1' }));
    await waitFor(() => expect(fetch).toHaveBeenCalledWith('/api/laboratory/stop', expect.objectContaining({
      body: JSON.stringify({ device_type: 'fdd', device: 1 }),
    })));
    expect(useLaboratoryStore.getState().snapshot.devices[1].state).toBe('playing');
    act(() => socket.close());
    expect(useLaboratoryStore.getState().snapshot.devices[0]).toMatchObject({ state: 'unknown', track0: null, position_estimate: null });
    expect((screen.getByRole('button', { name: 'Stop wszystkie FDD' }) as HTMLButtonElement).disabled).toBe(true);
  });

  it('locks ATX with a reason while a song, LSM or HDD holds the instruments', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    const on = { ...connected, atx_on: true };
    const toggle = screen.getByRole('switch', { name: 'Zasilanie ATX' }) as HTMLButtonElement;
    const player = (state: PlayerDevice['state']): PlayerDevice => ({ state, position_ms: 0, length_ms: 75000, count: 40,
      started: 0, refused: 0, fault: null, fault_device: null, fault_error: null, uploaded: null });
    const motor = { state: 'playing', error: '', frequency_hz: 220, duration_ms: 2000, elapsed_ms: 100, steps: 0 };
    const hdd = { state: ['hit'], push_ms: [10], reversed: 0, beat: { active: false, bpm: 120, bars: 4, step: 0 } };
    for (const state of ['preparing', 'playing', 'paused'] as const) {
      act(() => socket.receive(on, idleFirmware, null, null, null, player(state)));
      expect(toggle.disabled).toBe(true);
      expect(screen.getByRole('status').textContent).toMatch(/po zatrzymaniu utworu/);
    }
    act(() => socket.receive(on, idleFirmware, null, { lsm: [motor], drive: null }, null, player('loaded')));
    expect(toggle.disabled).toBe(true);
    expect(screen.getByRole('status').textContent).toMatch(/LSM lub HDD gra/);
    act(() => socket.receive(on, idleFirmware, null, null, hdd));
    expect(toggle.disabled).toBe(true);
    act(() => socket.receive(on, idleFirmware, null, null, null, player('done')));
    expect(toggle.disabled).toBe(false);
    expect(screen.queryByRole('status')).toBeNull();
  });

  it('shows a Laboratory message error and does not retry the start', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.laboratory(laboratorySnapshot()));
    vi.mocked(fetch).mockResolvedValueOnce(new Response(JSON.stringify({ message: 'FDD 2: TRACK0 not confirmed' }), { status: 409 }));
    fireEvent.click(screen.getByRole('button', { name: 'Uruchom zaznaczone FDD' }));
    await screen.findByRole('alert');
    expect(screen.getByRole('alert').textContent).toBe('FDD 2: TRACK0 not confirmed');
    await new Promise((resolve) => setTimeout(resolve, 1100));
    expect(vi.mocked(fetch).mock.calls.filter(([url]) => url === '/api/laboratory/play')).toHaveLength(1);
  });

  it('keeps the last confirmed status during startup and sends ping only when clicked', async () => {
    useConnectionStore.setState({ lastKnownState: 'connected' });
    const { socket } = renderApp();
    expect(screen.getByRole('heading', { name: 'Surrklank' })).toBeTruthy();
    expect(screen.getByText('Połączony')).toBeTruthy();
    expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(true);

    act(() => socket.receive({ ...connected, state: 'scanning', connected: false, discovery: 'searching' }));
    expect(screen.getByText('Połączony')).toBeTruthy();
    await establishConnection(socket);
    expect(socket.send).not.toHaveBeenCalled();
    fireEvent.click(screen.getByRole('button', { name: 'Ping' }));
    expect(socket.send).toHaveBeenCalledExactlyOnceWith(JSON.stringify({ action: 'ping' }));
  });

  it('shows firmware progress from WebSocket and disables conflicting actions', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.receive(connected, { ...idleFirmware, stage: 'usb_upload', busy: true, progress: 50 }));
    expect(screen.getByText('Wgrywanie przez USB…')).toBeTruthy();
    expect(screen.getByRole('status').textContent).toContain('Trwa aktualizacja firmware');
    expect((screen.getByRole('progressbar') as HTMLProgressElement).value).toBe(50);
    expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(true);
    expect(screen.queryByRole('button', { name: 'Anuluj' })).toBeNull();
    expect(socket.send).not.toHaveBeenCalled();
  });

  it('enters service mode only after confirming the risk', async () => {
    const fetchMock = vi.mocked(fetch);
    const confirm = vi.spyOn(window, 'confirm').mockReturnValueOnce(false).mockReturnValueOnce(true);
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.receive({ ...connected, service: false }));
    const toggle = screen.getByRole('switch', { name: 'Tryb serwisowy' });
    fireEvent.click(toggle);
    expect(fetchMock.mock.calls.some(([url]) => url === '/api/service')).toBe(false);
    fireEvent.click(toggle);
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) =>
      url === '/api/service' && init?.method === 'PUT' && init.body === JSON.stringify({ enabled: true }))).toBe(true));
    expect(confirm).toHaveBeenCalledTimes(2);
    confirm.mockRestore();
  });

  it('shows service controls from ESP32 snapshots and blocks Laboratory while on', async () => {
    const fetchMock = vi.mocked(fetch);
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.laboratory(laboratorySnapshot()));
    const service: ServiceSnapshot = {
      service: true, bus: true, asserted: [0, 2, 0, 0, 0, 0, 0, 0], steps: [0, 0, 0, 0, 0, 0, 0, 0],
      track0: 0b10, write_protect: 0, eep: 1, bridges: 'fc'.padEnd(24, 'c'), faults: 0, bus_test: false, led_test: false, led_mode: 0,
      installed: 0xf33,
    };
    act(() => socket.receive({ ...connected, service: true }, idleFirmware, service));
    expect(screen.getAllByRole('alert').some((element) => element.textContent?.includes('TRYB SERWISOWY'))).toBe(true);
    expect((screen.getByRole('button', { name: 'Uruchom zaznaczone FDD' }) as HTMLButtonElement).disabled).toBe(true);
    expect((screen.getByRole('checkbox', { name: 'DS1 FDD 2' }) as HTMLInputElement).checked).toBe(true);
    expect((screen.getByRole('combobox', { name: 'Mostek A slot 1' }) as HTMLSelectElement).value).toBe('FWD');
    expect((screen.getByRole('combobox', { name: 'Mostek A slot 2' }) as HTMLSelectElement).disabled).toBe(true); // asleep
    expect(screen.queryByRole('combobox', { name: 'Mostek A slot 3' })).toBeNull(); // reserved: no DRV8833
    expect(screen.getAllByText('zarezerwowany (brak DRV8833)')).toHaveLength(4);
    expect(screen.getByRole('combobox', { name: 'Mostek A slot 12' })).toBeTruthy(); // module 3 M4
    expect(screen.getByRole('switch', { name: 'Test magistrali' })).toBeTruthy();
    fireEvent.click(screen.getByRole('button', { name: 'Miganie 1 s' }));
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/service/led-test' &&
      init?.body === JSON.stringify({ enabled: true, mode: 'blink' }))).toBe(true));
    expect(screen.getByRole('button', { name: 'Wyłączony' }).getAttribute('aria-pressed')).toBe('true');
    fireEvent.click(screen.getByRole('checkbox', { name: 'MOTOR FDD 1' }));
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/service/fdd' &&
      init?.body === JSON.stringify({ device: 1, line: 'MOTOR', asserted: true }))).toBe(true));
    fireEvent.click(screen.getByRole('button', { name: 'Do przodu FDD 2' }));
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/service/step' &&
      init?.body === JSON.stringify({ device: 2, count: 20, rate_hz: 20 }))).toBe(true));
    const bodies = fetchMock.mock.calls.map(([, init]) => init?.body);
    const dir = bodies.indexOf(JSON.stringify({ device: 2, line: 'DIR', asserted: true }));
    expect(dir).toBeGreaterThanOrEqual(0); // forward sets DIR before the train
    expect(dir).toBeLessThan(bodies.indexOf(JSON.stringify({ device: 2, count: 20, rate_hz: 20 })));
    // ATX OFF ends the mode in firmware: controls disappear with the next snapshot.
    act(() => socket.receive({ ...connected, service: false }, idleFirmware, null));
    expect(screen.queryByRole('checkbox', { name: 'DS1 FDD 2' })).toBeNull();
    expect(screen.queryByRole('switch', { name: 'Test magistrali' })).toBeNull();
    expect((screen.getByRole('button', { name: 'Uruchom zaznaczone FDD' }) as HTMLButtonElement).disabled).toBe(false);
  });

  it('starts selected LSM motors together and shows their ESP32 state', async () => {
    const fetchMock = vi.mocked(fetch);
    const { socket } = renderApp();
    await establishConnection(socket);
    const start = () => screen.getByRole('button', { name: 'Uruchom zaznaczone LSM' }) as HTMLButtonElement;
    expect(start().disabled).toBe(true); // firmware without LSM INFO
    const idle = { state: 'idle', error: 'none', frequency_hz: 0, duration_ms: 0, elapsed_ms: 0, steps: 0 };
    const lsm: LsmSnapshot = { lsm: [
      { ...idle, state: 'playing', frequency_hz: 220, duration_ms: 2000, elapsed_ms: 500, steps: 110 },
      { ...idle, state: 'error', error: 'fault' }, idle, idle,
    ], drive: 'wave' };
    act(() => socket.receive(connected, idleFirmware, null, lsm));
    expect(screen.getByText('Gra · 220 Hz · 500/2000 ms')).toBeTruthy();
    expect(screen.getByText('Błąd · błąd DRV8833 (ULT) albo moduł nie odpowiada')).toBeTruthy();
    expect(start().disabled).toBe(true); // nothing selected
    fireEvent.click(screen.getByRole('checkbox', { name: 'LSM 3' }));
    fireEvent.click(screen.getByRole('checkbox', { name: 'LSM 1' }));
    fireEvent.change(screen.getByRole('spinbutton', { name: 'Hz LSM' }), { target: { value: '110' } });
    fireEvent.click(start());
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/lsm/play' &&
      init?.body === JSON.stringify({ motors: [1, 3], frequency_hz: 110, duration_ms: 2000 }))).toBe(true));
    // A row's own Start plays that motor alone, whatever is checked.
    fireEvent.click(screen.getByRole('button', { name: 'Start LSM 2' }));
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/lsm/play' &&
      init?.body === JSON.stringify({ motors: [2], frequency_hz: 110, duration_ms: 2000 }))).toBe(true));
    // The coil drive is a stored setting in Ustawienia zaawansowane, locked while a motor plays.
    const coils = () => screen.getByRole('combobox', { name: 'Cewki LSM' }) as HTMLSelectElement;
    expect(coils().value).toBe('wave');
    expect(coils().disabled).toBe(true); // LSM 1 plays
    const stopped: LsmSnapshot = { ...lsm, lsm: lsm.lsm.map((motor) => ({ ...motor, state: 'stopped' })) };
    act(() => socket.receive(connected, idleFirmware, null, stopped));
    fireEvent.change(coils(), { target: { value: 'full' } });
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/lsm/drive' &&
      init?.method === 'PUT' && init?.body === JSON.stringify({ drive: 'full' }))).toBe(true));
    act(() => socket.receive(connected, idleFirmware, null, { ...stopped, drive: 'full' }));
    expect(coils().value).toBe('full');
    expect(screen.getByText(/2 cewki naraz/)).toBeTruthy();
    act(() => socket.receive(connected, idleFirmware, null, lsm));
    fireEvent.click(screen.getByRole('button', { name: 'Stop LSM 1' }));
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/lsm/stop' &&
      init?.body === JSON.stringify({ motor: 1 }))).toBe(true));
    // Service mode owns the actuator outputs.
    act(() => socket.receive({ ...connected, service: true }, idleFirmware, null, lsm));
    expect(start().disabled).toBe(true);
  });

  it('plays HDD hits and beats and shows their ESP32 state', async () => {
    const fetchMock = vi.mocked(fetch);
    const { socket } = renderApp();
    await establishConnection(socket);
    const button = (name: string) => screen.getByRole('button', { name }) as HTMLButtonElement;
    const posted = (path: string, body: unknown) => waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) =>
      url === path && init?.body === JSON.stringify(body))).toBe(true));
    expect(button('Uruchom rytm HDD').disabled).toBe(true); // firmware without HDD INFO
    const hdd: HddSnapshot = {
      state: ['hit', 'stopped', 'beat', 'fault', 'idle', 'idle', 'idle', 'idle'],
      push_ms: Array(8).fill(10), reversed: 2, beat: { active: true, bpm: 120, bars: 4, step: 17 },
    };
    act(() => socket.receive(connected, idleFirmware, null, null, hdd));
    expect(screen.getByText('Uderza')).toBeTruthy();
    expect(screen.getByText('W rytmie')).toBeTruthy();
    expect(screen.queryByRole('button', { name: 'Uruchom zaznaczone HDD' })).toBeNull(); // no HDD tones
    expect(screen.getByText('Rytm gra · 120 BPM · takt 2/4')).toBeTruthy();

    // The coil direction comes from the ESP32 and is locked while a drive is active.
    const direction = (drive: number) => screen.getByRole('combobox', { name: `Kierunek HDD ${drive}` }) as HTMLSelectElement;
    expect(direction(1).value).toBe('normal');
    expect(direction(2).value).toBe('reversed');
    expect(direction(1).disabled).toBe(true);
    act(() => socket.receive(connected, idleFirmware, null, null, { ...hdd, state: Array(8).fill('stopped') }));
    expect(direction(1).disabled).toBe(false);
    fireEvent.change(direction(1), { target: { value: 'reversed' } });
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/hdd/direction' &&
      init?.method === 'PUT' && init.body === JSON.stringify({ drive: 1, reversed: true }))).toBe(true));
    expect(direction(1).value).toBe('normal'); // unchanged until the ESP32 reports it

    const push = [10, 10, 10, 10, 10, 20, 10, 10];
    fireEvent.change(screen.getByRole('spinbutton', { name: 'Siła HDD 6' }), { target: { value: '20' } });
    await waitFor(() => expect(button('Uderz HDD 6').disabled).toBe(false));
    fireEvent.click(button('Uderz HDD 6'));
    await posted('/api/hdd/hit', { drives: [6], push_ms: push });

    fireEvent.click(button('Wyczyść rytm'));
    expect(button('Uruchom rytm HDD').disabled).toBe(true); // no hit
    fireEvent.click(screen.getByRole('checkbox', { name: 'HDD 6 krok 2' }));
    expect(screen.queryByText(/część uderzeń wypadnie/)).toBeNull();
    // Long hits are allowed; hits closer than the coil's rest only show a note.
    const strong = push.map((ms, index) => (index === 5 ? 100 : ms));
    fireEvent.change(screen.getByRole('spinbutton', { name: 'Siła HDD 6' }), { target: { value: '100' } });
    fireEvent.click(screen.getByRole('checkbox', { name: 'HDD 6 krok 3' }));
    expect(screen.getByText(/część uderzeń wypadnie/).textContent).toContain('HDD 6');
    await waitFor(() => expect(button('Uruchom rytm HDD').disabled).toBe(false));
    fireEvent.click(button('Uruchom rytm HDD'));
    const rest = '.'.repeat(16);
    await posted('/api/hdd/beat', { bpm: 120, bars: 4,
      pattern: [rest, rest, rest, rest, rest, '.xx' + '.'.repeat(13), rest, rest], push_ms: strong });
    fireEvent.click(button('Stop wszystkie HDD'));
    await posted('/api/hdd/stop/all', {});
    // A preset replaces the grid and the BPM and only uses HDD 1-4.
    fireEvent.click(button('Rock'));
    expect((screen.getByRole('spinbutton', { name: 'BPM HDD' }) as HTMLInputElement).value).toBe('120');
    expect((screen.getByRole('checkbox', { name: 'HDD 2 krok 5' }) as HTMLInputElement).checked).toBe(true);
    expect((screen.getByRole('checkbox', { name: 'HDD 6 krok 2' }) as HTMLInputElement).checked).toBe(false);
    fireEvent.click(button('Rap (boom bap)'));
    expect((screen.getByRole('spinbutton', { name: 'BPM HDD' }) as HTMLInputElement).value).toBe('90');
    act(() => socket.receive({ ...connected, service: true }, idleFirmware, null, null, hdd));
    expect(button('Uderz HDD 6').disabled).toBe(true);
  });

  it('shows the arranged MIDI tracks and sends a manual mapping', async () => {
    const song = {
      name: 'demo', revision: 1, length_s: 75, arranger: { variant: 'A', version: 1 },
      tracks: [
        { index: 0, name: 'Bass', channel: 1, program: 33, drums: false, note_count: 40, lowest_key: 28,
          highest_key: 52, parts: 2, devices: [['FDD 1']], voice: 'tone', rule: 'busiest' },
        { index: 1, name: 'Drums', channel: 10, program: null, drums: true, note_count: 90, lowest_key: 36,
          highest_key: 46, parts: 3, devices: [['HDD 1'], ['HDD 2'], ['HDD 3']], voice: 'hit', rule: 'drums' },
      ],
      summary: { source_notes: 130, as_written: 100, shifted: 20, shortened: 3, omitted: { drum_sound_unmapped: 10 } },
      ranges_hz: { FDD: '50-200', LSM: '50-300' },
    };
    const fetchMock = vi.mocked(fetch);
    fetchMock.mockImplementation(async (url, init) => {
      if (url === '/api/player/song') return new Response(JSON.stringify(song), { status: 200 });
      if (url === '/api/player/mapping') {
        const body = JSON.parse(String(init?.body)) as { overrides: { track: number; devices: string[][] }[] };
        const devices = body.overrides[0]?.devices ?? [['FDD 1']];
        return new Response(JSON.stringify({ ...song, tracks: [{ ...song.tracks[0], devices, rule: 'manual' }, song.tracks[1]] }),
          { status: 200 });
      }
      return new Response(JSON.stringify([]), { status: 200 });
    });
    renderApp();
    const file = new File([new Uint8Array([0x4d, 0x54, 0x68, 0x64])], 'demo.mid', { type: 'audio/midi' });
    fireEvent.change(screen.getByLabelText('Plik MIDI'), { target: { files: [file] } });
    await waitFor(() => expect(screen.getByText(/demo · 1:15/)).toBeTruthy());
    expect(screen.getByText(/aranżera A v1/)).toBeTruthy();
    expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/player/song' && init?.body instanceof FormData)).toBe(true);
    expect(screen.getByText('E1–E3')).toBeTruthy();
    // One seek bar for every preview, as long as the song; moving it without a preview only sets the start.
    const bar = screen.getByRole('slider', { name: 'Pozycja podglądu' }) as HTMLInputElement;
    expect(bar.max).toBe('75');
    fireEvent.change(bar, { target: { value: '30' } });
    expect(screen.getByText(/0:30 \/ 1:15/)).toBeTruthy();
    expect(screen.getByRole('list', { name: 'Legenda mapy nut' }).children).toHaveLength(0); // no preview yet
    // A cell is a button showing its devices; it opens a checkbox list (a part may be doubled).
    const shown = (name: string) => screen.getByRole('button', { name }).textContent?.replace(' ▾', '');
    const open = (name: string) => {
      fireEvent.click(screen.getByRole('button', { name }));
      return screen.getByRole('group', { name });
    };
    const box = (group: HTMLElement, device: string) =>
      within(group).getByRole('checkbox', { name: new RegExp(`^${device}\\b`) }) as HTMLInputElement;
    expect(['Stopa', 'Werbel', 'Talerze'].map((part) => shown(`${part} Drums`))).toEqual(['HDD 1', 'HDD 2', 'HDD 3']);
    expect(shown('Nuta 2 Bass')).toBe('–'); // the second chord note has no device yet
    expect(screen.queryByRole('button', { name: 'Nuta 3 Bass' })).toBeNull(); // Bass plays at most 2 notes at once
    // A drum track lists only HDD, other tracks no HDD (an HDD only hits).
    const kick = open('Stopa Drums');
    expect(within(kick).getAllByRole('checkbox').every((option) => /^HDD/.test(option.parentElement?.textContent?.trim() ?? '')))
      .toBe(true);
    const bassTop = open('Nuta 1 Bass');
    expect(within(bassTop).queryByRole('checkbox', { name: /^HDD/ })).toBeNull();
    expect(screen.getByText(/dźwięk perkusji bez HDD 10/)).toBeTruthy();
    const apply = () => screen.getByRole('button', { name: 'Zastosuj przypisanie' }) as HTMLButtonElement;
    expect(apply().disabled).toBe(true); // nothing edited
    // The top note doubled on LSM 2 and FDD 9 instead of FDD 1.
    fireEvent.click(box(bassTop, 'FDD 1'));
    fireEvent.click(box(bassTop, 'LSM 2'));
    fireEvent.click(box(bassTop, 'FDD 9'));
    expect(shown('Nuta 1 Bass')).toBe('FDD 9, LSM 2');
    const bassSecond = open('Nuta 2 Bass');
    fireEvent.click(box(bassSecond, 'FDD 6'));
    // One device plays one part: LSM 2 cannot also play the second note.
    expect(box(bassSecond, 'LSM 2').disabled).toBe(true);
    // A part left out keeps the positions of the others: the snare stays on HDD 2.
    fireEvent.click(within(kick).getByRole('button', { name: '– (brak)' }));
    fireEvent.click(apply());
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/player/mapping' &&
      init?.body === JSON.stringify({ overrides: [{ track: 0, devices: [['FDD 9', 'LSM 2'], ['FDD 6']] },
        { track: 1, devices: [[], ['HDD 2'], ['HDD 3']] }] }))).toBe(true));
    await waitFor(() => expect(screen.getByText('ręcznie')).toBeTruthy());

    // Export downloads the manual tracks in the format the backend saves.
    let exported: Blob | null = null;
    const createUrl = vi.fn((blob: Blob) => { exported = blob; return 'blob:mapping'; });
    Object.assign(URL, { createObjectURL: createUrl, revokeObjectURL: vi.fn() });
    const click = vi.spyOn(HTMLAnchorElement.prototype, 'click').mockImplementation(() => {});
    fireEvent.click(screen.getByRole('button', { name: 'Eksportuj JSON' }));
    expect(click).toHaveBeenCalled();
    expect(JSON.parse(await exported!.text())).toEqual({
      song: 'demo', arranger: 'A v1', tracks: [{ track: 0, name: 'Bass', devices: [['FDD 9', 'LSM 2'], ['FDD 6']] }],
    });

    // Import applies tracks that match this song by index and name and skips the rest.
    const mapping = new File([JSON.stringify({ song: 'demo', tracks: [
      { track: 0, name: 'Bass', devices: ['FDD 4'] }, { track: 7, name: 'Lead', devices: ['FDD 5'] }] })],
    'demo.json', { type: 'application/json' });
    fireEvent.change(screen.getByLabelText('Importuj JSON'), { target: { files: [mapping] } });
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/player/mapping' &&
      init?.body === JSON.stringify({ overrides: [{ track: 0, devices: [['FDD 4']] }] }))).toBe(true));
    expect(screen.getByText(/Wczytano 1 ścieżek z demo.json; pominięto 1/)).toBeTruthy();
    fireEvent.change(screen.getByLabelText('Importuj JSON'),
      { target: { files: [new File(['not json'], 'bad.json')] } });
    await waitFor(() => expect(screen.getByText(/bad.json nie jest plikiem przypisania/)).toBeTruthy());
    // "Wyczyść wszystkie" sets every part of every track to "–"; applying saves them as skipped.
    fireEvent.click(screen.getByRole('button', { name: 'Wyczyść wszystkie' }));
    expect(['Nuta 1 Bass', 'Stopa Drums', 'Werbel Drums', 'Talerze Drums'].map(shown)).toEqual(['–', '–', '–', '–']);
    fireEvent.click(apply());
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) => url === '/api/player/mapping' &&
      init?.body === JSON.stringify({ overrides: [{ track: 0, devices: [] }, { track: 1, devices: [] }] }))).toBe(true));
    click.mockRestore();
  });

  it('sends the song to the ESP32 and follows its player state', async () => {
    const song = {
      name: 'demo', revision: 2, length_s: 75, arranger: { variant: 'A', version: 1 },
      tracks: [{ index: 0, name: 'Bass', channel: 1, program: 33, drums: false, note_count: 40, lowest_key: 28,
        highest_key: 52, devices: [['FDD 1']], voice: 'tone', rule: 'busiest' }],
      summary: { source_notes: 40, as_written: 40, shifted: 0, shortened: 0, omitted: {} },
      ranges_hz: { FDD: '50-200' },
    };
    const fetchMock = vi.mocked(fetch);
    fetchMock.mockImplementation(async (url) => new Response(
      JSON.stringify(url === '/api/player/song' ? song : null), { status: 200 }));
    const { socket } = renderApp();
    await establishConnection(socket);
    const button = (name: string) => screen.getByRole('button', { name }) as HTMLButtonElement;
    expect(button('Wyślij do ESP32').disabled).toBe(true); // no song and no player firmware yet

    fireEvent.change(screen.getByLabelText('Plik MIDI'), { target: { files: [new File([new Uint8Array([0x4d])], 'demo.mid')] } });
    await waitFor(() => expect(screen.getByText(/demo · 1:15/)).toBeTruthy());
    const uploaded = { name: 'demo', revision: 1, arranger: { variant: 'A', version: 1 }, notes: 40, dropped: 0, clipped: 0 };
    const device = { state: 'loaded' as const, position_ms: 0, length_ms: 75000, count: 40, started: 0, refused: 0, uploaded,
      fault: 'none', fault_device: 0, fault_error: 'none' };
    act(() => socket.receive(connected, idleFirmware, null, null, null, device));
    expect(screen.getByText(/stan: gotowy/)).toBeTruthy();
    expect(screen.getByText(/Tabela różni się od utworu na ESP32/)).toBeTruthy(); // revision 1 is not 2
    expect(button('Pauza').disabled).toBe(true);
    fireEvent.click(button('Graj'));
    await waitFor(() => expect(fetchMock.mock.calls.some(([url, init]) =>
      url === '/api/player/play' && init?.method === 'POST')).toBe(true));

    act(() => socket.receive(connected, idleFirmware, null, null, null,
      { ...device, state: 'playing', position_ms: 12000, started: 7, uploaded: { ...uploaded, revision: 2 } }));
    expect(screen.getByText(/stan: gra · 0:12 \/ 1:15 · zagrane nuty: 7/)).toBeTruthy();
    expect(screen.queryByText(/Tabela różni się/)).toBeNull();
    expect(button('Wyślij do ESP32').disabled).toBe(true); // the playing song keeps its notes
    expect(button('Pauza').disabled).toBe(false);
    expect(button('Stop').disabled).toBe(false);
    expect(screen.queryByText(/Utwór przerwany/)).toBeNull();

    // A drive without TRACK0 stops the song while homing; the page says which and why.
    act(() => socket.receive(connected, idleFirmware, null, null, null,
      { ...device, state: 'error', fault: 'homing', fault_device: 5, fault_error: 'track0_missing' }));
    expect(screen.getByText(/Utwór przerwany\. Bazowanie FDD 5 przed utworem nie powiodło się: nie wykryto czujnika TRACK0\. Sprawdź napęd/)
      .getAttribute('role')).toBe('alert');
    expect(button('Graj').disabled).toBe(false); // the firmware starts again from error, without a new upload
  });

  it('shows the song the backend still holds after a page refresh', async () => {
    const first = await loadDemoSong('data/player-mappings/demo.json');
    expect(first.mappingCalls()).toEqual([]);
    cleanup();
    renderApp(); // a new page, no file chosen
    await waitFor(() => expect(screen.getByText(/demo · 1:15.*przypisanie ręczne/)).toBeTruthy());
    // The saved mapping is not an unapplied change.
    expect((screen.getByRole('button', { name: 'Zastosuj przypisanie' }) as HTMLButtonElement).disabled).toBe(true);
  });

  it('keeps a file chosen before the held song arrives', async () => {
    const { mappingCalls } = await loadDemoSong(null);
    expect(mappingCalls()).toEqual([]);
    cleanup();
    const answer = vi.mocked(fetch).getMockImplementation()!;
    let sendHeld = () => {};
    vi.mocked(fetch).mockImplementation(async (url, init) => {
      const response = await answer(url, init);
      if (url !== '/api/player/song') return response;
      const song = await response.json() as object;
      if (init?.method === 'POST') return new Response(JSON.stringify({ ...song, name: 'nowy' }));
      return new Promise((resolve) => { sendHeld = () => resolve(new Response(JSON.stringify(song))); });
    });
    renderApp();
    fireEvent.change(screen.getByLabelText('Plik MIDI'), { target: { files: [new File(['M'], 'nowy.mid')] } });
    await screen.findByText(/nowy · 1:15/);
    await act(async () => { sendHeld(); await new Promise((resolve) => setTimeout(resolve, 20)); });
    expect(screen.getByText(/nowy · 1:15/)).toBeTruthy();
    expect(screen.queryByText(/demo · 1:15/)).toBeNull();
  });

  it('shows one view at a time and keeps its state when the view changes', async () => {
    renderApp();
    const visible = (role: string, name: string) => screen.queryByRole(role, { name, hidden: false });
    const open = (hash: string) => act(() => {
      window.location.hash = hash;
      window.dispatchEvent(new Event('hashchange'));
    });
    expect(visible('heading', 'Utwór')).toBeTruthy();
    expect(visible('heading', 'FDD')).toBeNull();
    expect(visible('link', '» Granie')?.getAttribute('aria-current')).toBe('page');
    open('laboratorium');
    fireEvent.change(screen.getByLabelText('Hz FDD 1'), { target: { value: '110' } });
    expect(visible('heading', 'Utwór')).toBeNull();
    open('rytm'); // a link inside Laboratory
    expect(visible('heading', 'Rytm HDD')).toBeTruthy();
    open('serwis');
    expect(visible('heading', 'Firmware')).toBeTruthy();
    expect(visible('button', 'Stop wszystko')).toBeTruthy();
    open('laboratorium');
    expect((screen.getByLabelText('Hz FDD 1') as HTMLInputElement).value).toBe('110');
  });

  it('stops everything with one button, what plays first, even when one stop fails', async () => {
    const { socket } = renderApp();
    const button = () => screen.getByRole('button', { name: 'Stop wszystko' }) as HTMLButtonElement;
    expect(button().disabled).toBe(true); // not connected
    await establishConnection(socket);
    const hdd = { state: ['beat'], push_ms: [10], reversed: 0, beat: { active: true, bpm: 120, bars: 4, step: 3 } };
    const motor = { state: 'idle', error: '', frequency_hz: 0, duration_ms: 0, elapsed_ms: 0, steps: 0 };
    act(() => socket.receive(connected, idleFirmware, null, { lsm: [motor], drive: null }, hdd));
    const fetchMock = vi.mocked(fetch);
    fetchMock.mockClear();
    fetchMock.mockImplementation(async (url) => new Response('{}', { status: url === '/api/hdd/stop/all' ? 503 : 200 }));
    fireEvent.click(button());
    await screen.findByText(/Nie potwierdzono zatrzymania: HDD\./);
    // No player firmware and no service mode here, so their stops are not sent.
    expect(fetchMock.mock.calls.map(([url]) => url)).toEqual(['/api/hdd/stop/all', '/api/laboratory/stop/all', '/api/lsm/stop/all']);
  });

  it('blocks the upload until table changes are applied or undone', async () => {
    const { socket } = await loadDemoSong(null);
    const button = (name: string) => screen.getByRole('button', { name }) as HTMLButtonElement;
    act(() => socket.receive(connected, idleFirmware, null, null, null, { state: 'empty', position_ms: 0, length_ms: 0,
      count: 0, started: 0, refused: 0, fault: null, fault_device: null, fault_error: null, uploaded: null }));
    expect(button('Wyślij do ESP32').disabled).toBe(false);
    expect(button('Cofnij zmiany').disabled).toBe(true);
    fireEvent.click(button('Wyczyść wszystkie'));
    expect(button('Wyślij do ESP32').disabled).toBe(true);
    expect(screen.getByText(/Masz niezastosowane zmiany/)).toBeTruthy();
    fireEvent.click(button('Cofnij zmiany'));
    expect(button('Nuta 1 Bass').textContent).toBe('FDD 1 ▾');
    expect(button('Wyślij do ESP32').disabled).toBe(false);
    expect(screen.queryByText(/Masz niezastosowane zmiany/)).toBeNull();
  });

  it('asks before deleting or replacing a saved mapping', async () => {
    const { mappingCalls } = await loadDemoSong('data/player-mappings/demo.json');
    const confirm = vi.spyOn(window, 'confirm').mockReturnValue(false);
    const importTracks = (tracks: unknown[]) => fireEvent.change(screen.getByLabelText('Importuj JSON'),
      { target: { files: [new File([JSON.stringify({ song: 'demo', tracks })], 'other.json')] } });
    fireEvent.click(screen.getByRole('button', { name: 'Przywróć automatyczne' }));
    expect(confirm).toHaveBeenCalledTimes(1);
    importTracks([{ track: 0, name: 'Bass', devices: ['FDD 4'] }]);
    await waitFor(() => expect(confirm).toHaveBeenCalledTimes(2));
    // No matching track: nothing is sent, because an empty mapping deletes the saved file.
    importTracks([{ track: 7, name: 'Lead', devices: ['FDD 5'] }]);
    await waitFor(() => expect(screen.getByText(/Żadna ścieżka z other.json nie pasuje/)).toBeTruthy());
    expect(confirm).toHaveBeenCalledTimes(2);
    expect(mappingCalls()).toEqual([]);

    confirm.mockReturnValue(true);
    fireEvent.click(screen.getByRole('button', { name: 'Przywróć automatyczne' }));
    await waitFor(() => expect(mappingCalls()).toEqual([JSON.stringify({ overrides: [] })]));
  });

  it('does not lock controls during short background reservations', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.receive({ ...connected, atx_on: false, operation: 'state_refresh' }));
    expect((screen.getByRole('switch', { name: 'Zasilanie ATX' }) as HTMLButtonElement).disabled).toBe(false);
    expect((screen.getByRole('button', { name: 'Kompiluj i wgraj przez USB' }) as HTMLButtonElement).disabled).toBe(false);
    expect(screen.queryByRole('status')).toBeNull();
  });

  it('uses the selected CP2102 port and asks for confirmation before USB upload', async () => {
    const requests = mockFirmware([
      { port: '/dev/cu.usbserial-1', name: 'CP2102' },
      { port: '/dev/cu.usbserial-2', name: 'CP2102' },
    ], new Response(JSON.stringify(idleFirmware), { status: 202 }));
    const confirm = vi.spyOn(window, 'confirm').mockReturnValue(true);
    const { socket } = renderApp();
    await establishConnection(socket);
    await screen.findByRole('option', { name: '/dev/cu.usbserial-2' });
    fireEvent.change(screen.getByRole('combobox', { name: 'Port USB' }), { target: { value: '/dev/cu.usbserial-2' } });
    fireEvent.click(screen.getByRole('button', { name: 'Kompiluj i wgraj przez USB' }));
    expect(confirm).toHaveBeenCalledOnce();
    await waitFor(() => expect(requests()).toHaveLength(2));
    const [url, options] = requests()[1] as [string, RequestInit];
    expect(url).toBe('/api/firmware/usb');
    expect(JSON.parse(options.body as string)).toEqual({
      isolatedHardwareConfirmed: true, port: '/dev/cu.usbserial-2',
    });
  });

  it('does not send an upload request when isolation confirmation is cancelled', async () => {
    const requests = mockFirmware([], new Response('{}'));
    vi.spyOn(window, 'confirm').mockReturnValue(false);
    const { socket } = renderApp();
    await establishConnection(socket);
    fireEvent.click(screen.getByRole('button', { name: 'Kompiluj i wgraj przez USB' }));
    expect(requests()).toHaveLength(1); // Port list only.
  });

  it('shows an upload error without retrying the firmware request', async () => {
    const requests = mockFirmware([], new Response(JSON.stringify({ detail: 'Device is busy' }), { status: 400 }));
    vi.spyOn(window, 'confirm').mockReturnValue(true);
    const { socket } = renderApp();
    await establishConnection(socket);
    fireEvent.click(screen.getByRole('button', { name: 'Kompiluj i wgraj przez USB' }));
    await screen.findByText('Device is busy');
    await new Promise((resolve) => setTimeout(resolve, 1100));
    expect(requests()).toHaveLength(2); // Port list and one upload request.
  });

  it('keeps the last confirmed state and disables device commands when WebSocket closes', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.close());
    expect(screen.getByText('Połączony')).toBeTruthy();
    expect(screen.getByText(/pokazano ostatnio znany stan/)).toBeTruthy();
    expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(true);
  });

  it('reconnects the WebSocket and ignores messages from the closed socket', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.close());

    await waitFor(() => expect(FakeWebSocket.instances).toHaveLength(2), { timeout: 2500 });
    const newSocket = FakeWebSocket.instances[1];
    act(() => socket.receive({ ...connected, state: 'disconnected', connected: false }));
    expect(screen.getByText('Połączony')).toBeTruthy();
    expect((screen.getByRole('button', { name: 'Ping' }) as HTMLButtonElement).disabled).toBe(true);

    await establishConnection(newSocket);
    expect(newSocket.send).not.toHaveBeenCalled();
  });
  it('shows lost main power only while ATX is requested ON', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.receive({ ...connected, atx_on: false, pwr_ok: false }));
    expect(screen.queryByText(/Brak zasilania głównego/)).toBeNull();
    act(() => socket.receive({ ...connected, atx_on: true, pwr_ok: false }));
    expect(screen.getByRole('alert').textContent).toMatch(/Brak zasilania głównego/);
    act(() => socket.receive({ ...connected, atx_on: true, pwr_ok: true, actuator_faults: 0xf0 }));
    expect(screen.queryByText(/Brak zasilania głównego/)).toBeNull();
    expect(screen.getByText('Moduł aktuatorów 1: odpowiada, bez błędów')).toBeTruthy();
    expect(screen.getByText('Moduł aktuatorów 2: brak odpowiedzi')).toBeTruthy();
    expect(screen.getByText('Moduł aktuatorów 3: odpowiada, bez błędów')).toBeTruthy();
  });

  it('sends one select change and locks select lines while a drive plays', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.receive({ ...connected, select_lines: ['DS1', 'DS1', 'DS1', 'DS1', 'DS1', 'DS1', 'DS1', 'DS1'] }));
    fireEvent.change(screen.getByRole('combobox', { name: 'SELECT FDD 2' }), { target: { value: 'DS0' } });
    await waitFor(() => expect(fetch).toHaveBeenCalledWith('/api/drives/select', expect.objectContaining({
      method: 'PUT', body: JSON.stringify({ device: 2, line: 'DS0' }),
    })));
    // Only ESP32 snapshots change the shown line.
    expect((screen.getByRole('combobox', { name: 'SELECT FDD 2' }) as HTMLSelectElement).value).toBe('DS1');
    act(() => socket.laboratory(laboratorySnapshot('playing')));
    await waitFor(() => expect((screen.getByRole('combobox', { name: 'SELECT FDD 1' }) as HTMLSelectElement).disabled).toBe(true));
  });
  it('shows as many FDD rows as the connected firmware drives', async () => {
    const { socket } = renderApp();
    await establishConnection(socket);
    act(() => socket.laboratory(laboratorySnapshot('parked', 8)));
    expect(screen.queryByLabelText('Hz FDD 9')).toBeNull();
    act(() => socket.laboratory(laboratorySnapshot('parked', 12)));
    expect(screen.getByLabelText('Hz FDD 12')).toBeTruthy();
    fireEvent.click(screen.getByRole('checkbox', { name: 'FDD 12' }));
    fireEvent.click(screen.getByRole('button', { name: 'Uruchom zaznaczone FDD' }));
    await waitFor(() => expect(fetch).toHaveBeenCalledWith('/api/laboratory/play', expect.objectContaining({
      body: expect.stringContaining('"device":12'),
    })));
  });
});
