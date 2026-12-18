import { useMutation } from '@tanstack/react-query';
import { controlStyle, sectionStyle } from '../../shared/ui/styles';
import { setLsmDrive, type LsmDrive } from '../lsm/lsm.api';
import { useLsmStore } from '../lsm/lsm.store';

// Settings stored in the ESP32 that change how instruments are driven
// (docs/FIRMWARE.md#lsm-laboratory). Firmware refuses a change while anything plays,
// because the flash write would stall the motion task.
export function AdvancedSettingsSection({ busy }: { busy: boolean }) {
  const snapshot = useLsmStore((state) => state.snapshot);
  const change = useMutation({ mutationFn: setLsmDrive, retry: false });
  const drive = snapshot?.drive ?? null;
  const playing = snapshot?.lsm.some((motor) => motor.state === 'playing') ?? false;

  return (
    <section className={sectionStyle}>
      <h2 className="text-[20px]">Ustawienia zaawansowane</h2>
      <p>Zapisywane w ESP32. Zmiana jest niedostępna, gdy cokolwiek gra.</p>
      {drive === null ? <p>Połącz firmware obsługujący ustawienie cewek LSM.</p> : (
        <label>Cewki LSM{' '}
          <select className={controlStyle} aria-label="Cewki LSM" value={drive}
            disabled={busy || playing || change.isPending}
            onChange={(event) => change.mutate(event.target.value as LsmDrive)}>
            <option value="wave">1 naraz (wave)</option>
            <option value="full">2 naraz (full)</option>
          </select>
        </label>
      )}
      {drive === 'full' && <p>2 cewki naraz: dwa razy więcej ciepła w silniku, a DRV8833 nie ogranicza prądu.
        Krótkie tony, sprawdzaj temperaturę palcem.</p>}
      {change.error && <p role="alert">{change.error.message}</p>}
    </section>
  );
}
