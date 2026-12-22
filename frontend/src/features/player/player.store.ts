import { create } from 'zustand';
import type { PlayerDevice } from './player.types';

interface PlayerStore {
  device: PlayerDevice | null;
  receive: (device: PlayerDevice | null) => void;
}
export const usePlayerStore = create<PlayerStore>((set) => ({
  device: null,
  receive: (device) => set({ device }),
}));
