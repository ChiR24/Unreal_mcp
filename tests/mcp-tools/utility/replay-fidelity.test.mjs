#!/usr/bin/env node
/**
 * Replay fidelity integration tests: two cubes fall onto a floor, one left out of replays and one put in them by
 * fix_replay_coverage. verify_replay records Play mid-fall and plays the recording back: the covered cube is where it
 * was, the other falls again from where the level put it. A watcher facing the cubes checks the killcam view.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FLOOR = `RV_Floor_${ts}`;
const LOOSE = `RV_Loose_${ts}`;
const FIXED = `RV_Fixed_${ts}`;
const WATCH = `RV_Watch_${ts}`;
const X = 56000;
const falling = (actorName) => ({ scenario: `Setup: ${actorName} falls under physics`, toolName: 'control_actor', arguments: {
  action: 'set_component_properties', actorName, componentName: 'StaticMeshComponent0', properties: { Mobility: 'Movable', 'BodyInstance.bSimulatePhysics': true } }, expected: 'success' });

const testCases = [
  { scenario: 'Setup: a floor, two cubes above it and a watcher', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube' }, actors: [
    { actorName: FLOOR, location: { x: X, y: 0, z: -10 }, scale: { x: 20, y: 20, z: 0.2 } },
    { actorName: LOOSE, location: { x: X, y: -200, z: 2000 } },
    { actorName: FIXED, location: { x: X, y: 200, z: 2000 } },
    { actorName: WATCH, location: { x: X - 900, y: 0, z: 100 } }] }, expected: 'success' },
  falling(LOOSE),
  falling(FIXED),
  { scenario: 'Setup: the watcher can move', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: WATCH, componentName: 'StaticMeshComponent0', properties: { Mobility: 'Movable' } }, expected: 'success' },
  { scenario: 'ERROR: verify_replay outside Play', toolName: 'manage_sequence', arguments: { action: 'verify_replay' }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'ERROR: fix_replay_coverage on an actor that is not there', toolName: 'manage_sequence', arguments: { action: 'fix_replay_coverage', actorNames: [`${FIXED}_Missing`] }, expected: 'error|NOT_FOUND' },
  { scenario: 'READ: fix_replay_coverage without apply finds both cubes outside replays', toolName: 'manage_sequence', arguments: { action: 'fix_replay_coverage', actorNames: [LOOSE, FIXED], apply: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'both left out' },
    { path: 'structuredContent.result.found', equals: 2, label: 'two movers' },
    { path: 'structuredContent.result.changed', equals: 0, label: 'nothing changed' }] },
  { scenario: 'UPDATE: fix_replay_coverage puts one cube in replays', toolName: 'manage_sequence', arguments: { action: 'fix_replay_coverage', actorNames: [FIXED] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'covered now' },
    { path: 'structuredContent.result.changed', equals: 1, label: 'one changed' },
    { path: 'structuredContent.result.rows', includesObject: { actor: FIXED, replicates: true, replicatesMovement: true }, label: 'its movement replicates' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'ERROR: fix_replay_coverage during Play', toolName: 'manage_sequence', arguments: { action: 'fix_replay_coverage', actorNames: [LOOSE] }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'ERROR: a killcam check names only the killer', toolName: 'manage_sequence', arguments: { action: 'verify_replay', killer: WATCH }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: the left-out cube is falling', toolName: 'control_actor', arguments: { action: 'sample_motion', actorName: LOOSE, durationSeconds: 1 }, expected: 'success' },
  { scenario: 'ERROR: verify_replay of an actor that is not there', toolName: 'manage_sequence', arguments: { action: 'verify_replay', actorNames: [`${LOOSE}_Missing`] }, expected: 'error|NOT_FOUND' },
  { scenario: 'VERIFY: verify_replay finds only the left-out cube wrong in the replay', toolName: 'manage_sequence', arguments: { action: 'verify_replay', actorNames: [LOOSE, FIXED], seconds: 3, killer: WATCH, victim: FIXED, killcamSeconds: 1 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'a fault found' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'diverged', count: 1 }, label: 'one cube elsewhere in the replay' },
    { path: 'structuredContent.result.problems.0.at.0', includes: LOOSE, label: 'the left-out cube' },
    { path: 'structuredContent.result.rows', includesObject: { actor: LOOSE, replicatesMovement: false, inReplay: true }, label: 'in the replay, but not where it was' },
    { path: 'structuredContent.result.rows', includesObject: { actor: FIXED, replicatesMovement: true, inReplay: true }, label: 'the covered cube' },
    { path: 'structuredContent.result.killcam.victimSeenShare', gte: 0.5, label: 'the killcam shows the victim' },
    { path: 'structuredContent.result.tracked', equals: 3, label: 'the two cubes and the watcher' },
    { path: 'structuredContent.result.replayName', exists: true, label: 'the recording named' }] },
  { scenario: 'ERROR: verify_replay while the replay still plays', toolName: 'manage_sequence', arguments: { action: 'verify_replay' }, expected: 'error|REPLAY_BUSY' },
  { scenario: 'Setup: restart Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  { scenario: 'Setup: start Play again', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'VERIFY: verify_replay with a wide tolerance passes the re-run cube', toolName: 'manage_sequence', arguments: { action: 'verify_replay', actorNames: [LOOSE, FIXED], seconds: 1, intervalSeconds: 0.2, toleranceCm: 5000 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'nothing beyond 50 m' },
    { path: 'structuredContent.result.intervalSeconds', approximately: 0.2, tolerance: 0.001, label: 'sampled every 0.2 s' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'resimulated', count: 1 }, label: 'the left-out cube only falls again in the replay' }] },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  ...[FLOOR, LOOSE, FIXED, WATCH].map((name) => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
];

// 5.0 aborts when it plays a World Partition replay with MassLOD loaded; it refuses with PLAYBACK_UNSAFE_ON_ENGINE.
runToolTests('replay-fidelity', testCases, { absentOn: ['PLAYBACK_UNSAFE_ON_ENGINE'] });
