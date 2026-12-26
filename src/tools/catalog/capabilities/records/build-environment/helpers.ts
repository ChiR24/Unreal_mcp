import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord, type CoreRecordSpec } from '../core/builder.js';

export type RecordSpec = Omit<CoreRecordSpec, 'parentTool' | 'domain' | 'bareInput' | 'costLatency' | 'costResources'> & {
  readonly latency?: CoreRecordSpec['costLatency'];
  readonly resources?: CoreRecordSpec['costResources'];
};

export const buildRecord = ({ latency, resources, ...spec }: RecordSpec): CapabilityRecordSource =>
  buildCoreRecord({ ...spec, parentTool: 'build_environment', domain: 'environment', costLatency: latency, costResources: resources });

// The reply of a write that hands static meshes to instanced drawing (shared with the other records that do).
export { INSTANCED_USAGE_OUT } from '../shared/instanced-usage.js';
