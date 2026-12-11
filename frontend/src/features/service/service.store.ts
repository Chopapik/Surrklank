import { create } from 'zustand';
import type { ServiceSnapshot } from './service.types';

interface ServiceStore {
  snapshot: ServiceSnapshot | null;
  receive: (snapshot: ServiceSnapshot | null) => void;
}
export const useServiceStore = create<ServiceStore>((set) => ({
  snapshot: null,
  receive: (snapshot) => set({ snapshot }),
}));
