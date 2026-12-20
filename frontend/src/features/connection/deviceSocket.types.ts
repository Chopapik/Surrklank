import { laboratoryMessageSchema } from '../laboratory/laboratory.types';
import { z } from 'zod';
import { firmwareSnapshotSchema } from '../firmware/firmware.types';
import { connectionSnapshotSchema } from './connection.types';
import { serviceSnapshotSchema } from '../service/service.types';
import { hddSnapshotSchema } from '../hdd/hdd.types';
import { lsmSnapshotSchema } from '../lsm/lsm.types';
import { playerDeviceSchema } from '../player/player.types';

export const deviceStateMessageSchema = z.object({
  type: z.literal('state'),
  connection: connectionSnapshotSchema,
  firmware: firmwareSnapshotSchema,
  service: serviceSnapshotSchema.nullable().optional().default(null),
  lsm: lsmSnapshotSchema.nullable().optional().default(null),
  hdd: hddSnapshotSchema.nullable().optional().default(null),
  player: playerDeviceSchema.nullable().optional().default(null),
});
export type DeviceStateMessage = z.infer<typeof deviceStateMessageSchema>;

export function parseDeviceStateMessage(data: string): DeviceStateMessage | null {
  try {
    const parsed = deviceStateMessageSchema.safeParse(JSON.parse(data));
    return parsed.success ? parsed.data : null;
  } catch {
    return null;
  }
}

export function parseDeviceSocketMessage(data: string) {
  try {
    const result = z.discriminatedUnion('type', [deviceStateMessageSchema, laboratoryMessageSchema]).safeParse(JSON.parse(data));
    return result.success ? result.data : null;
  } catch { return null; }
}
