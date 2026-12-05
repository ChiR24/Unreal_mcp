#!/usr/bin/env node
/**
 * Dataflow cloth integration tests: make_cloth_dataflow builds a flag from a subdivided sheet through a Dataflow
 * graph, places it and record_sim_cache sees it swing; verify_cloth_dataflow reads the graph and finds an asset with
 * no graph. The cloth actions run in the EngineWireCloth bridge and record_sim_cache in EngineWireChaosCache: a project
 * with either off (or an engine without its plugin) skips that bridge's steps as absent.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/ClothDF_${ts}`;
const SHEET = `DFSheet_${ts}`;
const FLAG = `DFFlag_${ts}`;
const MESH = `${FOLDER}/SM_Sheet`;
const R = 'structuredContent.result';

const testCases = [
  { scenario: 'Setup: a 200 by 120 cm sheet of 16 by 10 vertices', toolName: 'manage_geometry', arguments: { action: 'create_plane', name: SHEET, width: 200, depth: 120, widthSegments: 16, heightSegments: 10, location: { x: 0, y: 81000, z: 0 } }, expected: 'success' },
  { scenario: 'Setup: the sheet as a static mesh', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: SHEET, outputPath: MESH }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'ERROR: make_cloth_dataflow from a mesh that is not there', toolName: 'animation_physics', arguments: { action: 'make_cloth_dataflow', staticMeshPath: '/Engine/BasicShapes/Nowhere' }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'CREATE: make_cloth_dataflow builds a flag pinned on its left and places it', toolName: 'animation_physics', arguments: { action: 'make_cloth_dataflow', staticMeshPath: MESH, path: FOLDER, name: 'CA_Flag', pinSide: 'left', pinPercent: 5, maxDistanceCm: 500, actorName: FLAG, location: { x: 0, y: 81000, z: 300 } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'the graph and its cloth pass' },
    { path: `${R}.nodes`, equals: 6, label: 'import, map, three configs, terminal' },
    { path: `${R}.terminal`, equals: 'ClothAssetTerminal', label: 'built by the cloth terminal' },
    { path: `${R}.dataflowPath`, equals: `${FOLDER}/DF_Flag.DF_Flag`, label: 'the graph beside the asset' },
    { path: `${R}.rows`, includesObject: { node: 'MaxDistanceMap', type: 'FChaosClothAssetWeightMapNode', feedsTerminal: true }, label: 'the painted map feeds the terminal' },
    { path: `${R}.pinnedVertices`, equals: 10, label: 'the left column of the sheet' },
    { path: `${R}.cloth.rows.0.kinematicVertices`, equals: 10, label: 'the solver holds the painted column' },
    { path: `${R}.cloth.rows.0.vertices`, equals: 160, label: '16 by 10 sim vertices' },
    { path: `${R}.saved`, equals: true, label: 'saved' },
    { path: `${R}.actorName`, equals: FLAG, label: 'placed' }] },
  { scenario: 'READ: verify_cloth_dataflow reads the flag\'s graph', toolName: 'animation_physics', arguments: { action: 'verify_cloth_dataflow', assetPath: `${FOLDER}/CA_Flag` }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'not stale, nothing open' },
    { path: `${R}.cloth.verdict`, equals: 'ok', label: 'the fresh cloth passes' }] },
  { scenario: 'READ: verify_cloth_dataflow with a strict aspect ratio finds the fresh cloth\'s slivers', toolName: 'animation_physics', arguments: { action: 'verify_cloth_dataflow', assetPath: `${FOLDER}/CA_Flag`, maxAspectRatio: 1.2 }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'cloth_problems' }, label: 'the cloth checks fail' },
    { path: `${R}.cloth.problems`, includesObject: { check: 'sliver' }, label: 'on slivers' }] },
  { scenario: 'READ: record_sim_cache records the Dataflow flag swinging down', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [FLAG], collectionPath: `${FOLDER}/SC_Flag`, seconds: 1 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.notes`, notIncludes: 'nothing_moved', label: 'the cloth moved' },
    { path: `${R}.rows`, includesObject: { cache: FLAG, component: 'ChaosClothComponent', stillParticles: 10 }, label: 'only the pinned column stays still' }] },
  { scenario: 'CREATE: a second flag gets its own asset and named graph', toolName: 'animation_physics', arguments: { action: 'make_cloth_dataflow', staticMeshPath: MESH, path: FOLDER, name: 'CA_Flag', dataflowName: 'DF_Banner', pinPercent: 0 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.assetPath`, includes: 'CA_Flag1', label: 'a unique asset name' },
    { path: `${R}.dataflowPath`, equals: `${FOLDER}/DF_Banner.DF_Banner`, label: 'the asked graph name' },
    { path: `${R}.pinnedVertices`, equals: 0, label: 'nothing pinned' },
    { path: `${R}.cloth.notes`, includesObject: { check: 'unpinned' }, label: 'the cloth check notes it falls' }] },
  { scenario: 'Setup: a cloth asset made without a graph', toolName: 'animation_physics', arguments: { action: 'make_cloth_asset', path: FOLDER, name: 'CA_Plain', resolution: 4 }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'READ: verify_cloth_dataflow on an asset with no graph', toolName: 'animation_physics', arguments: { action: 'verify_cloth_dataflow', assetPath: `${FOLDER}/CA_Plain` }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems`, includesObject: { check: 'no_dataflow' }, label: 'no graph' }] },
  { scenario: 'ERROR: verify_cloth_dataflow on an asset that is not cloth', toolName: 'animation_physics', arguments: { action: 'verify_cloth_dataflow', assetPath: '/Engine/BasicShapes/Cube' }, expected: 'error|ASSET_NOT_FOUND' },
  ...[FLAG, SHEET].map((name) => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('cloth-dataflow', testCases, { absentOn: ['CLOTH_NOT_BUILT', 'CHAOSCACHE_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED', 'CHAOSCLOTHASSET_PLUGIN_NOT_IN_ENGINE', 'CHAOSCACHING_PLUGIN_NOT_IN_ENGINE'] });
