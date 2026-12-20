import { controlStyle } from '../../shared/ui/styles';
import { deviceGroups } from './player.types';

interface DevicePickerProps {
  trackName: string;
  drums: boolean;
  // The devices of this track: none means the track is skipped.
  devices: string[];
  // Device -> name of the other track that plays it now (shown next to the option).
  usedBy: Map<string, string>;
  // Devices another track has by hand: picking them would map one device to two tracks.
  blocked: Set<string>;
  onChange: (devices: string[]) => void;
}

// One list per device of a track; "+" adds another device that plays the same notes,
// "×" removes one. A drum track lists only HDD, because the arranger plays drums as HDD hits.
export function DevicePicker({ trackName, drums, devices, usedBy, blocked, onChange }: DevicePickerProps) {
  const groups = drums ? deviceGroups.filter((group) => group.instrument === 'HDD') : deviceGroups;
  const options = groups.flatMap((group) => group.devices);
  // "+" prefers a device no other track plays, then one an automatic track plays.
  const free = options.find((device) => !devices.includes(device) && !blocked.has(device) && !usedBy.has(device))
    ?? options.find((device) => !devices.includes(device) && !blocked.has(device));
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
                    disabled={option !== device && (devices.includes(option) || blocked.has(option))}>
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
