#!/usr/bin/env node
/**
 * Chaos Cloth asset integration tests: make_cloth_asset builds a curtain and a flag, the flag is placed and
 * record_sim_cache records it swinging (twice, the same); verify_cloth_asset reads the assets.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Cloth_${ts}`;
const FLAG = `Flag_${ts}`;
const CURTAIN = `${FOLDER}/CA_Curtain`;

const testCases = [
  // === make_cloth_asset ===
  { scenario: 'ERROR: make_cloth_asset from a mesh that is not there', toolName: 'animation_physics', arguments: { action: 'make_cloth_asset', staticMeshPath: '/Engine/BasicShapes/Nowhere' }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_cloth_asset pinned on a side that does not exist', toolName: 'animation_physics', arguments: { action: 'make_cloth_asset', pinSide: 'bottom' }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'CREATE: make_cloth_asset hangs a curtain from its top edge', toolName: 'animation_physics', arguments: { action: 'make_cloth_asset', path: FOLDER, name: 'CA_Curtain', sizeCm: { x: 150, y: 200 }, resolution: 15, pinPercent: 2 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound cloth' },
    { path: 'structuredContent.result.pinnedVertices', equals: 16, label: 'the top row pinned' },
    { path: 'structuredContent.result.rows', includesObject: { lod: 0, vertices: 256, triangles: 450, kinematicVertices: 16 }, label: 'the solver holds the top row' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' }] },
  { scenario: 'CREATE: make_cloth_asset makes a flag pinned on its left and places it', toolName: 'animation_physics', arguments: { action: 'make_cloth_asset', path: FOLDER, name: 'CA_Flag', sizeCm: { x: 200, y: 120 }, resolution: 16, pinSide: 'left', maxDistanceCm: 500, actorName: FLAG, location: { x: -34000, y: 0, z: 300 } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound cloth' },
    { path: 'structuredContent.result.pinnedVertices', equals: 17, label: 'the left column pinned' },
    { path: 'structuredContent.result.actorName', equals: FLAG, label: 'placed' }] },

  { scenario: 'CREATE: make_cloth_asset from the flat engine plane pins all of it, and the check says so', toolName: 'animation_physics', arguments: { action: 'make_cloth_asset', staticMeshPath: '/Engine/BasicShapes/Plane', path: FOLDER, name: 'CA_Plane' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'frozen' }, label: 'every vertex is at the top, so none can move' }] },

  // === the placed flag simulates ===
  { scenario: 'READ: record_sim_cache records the flag swinging down', dependsOn: 'CREATE: make_cloth_asset makes a flag pinned on its left and places it', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [FLAG], collectionPath: `${FOLDER}/SC_Flag`, seconds: 1 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound recording' },
    { path: 'structuredContent.result.notes', notIncludes: 'nothing_moved', label: 'the cloth moved' },
    { path: 'structuredContent.result.rows', includesObject: { cache: FLAG, component: 'ChaosClothComponent', stillParticles: 17 }, label: 'only the pinned column stays still' }] },
  { scenario: 'READ: record_sim_cache again matches the first cloth recording', dependsOn: 'CREATE: make_cloth_asset makes a flag pinned on its left and places it', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [FLAG], collectionPath: `${FOLDER}/SC_Flag2`, seconds: 1, baselinePath: `${FOLDER}/SC_Flag`, toleranceCm: 0.1 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.regression.verdict', equals: 'matches', label: 'the solver steps the same way' }] },

  // === verify_cloth_asset ===
  { scenario: 'READ: verify_cloth_asset reads the curtain', toolName: 'animation_physics', arguments: { action: 'verify_cloth_asset', assetPath: CURTAIN }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'no_collision' }, label: 'no physics asset' },
    { path: 'structuredContent.result.lods', equals: 1, label: 'one LOD' }] },
  { scenario: 'READ: verify_cloth_asset under a strict aspect ratio finds slivers', toolName: 'animation_physics', arguments: { action: 'verify_cloth_asset', assetPath: CURTAIN, maxAspectRatio: 1.5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'sliver' }, label: 'slivers' }] },
  { scenario: 'ERROR: verify_cloth_asset on an asset that is not cloth', toolName: 'animation_physics', arguments: { action: 'verify_cloth_asset', assetPath: '/Engine/BasicShapes/Cube' }, expected: 'error|ASSET_NOT_FOUND' },

  // === CLEANUP ===
  { scenario: 'Cleanup: the flag', toolName: 'control_actor', arguments: { action: 'delete', actorName: FLAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('cloth-asset', testCases, { absentOn: ['CLOTH_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED', 'CHAOSCLOTHASSET_PLUGIN_NOT_IN_ENGINE'] });
