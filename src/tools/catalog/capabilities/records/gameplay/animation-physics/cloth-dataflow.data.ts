/**
 * Dataflow cloth records: verify_cloth_dataflow (a cloth asset's Dataflow graph as it stands, and the cloth it makes
 * now) and make_cloth_dataflow (a pinned cloth built by a Dataflow graph from a static mesh), answered by the
 * EngineWirePhysics domain pack (plugins/EngineWire/Source/EngineWirePhysics/Private/Cloth/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'deformable';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const TRI_ASPECT = { type: 'number', minimum: 1.2, description: 'As verify_cloth_asset: a triangle longer than this many times its shortest altitude is a sliver (default 20).' };
const PLUGINS = ['ChaosClothAsset', 'ChaosClothAssetDataflowNodes'];

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (no_dataflow, no_terminal, open_inputs, terminal_off, node_errors, empty_output, stale_asset, cloth_problems), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: dead_nodes (nodes that do not feed the terminal), node_warnings; check, count, text, at.'),
  assetPath: STR('The cloth asset.'),
  dataflowPath: STR('Its Dataflow graph.'),
  terminal: STR('The cloth terminal node that builds the asset.'),
  nodes: NUM('Nodes in the graph.'),
  rows: ROWS('One per node: node, type, feedsTerminal, active.'),
  cloth: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description: 'verify_cloth_asset\'s verdict, problems, notes and rows on the cloth the graph makes now.' },
};

export const CLOTH_DATAFLOW_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_cloth_dataflow`, action: 'verify_cloth_dataflow', family: F,
    topics: ['check cloth dataflow', 'dataflow graph cloth', 'cloth asset out of date', 'cloth terminal node', 'panel cloth graph'],
    summary: 'Check a Chaos Cloth asset made by a Dataflow graph, as the graph stands: a cloth terminal (the one the asset names, or the graph\'s only one; no_dataflow, no_terminal), the nodes feeding it with every collection input on the way wired (open_inputs; nodes left over are dead_nodes notes), the graph evaluated afresh into a scratch asset without node errors (node_errors, terminal_off, empty_output; warnings are notes), the asset matching what the graph makes now per LOD in sim and render mesh sizes and weight maps (stale_asset: re-evaluate and save), and verify_cloth_asset\'s checks on that fresh cloth (cloth, cloth_problems). One row per node.',
    whenToUse: ['A Dataflow-built cloth asset behaves differently from its graph, or should be checked after the graph was edited.'],
    whenNotToUse: ['The cloth asset is not built by a graph (verify_cloth_asset).', 'A new Dataflow cloth is wanted (make_cloth_dataflow).'],
    inputProps: { assetPath: STR('The cloth asset.'), maxAspectRatio: TRI_ASPECT },
    required: ['assetPath'],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'], plugins: PLUGINS,
    exampleInput: { action: 'verify_cloth_dataflow', assetPath: '/Game/Cloth/CA_Cape' },
    exampleOutput: { success: true, message: 'CA_Cape: 7 Dataflow nodes; problems.', verdict: 'problems', problems: [{ check: 'stale_asset', count: 1, text: 'The asset differs from what its graph makes now: re-evaluate the terminal and save.' }], terminal: 'ClothAssetTerminal', nodes: 7 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_cloth_dataflow`, action: 'make_cloth_dataflow', family: F,
    topics: ['make dataflow cloth', 'cloth dataflow graph from mesh', 'panel cloth dataflow', 'procedural cloth graph'],
    summary: 'Make a Chaos Cloth asset built by a Dataflow graph from a static mesh, the graph an artist chains in the Dataflow editor and opens there like a hand-made one: Static Mesh Import, a Weight Map node painting MaxDistance (0 for pinPercent of the cloth from its pinSide, top or left, 1 elsewhere, from the imported sim vertices), Simulation Default Config, Max Distance Config (0 to maxDistanceCm), Long Range Attachment (tethers from the pinned vertices) and the Cloth Terminal. The graph (dataflowName, default DF_<name>) and the asset (name, default CA_<mesh>) are saved side by side in path, made unique if taken; with actorName the asset is placed on a cloth component; then verify_cloth_dataflow\'s checks answer. Refused with PIE_ACTIVE, ASSET_NOT_FOUND, INVALID_ARGUMENT, BUILD_FAILED, CLOTH_NOT_BUILT (the EngineWireCloth bridge plugin is off: enable_plugin ChaosClothAsset turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s Dataflow lacks the API Dataflow cloth is written against, before 5.8).',
    whenToUse: ['A mesh should become cloth whose setup stays editable as a Dataflow graph.'],
    whenNotToUse: ['A cloth asset without a graph is enough (make_cloth_asset).', 'An existing Dataflow cloth should be checked (verify_cloth_dataflow).'],
    inputProps: {
      staticMeshPath: STR('The static mesh to make cloth of.'),
      pinPercent: { type: 'number', minimum: 0, maximum: 100, description: 'Pin the vertices in this part of the cloth from the pinned side (default 2).' },
      pinSide: { type: 'string', enum: ['top', 'left'], description: 'top: from the top of the height (default); left: from the -X side.' },
      maxDistanceCm: { type: 'number', minimum: 0, description: 'How far an unpinned vertex may move (default 1000).' },
      path: STR('The folder for the asset and its graph (default /Game/Cloth).'),
      name: STR('The cloth asset name (default CA_<mesh>).'),
      dataflowName: STR('The graph\'s name (default DF_ and the asset name without CA_).'),
      actorName: STR('Also place an actor of this name with a cloth component on the asset.'),
      location: { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description: 'Where the actor goes (default the origin).' },
      maxAspectRatio: TRI_ASPECT,
    },
    required: ['staticMeshPath'],
    outputProps: {
      ...CHECKS, pinnedVertices: NUM('Vertices the MaxDistance map pins.'),
      saved: { type: 'boolean', description: 'The asset and its graph were saved.' }, actorName: STR('The actor placed.'),
    },
    outputRequired: ['verdict', 'assetPath'],
    effect: 'write', latency: 'interactive', resources: 'high', editorStates: ['edit'], plugins: PLUGINS, behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_cloth_dataflow', staticMeshPath: '/Game/Props/SM_Banner', pinSide: 'top', pinPercent: 5, actorName: 'Banner' },
    exampleOutput: { success: true, message: 'Made CA_SM_Banner from the Dataflow graph DF_SM_Banner: 24 pinned; ok.', verdict: 'ok', assetPath: '/Game/Cloth/CA_SM_Banner.CA_SM_Banner', dataflowPath: '/Game/Cloth/DF_SM_Banner.DF_SM_Banner', nodes: 6, pinnedVertices: 24, saved: true },
  }),
];
