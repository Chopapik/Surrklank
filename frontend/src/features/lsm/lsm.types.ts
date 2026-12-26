import { z } from 'zod';

// LSM INFO (docs/BLE-PROTOCOL.md): LSM 1-4 in order: actuator module 3 M1-M4.
export const lsmMotorSchema = z.object({
  state: z.string(),
  error: z.string(),
  frequency_hz: z.number(),
  duration_ms: z.number(),
  elapsed_ms: z.number(),
  steps: z.number(),
});
// drive: stored coil drive from LSM DRIVE, null on firmware without it.
export const lsmSnapshotSchema = z.object({
  lsm: z.array(lsmMotorSchema),
  drive: z.enum(['wave', 'full']).nullable().optional().default(null),
});
export type LsmSnapshot = z.infer<typeof lsmSnapshotSchema>;
export type LsmMotor = z.infer<typeof lsmMotorSchema>;

export const isActive = (snapshot: LsmSnapshot | null) =>
  snapshot?.lsm.some((motor) => motor.state === 'playing') ?? false;

export const lsmMotors = [1, 2, 3, 4] as const;

const stateLabels: Record<string, string> = {
  idle: 'Bezczynny', playing: 'Gra', stopped: 'Zatrzymany', error: 'Błąd',
};
const errorLabels: Record<string, string> = {
  fault: 'błąd DRV8833 (ULT) albo moduł nie odpowiada', power_lost: 'utrata zasilania',
};
export function describeMotor(motor: LsmMotor | undefined) {
  if (!motor) return '?';
  const label = stateLabels[motor.state] ?? motor.state;
  if (motor.state === 'error') return `${label} · ${errorLabels[motor.error] ?? motor.error}`;
  if (motor.state === 'playing') return `${label} · ${motor.frequency_hz} Hz · ${motor.elapsed_ms}/${motor.duration_ms} ms`;
  return label;
}
