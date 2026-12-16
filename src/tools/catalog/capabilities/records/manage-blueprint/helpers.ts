/**
 * manage_blueprint record builder: buildCoreRecord with an explicit id and the
 * Blueprint plugin set as the default availability.
 */
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord, type CoreRecordSpec } from '../core/builder.js';

// UMG requires the UMG plugin; Blueprint core needs only EditorScriptingUtilities.
export const BP_PLUGINS = ['EditorScriptingUtilities'];
export const WIDGET_PLUGINS = ['EditorScriptingUtilities', 'UMG'];

// The materials a Blueprint gives a mesh component at run time, whose usage flags a graph write sets (build_graph and
// write_graph_from_code answer the same two fields).
export const RUN_TIME_USAGE_OUT = {
  materialUsageSet: { type: 'array', items: { type: 'string' }, description: 'Materials the Blueprint gives a skeletal, instanced or spline mesh component at run time (a component function such as Set Material given the material as its own value, its target wired from such a component), or one of its own components that draws with Nanite or whose slot a morph target moves, that lacked the usage flag it needs there: it is set and they are saved, since the editor never draws them there outside Play, and Play or a cooked game would draw the default material. On UE 5.8 a material instance holds its own flags; before, its base material. Absent when none lacked one.' },
  materialUsageMissing: { type: 'array', items: { type: 'string' }, description: 'Such materials left without the flag, each "<material> (<usage>): why": engine content, Play running, a material whose domain or base material takes no usage, or one whose asset could not be saved (set in memory only). Absent when none.' },
} as const;

export type RecordSpec = Omit<CoreRecordSpec, 'parentTool' | 'bareInput' | 'costLatency' | 'costResources' | 'id'> & {
  readonly id: string;
  readonly latency: NonNullable<CoreRecordSpec['costLatency']>;
  readonly resources: NonNullable<CoreRecordSpec['costResources']>;
};

export const buildRecord = ({ latency, resources, ...spec }: RecordSpec): CapabilityRecordSource =>
  buildCoreRecord({ ...spec, parentTool: 'manage_blueprint', plugins: spec.plugins ?? BP_PLUGINS, costLatency: latency, costResources: resources });
