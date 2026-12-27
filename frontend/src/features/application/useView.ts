import { useLayoutEffect, useSyncExternalStore } from 'react';

export const views = [
  { id: 'granie', label: 'Granie' },
  { id: 'laboratorium', label: 'Laboratorium' },
  { id: 'ustawienia', label: 'Ustawienia' },
  { id: 'serwis', label: 'Serwis' },
] as const;
export type ViewId = (typeof views)[number]['id'];

// Links inside the Laboratory view; they use the address too, so they must not leave the view.
export const laboratoryAnchors = [
  { id: 'fdd', label: 'FDD' },
  { id: 'lsm', label: 'LSM' },
  { id: 'hdd', label: 'HDD' },
  { id: 'rytm', label: 'Rytm HDD' },
] as const;

function subscribe(changed: () => void) {
  window.addEventListener('hashchange', changed);
  return () => window.removeEventListener('hashchange', changed);
}

// The address (#laboratorium) holds the view, so reload, Back and bookmarks work without a router.
export function useView(): ViewId {
  const hash = useSyncExternalStore(subscribe, () => window.location.hash.slice(1));
  const view = views.find((candidate) => candidate.id === hash)?.id
    ?? (laboratoryAnchors.some((anchor) => anchor.id === hash) ? 'laboratorium' : 'granie');
  useLayoutEffect(() => { document.documentElement.scrollTop = 0; }, [view]);
  return view;
}
