import { useEffect, useRef } from 'react';
import type { NoteRow } from './player.types';

// Bright colors that stay visible on the dark map; row N always gets color N.
export const rowColors = ['#ff3b3b', '#ffd23b', '#3bd65a', '#3bc8ff', '#ff5bf0', '#ff9a3b', '#9a8bff', '#ffffff'];

// Fixed height, so the page does not jump when a map appears or rows change.
const heightPx = 96;
const widthPx = 1200;

interface NoteMapProps {
  rows: NoteRow[];
  lengthS: number;
  // A click on the map moves the seek bar there.
  onSeek: (seconds: number) => void;
}

// When each part of the previewed track sounds, on the same time axis as the seek bar above it:
// one row per part, a bar from each note's start to its end (a thin line for a short note).
export function NoteMap({ rows, lengthS, onSeek }: NoteMapProps) {
  const canvas = useRef<HTMLCanvasElement>(null);
  // An empty map touches the canvas only to clear an earlier drawing.
  const drawn = useRef(false);

  useEffect(() => {
    if (rows.length === 0 && !drawn.current) return;
    const context = canvas.current?.getContext('2d');
    if (!context) return;
    context.clearRect(0, 0, widthPx, heightPx);
    drawn.current = rows.length > 0 && lengthS > 0;
    if (!drawn.current) return;
    const rowHeight = heightPx / rows.length;
    const scale = widthPx / lengthS;
    rows.forEach((row, index) => {
      context.fillStyle = rowColors[index % rowColors.length];
      const top = index * rowHeight + rowHeight * 0.15;
      for (const [start, length] of row.notes)
        context.fillRect(start * scale, top, Math.max(1.5, length * scale), rowHeight * 0.7);
    });
  }, [rows, lengthS]);

  return (
    <canvas ref={canvas} width={widthPx} height={heightPx} className="display block box-border w-full h-[96px] p-0 cursor-pointer"
      aria-label="Mapa nut podglądu"
      onClick={(event) => {
        const box = event.currentTarget.getBoundingClientRect();
        if (box.width > 0) onSeek(Math.max(0, Math.min(lengthS, (event.clientX - box.left) / box.width * lengthS)));
      }} />
  );
}
