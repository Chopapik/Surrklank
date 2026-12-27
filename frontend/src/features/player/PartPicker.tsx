import { useEffect, useRef, useState } from 'react';
import { compactStyle, controlStyle } from '../../shared/ui/styles';
import { deviceGroups } from './player.types';

interface PartPickerProps {
  // Accessible name, for example "Nuta 2 Guitar" or "Werbel Drums".
  label: string;
  drums: boolean;
  // The devices that play this part together (doubling); empty leaves the part out.
  devices: string[];
  // Devices of the other parts of this track: one device plays one part.
  ownOthers: string[];
  // Device -> name of the other track that plays it now (shown next to the option).
  usedBy: Map<string, string>;
  onChange: (devices: string[]) => void;
}

const order = deviceGroups.flatMap((group) => group.devices);

// One cell of the mapping table: a button that shows the part's devices and opens a checkbox
// list, because a part may be doubled on several devices. A drum track lists only HDD and every
// other track lists no HDD, because an HDD plays only drum hits.
export function PartPicker({ label, drums, devices, ownOthers, usedBy, onChange }: PartPickerProps) {
  const [open, setOpen] = useState(false);
  const box = useRef<HTMLDivElement>(null);
  const groups = deviceGroups.filter((group) => (group.instrument === 'HDD') === drums);
  const shown = devices.length > 0 ? devices.join(', ') : '–';

  // A click outside or Escape closes the list.
  useEffect(() => {
    if (!open) return;
    const outside = (event: MouseEvent) => { if (!box.current?.contains(event.target as Node)) setOpen(false); };
    const escape = (event: KeyboardEvent) => { if (event.key === 'Escape') setOpen(false); };
    document.addEventListener('mousedown', outside);
    document.addEventListener('keydown', escape);
    return () => {
      document.removeEventListener('mousedown', outside);
      document.removeEventListener('keydown', escape);
    };
  }, [open]);

  const toggle = (device: string, on: boolean) => onChange(on
    ? [...devices, device].sort((a, b) => order.indexOf(a) - order.indexOf(b))
    : devices.filter((current) => current !== device));

  return (
    <div ref={box} className="relative inline-block align-middle">
      <button className={compactStyle + ' w-[92px] text-left whitespace-nowrap overflow-hidden text-ellipsis'}
        data-instrument={devices[0]?.split(' ')[0]} aria-label={label} aria-haspopup="true" aria-expanded={open} title={`${label}: ${shown}`}
        onClick={() => setOpen(!open)}>{shown} ▾</button>
      {open && (
        <div role="group" aria-label={label}
          className="absolute z-10 left-0 top-full w-[240px] max-h-[320px] overflow-y-auto overflow-x-hidden p-[6px] popup">
          <button className={controlStyle} onClick={() => { onChange([]); setOpen(false); }}>– (brak)</button>
          {groups.map((group) => (
            <fieldset key={group.instrument} className="border-0 p-0 m-0">
              <legend className="font-bold">{group.instrument}</legend>
              {group.devices.map((option) => (
                <label key={option} className="block whitespace-nowrap overflow-hidden text-ellipsis">
                  <input type="checkbox" checked={devices.includes(option)} disabled={ownOthers.includes(option)}
                    onChange={(event) => toggle(option, event.target.checked)} />
                  {' '}{option}{usedBy.has(option) && !devices.includes(option) ? ` (${usedBy.get(option)})` : ''}
                </label>
              ))}
            </fieldset>
          ))}
        </div>
      )}
    </div>
  );
}
