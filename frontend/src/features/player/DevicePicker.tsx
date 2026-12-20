import { controlStyle } from '../../shared/ui/styles';
import { deviceGroups } from './player.types';

interface DevicePickerProps {
  trackName: string;
  drums: boolean;
  // The devices of this track: none means the track is skipped.
  devices: string[];
  // Device -> name of the other track that plays it now (shown next to the option).
  usedBy: Map<string, string>;
  onChange: (devices: string[]) => void;
}

// One list per device of a track; "+" adds another device that plays the same notes,
// "×" removes one. A drum track lists only HDD and every other track lists no HDD, because an
// HDD plays only drum hits.
export function DevicePicker({ trackName, drums, devices, usedBy, onChange }: DevicePickerProps) {
  const groups = deviceGroups.filter((group) => (group.instrument === 'HDD') === drums);
  const options = groups.flatMap((group) => group.devices);
  // "+" prefers a device no other track plays, then takes one from another track.
  const free = options.find((device) => !devices.includes(device) && !usedBy.has(device))
    ?? options.find((device) => !devices.includes(device));
  const rows = devices.length > 0 ? devices : [''];

  return (
    <div className="flex flex-wrap items-center">
      {rows.map((device, position) => (
        <span key={position} className="whitespace-nowrap">
          <select className={controlStyle + ' w-[120px]'} aria-label={`Urządzenie ${position + 1} ${trackName}`} value={device}
            onChange={(event) => {
              const chosen = event.target.value;
              const next = chosen === '' ? devices.filter((_, index) => index !== position)
                : rows.map((current, index) => (index === position ? chosen : current)).filter((value) => value !== '');
              onChange(next);
            }}>
            {devices.length <= 1 && <option value="">– pomiń ścieżkę –</option>}
            {groups.map((group) => (
              <optgroup key={group.instrument} label={group.instrument}>
                {group.devices.map((option) => (
                  <option key={option} value={option}
                    disabled={option !== device && devices.includes(option)}>
                    {option}{usedBy.has(option) && option !== device ? ` (${usedBy.get(option)})` : ''}
                  </option>
                ))}
              </optgroup>
            ))}
          </select>
          {devices.length > 1 && (
            <button className={controlStyle} aria-label={`Usuń ${device} z ${trackName}`}
              onClick={() => onChange(devices.filter((_, index) => index !== position))}>×</button>
          )}
        </span>
      ))}
      <button className={controlStyle} aria-label={`Dodaj urządzenie ${trackName}`} disabled={free === undefined}
        onClick={() => free && onChange([...devices, free])}>+</button>
    </div>
  );
}
