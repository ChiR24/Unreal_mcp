/**
 * Chaos deformable body records: flesh assets (verify_flesh_asset, make_flesh_asset) and cloth assets
 * (verify_cloth_asset, make_cloth_asset), answered by the EngineWirePhysics domain pack
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Flesh/ and Cloth/). The checks read the
 * asset's data the way the Chaos solver reads it, so a problem found here is one the simulation would hit.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'deformable';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const MAX_ASPECT = { type: 'number', minimum: 1.5, description: 'A tetrahedron whose longest edge is more than this many times its shortest altitude is a sliver (default 25; a regular tetrahedron is 1.22).' };

const FLESH_CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (empty, bad_index, non_finite, degenerate, inverted, sliver), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: unused_vertices, islands, unconstrained; check, count, text, at.'),
  asset: STR('The flesh asset read.'),
  tetrahedra: NUM('Tetrahedra in the asset.'),
  vertices: NUM('Vertices in the asset.'),
  volumeCm3: NUM('The volume the tetrahedra fill.'),
  kinematicVertices: NUM('Vertices the solver holds (bone weights, or the older bone bindings).'),
  positionTargets: NUM('Position targets (springs) in the asset.'),
  rows: ROWS('One per tet mesh: mesh, tetrahedra, volumeCm3, minQuality (1 regular, 0 flat), worstAspectRatio, orientation (positive or negative signed volume), islands.'),
};

const CLOTH_CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (empty, bad_index, non_finite, degenerate, sliver, frozen), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: unpinned, unused_vertices, islands, no_collision, lod_grows; check, count, text, at.'),
  asset: STR('The cloth asset read.'),
  lods: NUM('Simulated LODs.'),
  rows: ROWS('One per LOD: lod, vertices, triangles, kinematicVertices, areaCm2, minEdgeCm, maxEdgeCm, worstAspectRatio, islands, tethers, weightMaps.'),
};
const TRI_ASPECT = { type: 'number', minimum: 1.2, description: 'A triangle whose longest edge is more than this many times its shortest altitude is a sliver (default 20; an equilateral triangle is 1.15).' };

export const DEFORMABLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_flesh_asset`, action: 'verify_flesh_asset', family: F,
    topics: ['check flesh asset', 'chaos flesh tet mesh', 'tetrahedral mesh quality', 'inverted tetrahedra', 'muscle simulation check', 'deformable body check'],
    summary: 'Check a Chaos Flesh asset\'s tetrahedral mesh, changing nothing, the way the deformable solver reads it (one finite element per tetrahedron). Problems: empty, bad_index (a tet naming a missing or repeated vertex), non_finite, degenerate (no volume: a singular element), inverted (turned the other way from the rest of its mesh: folded through its neighbours), sliver (aspect ratio over maxAspectRatio: stiff and jittery). Notes: unused_vertices, islands (pieces sharing no vertex), unconstrained (no kinematic vertex or position target, so the body falls). Refused with ASSET_NOT_FOUND, FLESH_NOT_BUILT (the EngineWireFlesh bridge plugin is off: enable_plugin ChaosFlesh turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosFlesh lacks the API the bridge is written against).',
    whenToUse: ['A flesh asset (muscle, fat, soft body) should be checked before it is simulated or shipped.'],
    whenNotToUse: ['A recorded flesh simulation should be checked (verify_sim_cache).', 'There is no flesh asset yet (make_flesh_asset).'],
    inputProps: {
      assetPath: STR('The flesh asset.'),
      maxAspectRatio: MAX_ASPECT,
    },
    required: ['assetPath'],
    outputProps: FLESH_CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'], plugins: ['ChaosFlesh'],
    exampleInput: { action: 'verify_flesh_asset', assetPath: '/Game/Flesh/FA_Bicep' },
    exampleOutput: { success: true, message: '/Game/Flesh/FA_Bicep.FA_Bicep: 4120 tetrahedra; ok.', verdict: 'ok', tetrahedra: 4120, kinematicVertices: 64, rows: [{ mesh: 0, tetrahedra: 4120, minQuality: 0.18, worstAspectRatio: 7.4 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_flesh_asset`, action: 'make_flesh_asset', family: F,
    topics: ['make flesh asset', 'tetrahedralize mesh', 'tet mesh from static mesh', 'soft body from mesh', 'isosurface stuffing', 'create chaos flesh'],
    summary: 'Make a Chaos Flesh asset from a static mesh: its inside (where the winding number passes one half, so a mesh with small holes still has one) is filled with tetrahedra by isosurface stuffing, the engine\'s tet mesher, on resolution cells across the longest side (or cellSizeCm), cut at the mesh\'s own surface. pinBottomPercent makes the lowest vertices kinematic so the body stands. The asset is saved; with actorName a flesh actor is placed on it with a deformable solver of its own (record_sim_cache can then record it); then verify_flesh_asset\'s checks answer. Refused with PIE_ACTIVE, ASSET_NOT_FOUND, INVALID_ARGUMENT, NO_VOLUME, FLESH_NOT_BUILT (the EngineWireFlesh bridge plugin is off: enable_plugin ChaosFlesh turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosFlesh lacks the API the bridge is written against).',
    whenToUse: ['A mesh should become a simulated soft body (flesh, fat, a jelly prop).'],
    whenNotToUse: ['The flesh asset exists and only needs checking (verify_flesh_asset).'],
    inputProps: {
      staticMeshPath: STR('The static mesh whose inside is filled.'),
      path: STR('The folder for the asset (default /Game/Flesh).'),
      name: STR('The asset name (default FA_<mesh>); an existing name gets a number.'),
      resolution: { type: 'number', minimum: 2, maximum: 128, description: 'Lattice cells along the mesh\'s longest side (default 12).' },
      cellSizeCm: { type: 'number', minimum: 0.01, description: 'The cell size instead of resolution (1 to 256 cells along the longest side).' },
      pinBottomPercent: { type: 'number', minimum: 0, maximum: 100, description: 'Make the vertices in this bottom part of the height kinematic (default 0: none).' },
      actorName: STR('Also place a flesh actor of this name on the asset, with a deformable solver (<name>_Solver).'),
      location: { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description: 'Where the actor goes (default the origin).' },
      maxAspectRatio: MAX_ASPECT,
    },
    required: ['staticMeshPath'],
    outputProps: {
      ...FLESH_CHECKS,
      assetPath: STR('The asset made.'), cellSizeCm: NUM('The cell size used.'), pinnedVertices: NUM('Vertices made kinematic.'),
      saved: { type: 'boolean', description: 'The asset was saved.' },
      actorName: STR('The flesh actor placed.'), solverName: STR('Its deformable solver actor.'), placeError: STR('Why nothing was placed when only one of the two could be spawned.'),
    },
    outputRequired: ['verdict', 'assetPath'],
    effect: 'write', latency: 'interactive', resources: 'high', editorStates: ['edit'], plugins: ['ChaosFlesh'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_flesh_asset', staticMeshPath: '/Game/Meshes/SM_Jelly', resolution: 16, pinBottomPercent: 5, actorName: 'Jelly' },
    exampleOutput: { success: true, message: 'Made /Game/Flesh/FA_SM_Jelly.FA_SM_Jelly: 2950 tetrahedra at 6.3 cm cells, 81 pinned; ok.', verdict: 'ok', assetPath: '/Game/Flesh/FA_SM_Jelly.FA_SM_Jelly', tetrahedra: 2950, pinnedVertices: 81, saved: true, actorName: 'Jelly' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.verify_cloth_asset`, action: 'verify_cloth_asset', family: F,
    topics: ['check cloth asset', 'chaos cloth asset check', 'cloth sim mesh quality', 'cloth max distance', 'cloth pinned vertices', 'cloth lod check'],
    summary: 'Check a Chaos Cloth asset, changing nothing, from what the cloth solver is fed: each LOD\'s simulation mesh, weight maps and vertex sets, and the LOD\'s config. A vertex is kinematic where the solver makes it so (MaxDistance, the weighted property over its map, under 0.1 cm, or in the KinematicVertices3D set). Problems: empty, bad_index, non_finite, degenerate (triangles with no area), sliver (aspect ratio over maxAspectRatio), frozen (every vertex kinematic: the cloth never moves). Notes: unpinned (nothing holds it, so it falls away), unused_vertices, islands, no_collision (no physics asset), lod_grows. Refused with ASSET_NOT_FOUND, CLOTH_NOT_BUILT (the EngineWireCloth bridge plugin is off: enable_plugin ChaosClothAsset turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosClothAsset lacks the API the bridge is written against).',
    whenToUse: ['A cloth asset (a garment, a flag, a curtain) should be checked before it is simulated or shipped.'],
    whenNotToUse: ['A recorded cloth simulation should be checked (verify_sim_cache).', 'There is no cloth asset yet (make_cloth_asset).'],
    inputProps: {
      assetPath: STR('The cloth asset.'),
      maxAspectRatio: TRI_ASPECT,
    },
    required: ['assetPath'],
    outputProps: CLOTH_CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'], plugins: ['ChaosClothAsset'],
    exampleInput: { action: 'verify_cloth_asset', assetPath: '/Game/Cloth/CA_Cape' },
    exampleOutput: { success: true, message: '/Game/Cloth/CA_Cape.CA_Cape: 2 LODs; ok.', verdict: 'ok', lods: 2, rows: [{ lod: 0, vertices: 1840, triangles: 3502, kinematicVertices: 46 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_cloth_asset`, action: 'make_cloth_asset', family: F,
    topics: ['make cloth asset', 'create chaos cloth', 'cloth from static mesh', 'make curtain', 'make flag', 'hanging cloth panel'],
    summary: 'Make a Chaos Cloth asset from a static mesh, or an upright panel (sizeCm across with resolution quads along each side), with the engine\'s cloth tools: the simulation mesh welded on position, bound to the root bone, the same mesh rendered, the engine\'s default cloth config, a MaxDistance map that pins pinPercent of the cloth from its pinSide (top: a curtain; left: a flag that swings down), the rest free to move maxDistanceCm, and long range tethers from the pinned vertices. The asset is built and saved; with actorName it is placed on an actor\'s cloth component (record_sim_cache can then record it); then verify_cloth_asset\'s checks answer. Refused with PIE_ACTIVE, ASSET_NOT_FOUND, INVALID_ARGUMENT, BUILD_FAILED, CLOTH_NOT_BUILT (the EngineWireCloth bridge plugin is off: enable_plugin ChaosClothAsset turns it on) or ENGINE_VERSION_UNSUPPORTED (this engine\'s ChaosClothAsset lacks the API the bridge is written against).',
    whenToUse: ['A mesh or a simple panel should become simulated cloth.'],
    whenNotToUse: ['The cloth asset exists and only needs checking (verify_cloth_asset).'],
    inputProps: {
      staticMeshPath: STR('The static mesh to make cloth of (default: a hanging panel).'),
      sizeCm: { type: 'object', additionalProperties: false, properties: { x: { type: 'number', minimum: 1 }, y: { type: 'number', minimum: 1 } }, description: 'The panel\'s width (x) and height (y), default 200 by 200.' },
      resolution: { type: 'number', minimum: 1, maximum: 200, description: 'Quads along each side of the panel (default 20).' },
      pinPercent: { type: 'number', minimum: 0, maximum: 100, description: 'Pin the vertices in this part of the cloth from the pinned side (default 2: the edge).' },
      pinSide: { type: 'string', enum: ['top', 'left'], description: 'top: pin from the top of the height (a curtain, default); left: from the -X side of the width (a flag).' },
      maxDistanceCm: { type: 'number', minimum: 0, description: 'How far an unpinned vertex may move from its skinned place (default 1000).' },
      path: STR('The folder for the asset (default /Game/Cloth).'),
      name: STR('The asset name (default CA_<mesh> or CA_Panel); an existing name gets a number.'),
      actorName: STR('Also place an actor of this name with a cloth component on the asset.'),
      location: { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description: 'Where the actor goes (default the origin).' },
      maxAspectRatio: TRI_ASPECT,
    },
    required: [],
    outputProps: {
      ...CLOTH_CHECKS,
      assetPath: STR('The asset made.'), pinnedVertices: NUM('Vertices pinned by the MaxDistance map.'),
      saved: { type: 'boolean', description: 'The asset was saved.' }, actorName: STR('The actor placed.'),
    },
    outputRequired: ['verdict', 'assetPath'],
    effect: 'write', latency: 'interactive', resources: 'high', editorStates: ['edit'], plugins: ['ChaosClothAsset'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_cloth_asset', sizeCm: { x: 300, y: 250 }, resolution: 30, actorName: 'Curtain', location: { x: 0, y: 0, z: 100 } },
    exampleOutput: { success: true, message: 'Made /Game/Cloth/CA_Panel.CA_Panel: 961 sim vertices, 31 pinned; ok.', verdict: 'ok', assetPath: '/Game/Cloth/CA_Panel.CA_Panel', pinnedVertices: 31, saved: true, actorName: 'Curtain' },
  }),
];
