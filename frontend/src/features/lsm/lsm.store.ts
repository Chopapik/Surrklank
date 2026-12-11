import { create } from 'zustand';
import type { LsmSnapshot } from './lsm.types';

interface LsmStore {
  snapshot: LsmSnapshot | null;
  receive: (snapshot: LsmSnapshot | null) => void;
}
export const useLsmStore = create<LsmStore>((set) => ({
  snapshot: null,
  receive: (snapshot) => set({ snapshot }),
}));
