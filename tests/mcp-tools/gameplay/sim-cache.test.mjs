#!/usr/bin/env node
/**
 * Chaos cache integration tests: three boxes fall onto a floor; record_sim_cache records them from the first frame of
 * its own Play, records them again against the first recording (the regression run matches), then one box is moved
 * and the next run differs; verify_sim_cache and compare_sim_cache read the collections.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `McpSimCache_${ts}`;
const FOLDER = `/Game/MCPTest/SimCache_${ts}`;
const BASE = `${FOLDER}/SC_Base`;
const SAME = `${FOLDER}/SC_Same`;
const MOVED = `${FOLDER}/SC_Moved`;
const X = -30000;
const n = (name) => `${name}_${ts}`;
const BOXES = [n('BoxA'), n('BoxB'), n('BoxC')];

const testCases = [
  { scenario: 'Setup: a floor and three boxes above it', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG, 'mcp.placement.ok'] }, actors: [
    { actorName: n('Floor'), location: { x: X, y: 0, z: -50 }, scale: [20, 20, 1] },
    { actorName: BOXES[0], location: { x: X, y: 0, z: 200 }, rotation: { pitch: 0, yaw: 0, roll: 0 } },
    { actorName: BOXES[1], location: { x: X + 30, y: 10, z: 330 }, rotation: { pitch: 10, yaw: 25, roll: 5 } },
    { actorName: BOXES[2], location: { x: X + 60, y: 20, z: 460 }, rotation: { pitch: 20, yaw: 50, roll: 10 } },
  ] }, expected: 'success' },
  ...BOXES.map((box) => ({ scenario: `Setup: ${box} simulates physics`, toolName: 'animation_physics', arguments: { action: 'setup_physics_simulation', actorName: box }, expected: 'success' })),

  // === record_sim_cache ===
  { scenario: 'ERROR: record_sim_cache with no actors', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: record_sim_cache with an actor that is not there', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: [n('Nowhere')] }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: record_sim_cache against a baseline that is not there', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: BOXES, baselinePath: `${FOLDER}/SC_Nowhere` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'CREATE: record_sim_cache records the boxes falling', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: BOXES, collectionPath: BASE, seconds: 1.5, fps: 60, maxSpeedCmS: 5000, save: true }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'a sound recording' },
    { path: 'structuredContent.result.caches', equals: 3, label: 'one cache per box' },
    { path: 'structuredContent.result.rows', includesObject: { cache: BOXES[2], component: 'StaticMeshComponent', particles: 1 }, label: 'each box is one rigid particle' },
    { path: 'structuredContent.result.saved', equals: true, label: 'the collection is saved' }] },
  { scenario: 'ERROR: record_sim_cache into its own baseline', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: BOXES, collectionPath: BASE, baselinePath: BASE }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: record_sim_cache again matches the first recording', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: BOXES, collectionPath: SAME, seconds: 1.5, baselinePath: BASE, toleranceCm: 0.1 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound, and the same motion' },
    { path: 'structuredContent.result.regression.verdict', equals: 'matches', label: 'the same scene steps the same way' }] },
  { scenario: 'Setup: move the top box', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: BOXES[2], location: { x: X + 65, y: 20, z: 460 } }, expected: 'success' },
  { scenario: 'READ: record_sim_cache after the move differs from the baseline', toolName: 'animation_physics', arguments: { action: 'record_sim_cache', actorNames: BOXES, collectionPath: MOVED, seconds: 1.5, baselinePath: BASE }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'differs', label: 'the motion changed' },
    { path: 'structuredContent.result.regression.comparison', includesObject: { cache: BOXES[2], verdict: 'differs' }, label: 'the moved box differs' }] },

  // === verify_sim_cache ===
  { scenario: 'READ: verify_sim_cache reads the baseline', toolName: 'animation_physics', arguments: { action: 'verify_sim_cache', collectionPath: BASE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound' },
    { path: 'structuredContent.result.caches', equals: 3, label: 'three caches' }] },
  { scenario: 'READ: verify_sim_cache flags an explosion under a low speed limit, and checks playback on an actor', toolName: 'animation_physics', arguments: { action: 'verify_sim_cache', collectionPath: BASE, cacheName: BOXES[2], actorName: BOXES[2], maxSpeedCmS: 10 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.problems', includesObject: { check: 'explosion' }, label: 'faster than 10 cm/s' },
    { path: 'structuredContent.result.problems', notIncludes: 'incompatible', label: 'the cache plays back on its box' },
    { path: 'structuredContent.result.caches', equals: 1, label: 'only the one cache' }] },
  { scenario: 'ERROR: verify_sim_cache on a collection that is not there', toolName: 'animation_physics', arguments: { action: 'verify_sim_cache', collectionPath: `${FOLDER}/SC_Nowhere` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: verify_sim_cache on a cache that is not there', toolName: 'animation_physics', arguments: { action: 'verify_sim_cache', collectionPath: BASE, cacheName: n('Nowhere') }, expected: 'error|NOT_FOUND' },

  // === compare_sim_cache ===
  { scenario: 'READ: compare_sim_cache finds the two plain runs the same', toolName: 'animation_physics', arguments: { action: 'compare_sim_cache', baselinePath: BASE, candidatePath: SAME }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'matches', label: 'matches' },
    { path: 'structuredContent.result.comparison', length: 3, label: 'three caches compared' }] },
  { scenario: 'READ: compare_sim_cache on the moved box, within a huge tolerance', toolName: 'animation_physics', arguments: { action: 'compare_sim_cache', baselinePath: BASE, candidatePath: MOVED, cacheName: BOXES[2], toleranceCm: 100000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'matches', label: 'everything within a kilometre' },
    { path: 'structuredContent.result.comparison', length: 1, label: 'one cache compared' }] },
  { scenario: 'ERROR: compare_sim_cache with a candidate that is not there', toolName: 'animation_physics', arguments: { action: 'compare_sim_cache', baselinePath: BASE, candidatePath: `${FOLDER}/SC_Nowhere` }, expected: 'error|ASSET_NOT_FOUND' },

  // === CLEANUP ===
  { scenario: 'Cleanup: the boxes and the floor', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the collections', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('sim-cache', testCases, { absentOn: ['CHAOSCACHE_NOT_BUILT', 'ENGINE_VERSION_UNSUPPORTED', 'CHAOSCACHING_PLUGIN_NOT_IN_ENGINE'] });
