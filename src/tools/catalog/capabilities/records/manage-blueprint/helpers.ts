// Widgets share the blueprint.* ID namespace, but have their own domain and plugins.
import type { CapabilityRecordSource } from '../../model.js';
import { buildCoreRecord, type CoreRecordSpec } from '../core/builder.js';

// UMG requires the UMG plugin; Blueprint core needs only EditorScriptingUtilities.
const BP_PLUGINS = ['EditorScriptingUtilities'];
export const WIDGET_PLUGINS = [...BP_PLUGINS, 'UMG'];

// The materials a Blueprint gives a mesh component at run time, whose usage flags a graph write sets (build_graph and
// write_graph_from_code answer the same two fields).
export const RUN_TIME_USAGE_OUT = {
  materialUsageSet: { type: 'array', items: { type: 'string' }, description: 'Materials the Blueprint gives a skeletal, instanced or spline mesh component at run time (a component function such as Set Material given the material as its own value, its target wired from such a component), or one of its own components that draws with Nanite or whose slot a morph target moves, that lacked the usage flag it needs there: it is set and they are saved, since the editor never draws them there outside Play, and Play or a cooked game would draw the default material. On UE 5.8 a material instance holds its own flags; before, its base material. Absent when none lacked one.' },
  materialUsageMissing: { type: 'array', items: { type: 'string' }, description: 'Such materials left without the flag, each "<material> (<usage>): why": engine content, Play running, a material whose domain or base material takes no usage, or one whose asset could not be saved (set in memory only). Absent when none.' },
} as const;

export type RecordSpec = Omit<CoreRecordSpec, 'parentTool' | 'domain' | 'bareInput' | 'costLatency' | 'costResources' | 'id'> & {
  readonly domain?: string;
  readonly latency?: CoreRecordSpec['costLatency'];
  readonly resources?: CoreRecordSpec['costResources'];
};

export const buildRecord = ({ latency, resources, ...spec }: RecordSpec): CapabilityRecordSource =>
  buildCoreRecord({
    ...spec,
    parentTool: 'manage_blueprint',
    id: `blueprint.${spec.action}`,
    domain: spec.domain ?? 'blueprint',
    plugins: spec.plugins ?? BP_PLUGINS,
    costLatency: latency,
    costResources: resources,
  });
