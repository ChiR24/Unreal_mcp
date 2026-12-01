#!/usr/bin/env node
/**
 * Chaos Flesh integration tests: make_flesh_asset fills engine shapes with tetrahedra, places one on a deformable
 * solver and record_sim_cache records it (twice, the same); verify_flesh_asset reads the assets.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Flesh_${ts}`;
const JELLY = `Jelly_${ts}`;
const SPHERE = `${FOLDER}/FA_Ball`;
const CYLINDER = `${FOLDER}/FA_Jelly`;

const testCases = [
  // === make_flesh_asset ===
  { scenario: 'ERROR: make_flesh_asset from a mesh that is not there', toolName: 'animation_physics', arguments: { action: 'make_flesh_asset', staticMeshPath: '/Engine/BasicShapes/Nowhere' }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_flesh_asset with a cell far too small for the mesh', toolName: 'animation_physics', arguments: { action: 'make_flesh_asset', staticMeshPath: '/Engine/BasicShapes/Sphere', cellSizeCm: 0.1 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: make_flesh_asset fills the engine sphere', toolName: 'animation_physics', arguments: { action: 'make_flesh_asset', staticMeshPath: '/Engine/BasicShapes/Sphere', path: FOLDER, name: 'FA_Ball', resolution: 10 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound tet mesh' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'unconstrained' }, label: 'nothing pinned, so it would fall' },
    { path: 'structuredContent.result.rows', includesObject: { mesh: 0, islands: 1 }, label: 'one piece' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' }] },
  { scenario: 'CREATE: make_flesh_asset fills the cylinder, pins its base and places it on a solver', toolName: 'animation_physics', arguments: { action: 'make_flesh_asset', staticMeshPath: '/Engine/BasicShapes/Cylinder', path: FOLDER, name: 'FA_Jelly', resolution: 12, pinBottomPercent: 5, actorName: JELLY, location: { x: -32000, y: 0, z: 150 } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound tet mesh' },
    { path: 'structuredContent.result.notes', notIncludes: 'unconstrained', label: 'the base holds it' },
    { path: 'structuredContent.result.actorName', equals: JELLY, label: 'the flesh actor' },
    { path: 'structuredContent.result.solverName', equals: `${JELLY}_Solver`, label: 'its solver' }] },

  // === the placed flesh simulates ===
  { scenario: 'READ: record_sim_cache records the flesh', dependsOn: 'CREATE: make_flesh_asset fills the cylinder, pins its base and places it on a solver', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [JELLY], collectionPath: `${FOLDER}/SC_Jelly`, seconds: 1 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound recording' },
    { path: 'structuredContent.result.rows', includesObject: { cache: JELLY, component: 'FleshComponent' }, label: 'one flesh cache' }] },
  { scenario: 'READ: record_sim_cache again matches the first flesh recording', dependsOn: 'CREATE: make_flesh_asset fills the cylinder, pins its base and places it on a solver', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [JELLY], collectionPath: `${FOLDER}/SC_Jelly2`, seconds: 1, baselinePath: `${FOLDER}/SC_Jelly`, toleranceCm: 0.1 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.regression.verdict', equals: 'matches', label: 'the solver steps the same way' }] },

  // === verify_flesh_asset ===
  { scenario: 'READ: verify_flesh_asset reads the pinned cylinder', toolName: 'animation_physics', arguments: { action: 'verify_flesh_asset', assetPath: CYLINDER }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound' },
    { path: 'structuredContent.result.rows', length: 1, label: 'one tet mesh' }] },
  { scenario: 'READ: verify_flesh_asset under a strict aspect ratio finds slivers', toolName: 'animation_physics', arguments: { action: 'verify_flesh_asset', assetPath: SPHERE, maxAspectRatio: 2 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'sliver' }, label: 'slivers' }] },
  { scenario: 'ERROR: verify_flesh_asset on an asset that is not flesh', toolName: 'animation_physics', arguments: { action: 'verify_flesh_asset', assetPath: '/Engine/BasicShapes/Cube' }, expected: 'error|ASSET_NOT_FOUND' },

  // === CLEANUP ===
  { scenario: 'Cleanup: the flesh actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: JELLY }, expected: 'success|not found' },
  { scenario: 'Cleanup: its solver', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${JELLY}_Solver` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('flesh', testCases, { absentOn: ['FLESH_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED', 'CHAOSFLESH_PLUGIN_NOT_IN_ENGINE', 'CHAOSCACHE_NOT_BUILT', 'CHAOSCACHING_PLUGIN_NOT_IN_ENGINE'] });
