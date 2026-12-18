import { create } from 'zustand';
import type { HddSnapshot } from './hdd.types';

interface HddStore {
  snapshot: HddSnapshot | null;
  receive: (snapshot: HddSnapshot | null) => void;
}
export const useHddStore = create<HddStore>((set) => ({
  snapshot: null,
  receive: (snapshot) => set({ snapshot }),
}));
