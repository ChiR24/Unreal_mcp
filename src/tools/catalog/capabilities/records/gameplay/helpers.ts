// Gameplay uses the parent as its discovery domain and omits the action discriminator.
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord, type CoreRecordSpec } from '../core/builder.js';

export type RecordSpec = Omit<CoreRecordSpec, 'domain' | 'bareInput' | 'costLatency' | 'costResources'> & {
  readonly latency?: CoreRecordSpec['costLatency'];
  readonly resources?: CoreRecordSpec['costResources'];
};

export const buildRecord = ({ latency, resources, ...spec }: RecordSpec): CapabilityRecordSource =>
  buildCoreRecord({ ...spec, domain: spec.parentTool.replace(/_/g, ' '), bareInput: true, costLatency: latency, costResources: resources });
