/**
 * Iris replication records (2 actions), answered by the EngineWireOnline domain pack
 * (plugins/EngineWire/Source/EngineWireOnline/Private/Iris/): verify_iris, configure_iris.
 */
import type { CapabilityRecordSource, JsonObject } from '../../model.js';
import { buildCoreRecord } from '../core/builder.js';

const T = 'manage_networking' as const;
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const STRINGS = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const bool = (description: string): JsonObject => ({ type: 'boolean', description });
const num = (description: string): JsonObject => ({ type: 'number', description });

const SCOPE: Record<string, JsonObject> = {
  paths: STRINGS('Content folders whose Blueprints are checked (default ["/Game"]; [] for none).'),
  classPaths: STRINGS('More classes to check, native (/Script/MyGame.MyActor) or Blueprint.'),
  structs: STRINGS('Structs to judge by name (FHitResult or HitResult): what Iris does with each.'),
};

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: nothing breaks under Iris (notes may remain).' },
  problems: ROWS('Each problem: check (ignored_net_serialize, replication_graph_unused, iris_not_built, iris_not_running), count, text, at.'),
  notes: ROWS('Worth knowing: iris_disabled, push_model_off, subobject_list_off, struct_check_unavailable; check, count, text, at.'),
  irisBuilt: bool('The target is built with Iris (bUseIris in its Target.cs, or every target on engines whose target rules have no bUseIris).'),
  irisEnabled: bool('net.Iris.UseIrisReplication is on.'),
  irisRunning: bool('With a game session running: its net driver replicates with Iris.'),
  pushModel: bool('net.IsPushModelEnabled is on.'),
  replicationDriver: { type: 'string', description: 'The replication driver (Replication Graph) the game net driver names, or empty.' },
  replicatedClasses: num('Replicated classes checked.'),
  replicatedProperties: num('Their replicated properties.'),
  structs: ROWS('Each asked struct: struct, underIris (custom_serializer: an Iris NetSerializer is registered; struct_serializer: sent property by property, as written; ignored_serialize: has its own NetSerialize, which Iris skips; not_found; unchecked where this engine has no registry).'),
};

export const IRIS_RECORDS: readonly CapabilityRecordSource[] = [
  buildCoreRecord({
    parentTool: T, action: 'verify_iris', domain: 'networking', family: 'audit',
    topics: ['iris replication check', 'move to iris', 'iris netserializer missing', 'replication graph iris', 'push model iris', 'is iris on', 'struct netserialize iris'],
    summary: 'Check what Iris (the replication system replacing the legacy one, net.Iris.UseIrisReplication) does with the project\'s replication, changing nothing. Every replicated property of the Blueprints under paths and of classPaths is followed into its structs as Iris\'s descriptor builder does: a struct with its own NetSerialize or NetDeltaSerialize and no Iris NetSerializer registered (for it or a parent struct) is sent property by property and its NetSerialize is never called (ignored_net_serialize: what it packs beyond its properties is lost). A Replication Graph named for the game net driver is not used under Iris (replication_graph_unused); a session started before Iris was turned on still runs the legacy system (iris_not_running). Notes: Iris off, push model off (Iris then compares every replicated property each update), classes not on the registered subobject list. structs judges named structs directly.',
    whenToUse: ['Before turning Iris on, or after: to find what breaks or slows down when a project moves to Iris.', 'A replicated struct arrives wrong or empty under Iris.'],
    whenNotToUse: ['A Blueprint\'s legacy replication mistakes (audit_replication); Iris should be turned on (configure_iris).'],
    inputProps: { ...SCOPE },
    required: [],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', costLatency: 'interactive',
    exampleInput: { action: 'verify_iris', paths: ['/Game/Weapons'], structs: ['FHitResult'] },
    exampleOutput: { success: true, message: 'Replication checked for Iris (on, 12 replicated classes): problems.', verdict: 'problems', problems: [{ check: 'ignored_net_serialize', count: 1, text: 'Replicated through a struct with its own NetSerialize ...', at: ['BP_Rifle_C.LastShot (ShotData)'] }], irisEnabled: true, replicatedClasses: 12 },
  }),
  buildCoreRecord({
    parentTool: T, action: 'configure_iris', domain: 'networking', family: 'config',
    topics: ['enable iris', 'turn on iris replication', 'disable iris', 'iris push model', 'remove replication graph'],
    summary: 'Turn Iris on (enable, default true) or off for this editor: net.Iris.UseIrisReplication, with push model (pushModel, default on with Iris) and the registered subobject list as default (subObjectList, default on with Iris), each set at no lower rank than it holds. They take on net drivers made after this: the next Play or session. persist also writes them to [SystemSettings] in DefaultEngine.ini, line by line, read back; clearReplicationGraph clears the game net driver\'s ReplicationDriverClassName there, as Iris does not use one. Answers with verify_iris\'s checks (paths, classPaths, structs as there) and the variables changed. IRIS_NOT_BUILT when enabling in a target built without Iris; PERSIST_FAILED when the file cannot be written.',
    whenToUse: ['A project should move to Iris (or back), or verify_iris found a Replication Graph beside it.'],
    whenNotToUse: ['Only checking (verify_iris).'],
    inputProps: {
      enable: bool('Iris on (default true) or off.'),
      pushModel: bool('Push model on or off (default on when enabling).'),
      subObjectList: bool('Replicate subobjects from the registered list by default (default on when enabling).'),
      persist: bool('Also write the settings to DefaultEngine.ini (default false).'),
      clearReplicationGraph: bool('Clear the Replication Graph the game net driver names, for this session and in DefaultEngine.ini (default false).'),
      ...SCOPE,
    },
    required: [],
    outputProps: { ...CHECKS, changed: ROWS('Each console variable set: variable, from, to.'), persisted: STRINGS('Settings written to DefaultEngine.ini.') },
    outputRequired: ['verdict', 'changed'],
    effect: 'write', costLatency: 'interactive',
    exampleInput: { action: 'configure_iris', enable: true, persist: true },
    exampleOutput: { success: true, message: 'Iris on (takes on the next session\'s net drivers): ok.', verdict: 'ok', changed: [{ variable: 'net.Iris.UseIrisReplication', from: '0', to: '1' }], persisted: ['net.Iris.UseIrisReplication', 'net.IsPushModelEnabled', 'net.SubObjects.DefaultUseSubObjectReplicationList'] },
  }),
];
