/**
 * build_environment record builder: buildCoreRecord with an explicit id and the
 * `environment` discovery domain.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord, type CoreRecordSpec } from '../core/builder.js';

export type RecordSpec = Omit<CoreRecordSpec, 'parentTool' | 'domain' | 'bareInput' | 'costLatency' | 'costResources' | 'id'> & {
  readonly id: string;
  readonly latency: NonNullable<CoreRecordSpec['costLatency']>;
  readonly resources: NonNullable<CoreRecordSpec['costResources']>;
};

export const buildRecord = ({ latency, resources, ...spec }: RecordSpec): CapabilityRecordSource =>
  buildCoreRecord({ ...spec, parentTool: 'build_environment', domain: 'environment', costLatency: latency, costResources: resources });

// The reply of a write that hands static meshes to instanced drawing: foliage, a kit's instanced pieces, Mass agents.
export const INSTANCED_USAGE_OUT = {
  materialUsageSet: { type: 'array', items: { type: 'string' }, description: 'Materials of the meshes drawn as instances that lacked the instanced static mesh usage: it is set and they are saved. The editor sets it only while it draws them, without saving it (and Mass agents it never draws outside Play), so Play or a cooked game drew the default material. On UE 5.8 a material instance holds its own flags; before, its base material. Absent when none lacked it.' },
  materialUsageMissing: { type: 'array', items: { type: 'string' }, description: 'Such materials left without the usage, each "<material> (<usage>): why": engine content, Play running, or a material whose domain or base material takes no usage. They draw the default material in Play and in a cooked game. Absent when none.' },
} as const;
