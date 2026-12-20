// Browser preview of a song with the Web Audio API: square waves for tones (close to the buzz of
// a floppy drive) and short noise bursts for drums and HDD hits. Notes are scheduled half a
// second ahead in small batches, because thousands of oscillators created at once stall the page.

export type PreviewSound = 'tone' | 'kick' | 'snare' | 'cymbal' | 'thud';

export interface PreviewNote {
  start: number;
  length: number;
  frequency: number;
  // 0-1, from the MIDI velocity or the HDD strength.
  gain: number;
  sound: PreviewSound;
}

const lookaheadS = 0.5;
const pumpMs = 100;
const toneGain = 0.12;

// Noise-burst filters: kick low, snare middle, cymbals high, HDD a short low thud.
const hits: Record<Exclude<PreviewSound, 'tone'>, { filter: BiquadFilterType; hz: number; lengthS: number }> = {
  kick: { filter: 'lowpass', hz: 150, lengthS: 0.12 },
  snare: { filter: 'bandpass', hz: 1800, lengthS: 0.1 },
  cymbal: { filter: 'highpass', hz: 7000, lengthS: 0.08 },
  thud: { filter: 'lowpass', hz: 300, lengthS: 0.06 },
};

// The preview playing now: its notes (kept for a seek), the song time at the context time origin.
let current: {
  context: AudioContext;
  timer: ReturnType<typeof setInterval>;
  notes: PreviewNote[];
  onEnd: () => void;
  origin: number;
  fromS: number;
} | null = null;

// The notes heard from fromS on: a tone still sounding there starts at fromS with what is
// left of it; a hit before fromS is gone.
export function notesFrom(notes: PreviewNote[], fromS: number): PreviewNote[] {
  return notes.flatMap((note) => {
    if (note.start >= fromS) return [note];
    const end = note.start + note.length;
    return note.sound === 'tone' && end > fromS ? [{ ...note, start: fromS, length: end - fromS }] : [];
  }).sort((a, b) => a.start - b.start);
}

// Song time of the preview in seconds, null while nothing plays.
export function previewPosition(): number | null {
  return current ? Math.max(current.fromS, current.context.currentTime - current.origin + current.fromS) : null;
}

// Jumps the playing preview to fromS; nothing happens while no preview plays.
export function seekPreview(fromS: number) {
  if (current) playPreview(current.notes, current.onEnd, fromS);
}

export function stopPreview() {
  if (!current) return;
  clearInterval(current.timer);
  void current.context.close();
  current = null;
}

// Plays the notes from song time fromS; onEnd runs when the last note has finished (not after
// stopPreview or a seek).
export function playPreview(notes: PreviewNote[], onEnd: () => void, fromS = 0) {
  stopPreview();
  const context = new AudioContext();
  const master = context.createGain();
  master.gain.value = 0.4;
  // The compressor keeps many square waves at once from clipping.
  master.connect(context.createDynamicsCompressor()).connect(context.destination);
  const noise = noiseBuffer(context);
  const sorted = notesFrom(notes, fromS);
  const endS = sorted.reduce((end, note) => Math.max(end, note.start + note.length), fromS);
  const origin = context.currentTime + 0.1;
  let next = 0;

  const pump = () => {
    const horizon = context.currentTime - origin + fromS + lookaheadS;
    for (; next < sorted.length && sorted[next].start < horizon; next++)
      schedule(context, master, noise, sorted[next], origin + sorted[next].start - fromS);
    if (next >= sorted.length && context.currentTime > origin + endS - fromS + 0.3) {
      stopPreview();
      onEnd();
    }
  };
  current = { context, timer: setInterval(pump, pumpMs), notes, onEnd, origin, fromS };
  pump();
}

function schedule(context: AudioContext, output: AudioNode, noise: AudioBuffer, note: PreviewNote, at: number) {
  const envelope = context.createGain();
  envelope.connect(output);
  if (note.sound === 'tone') {
    const end = at + Math.max(note.length, 0.03);
    const level = toneGain * note.gain;
    envelope.gain.setValueAtTime(0, at);
    envelope.gain.linearRampToValueAtTime(level, at + 0.005);
    envelope.gain.setValueAtTime(level, end - 0.01);
    envelope.gain.linearRampToValueAtTime(0, end);
    const oscillator = context.createOscillator();
    oscillator.type = 'square';
    oscillator.frequency.value = note.frequency;
    oscillator.connect(envelope);
    oscillator.start(at);
    oscillator.stop(end + 0.01);
    return;
  }
  const hit = hits[note.sound];
  envelope.gain.setValueAtTime(note.gain, at);
  envelope.gain.exponentialRampToValueAtTime(0.001, at + hit.lengthS);
  const filter = context.createBiquadFilter();
  filter.type = hit.filter;
  filter.frequency.value = hit.hz;
  filter.connect(envelope);
  const source = context.createBufferSource();
  source.buffer = noise;
  source.connect(filter);
  source.start(at);
  source.stop(at + hit.lengthS);
}

function noiseBuffer(context: AudioContext) {
  const buffer = context.createBuffer(1, Math.floor(context.sampleRate * 0.2), context.sampleRate);
  const samples = buffer.getChannelData(0);
  for (let index = 0; index < samples.length; index++) samples[index] = Math.random() * 2 - 1;
  return buffer;
}

export const keyHz = (key: number) => 440 * 2 ** ((key - 69) / 12);
