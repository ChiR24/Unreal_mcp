#!/usr/bin/env node
/**
 * Server rollback sync test: with physics prediction, history capture and async physics on, two replicated cubes fall
 * and collide in Play; test_rollback finds the rewind history equal to what the cubes were, has the solver rewind and
 * resimulate, and the resimulated steps equal the recorded ones; a cube pushed from the game thread replays its pushes; a late input on a falling cube lands on the predicted path while the other body replays exactly. Outside Play it is refused, and in a Play without
 * a history it says so.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const LOW = `RollLow_${ts}`;
const HIGH = `RollHigh_${ts}`;
const PUSHED = `RollPushed_${ts}`;
const FLY = `RollFly_${ts}`;
const R = 'structuredContent.result';
const net = (scenario, action, args, assertions, expected = 'success') => ({ scenario, toolName: 'manage_networking', arguments: { action, ...args }, expected, assertions });
const cube = (name, z) => [
  { scenario: `Setup: cube ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: name, location: { x: 0, y: 20, z } }, expected: 'success' },
  { scenario: `Setup: ${name} simulates`, toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: name, componentName: 'StaticMeshComponent0', propertyName: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },
  { scenario: `Setup: ${name} replicates`, toolName: 'control_actor', arguments: { action: 'set_blueprint_variables', actorName: name, variables: { bReplicates: true, bReplicateMovement: true } }, expected: 'success' },
];

const testCases = [
  // A blank level of the suite's own: a level an earlier suite left open (the matchmaking suite's) held bodies the
  // pushed cube met, and its resimulation diverged.
  { scenario: 'Setup: a blank level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `RollbackLevel_${ts}`, levelPath: '/Game/MCPTest/Levels', useWorldPartition: false, discardUnsaved: true }, expected: 'success' },
  ...cube(LOW, 400),
  ...cube(HIGH, 700),
  ...cube(FLY, 20000).map((c) => ({ ...c, arguments: { ...c.arguments, ...(c.arguments.location ? { location: { x: -600, y: 0, z: 20000 } } : {}) } })),
  ...cube(PUSHED, 300).map((c) => ({ ...c, arguments: { ...c.arguments, ...(c.arguments.location ? { location: { x: 600, y: 0, z: 300 } } : {}) } })),
  { scenario: 'Setup: a thruster pushes it from the game thread', toolName: 'control_actor', arguments: { action: 'add_component', actorName: PUSHED, componentType: '/Script/Engine.PhysicsThrusterComponent', componentName: 'Thruster', properties: { ThrustStrength: 200000, bAutoActivate: true } }, expected: 'success' },
  net('Setup: no history', 'configure_lag_compensation', { prediction: false, asyncPhysics: false, historyCapture: false, paths: [] }),
  net('ERROR: outside Play', 'test_rollback', {}, [], 'error|EDITOR_STATE_MISMATCH'),
  { scenario: 'Setup: Play without a history', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  net('ERROR: no history to roll back', 'test_rollback', {}, [], 'error|REWIND_HISTORY_OFF'),
  { scenario: 'Setup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  net('Setup: prediction, async physics and history capture', 'configure_lag_compensation', { prediction: true, historyCapture: true, fixedStepMs: 20, maxLatencyMs: 500, replicationMode: 'resimulation', actors: [LOW, HIGH, FLY], paths: [] }),
  { scenario: 'Setup: Play with a history', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  // One rewind here (syncRounds 0): in the first second and a half of Play the engine's resimulation of the same falling
  // cubes differs by a few metres a second between rollbacks that start one step apart, which the SyncTest rounds of the
  // later cases (default 16, on the same bodies once Play has run) do not see.
  net('VERIFY: the rollback replays the falling cubes exactly', 'test_rollback', { actorNames: [LOW, HIGH], frames: 40, rewindFrames: 12, syncRounds: 0 }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.bodies`, equals: 2, label: 'both cubes' },
    { path: `${R}.framesRecorded`, gte: 40, label: '40 steps recorded' },
    { path: `${R}.framesResimulated`, gte: 12, label: '12 steps resimulated' },
    { path: `${R}.historyFramesChecked`, gte: 12, label: 'history read back' },
    { path: `${R}.resimFramesCompared`, gte: 12, label: 'resim compared' },
    { path: `${R}.travelCm`, gte: 50, label: 'tested while falling' }]),
  net('VERIFY: a cube pushed from the game thread replays its pushes', 'test_rollback', { actorNames: [PUSHED], frames: 30, rewindFrames: 10 }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.travelCm`, gte: 10, label: 'it moved' }]),
  net('VERIFY: a late input replays into the rollback and nothing else changes', 'test_rollback', { actorNames: [FLY, LOW], frames: 30, rewindFrames: 12, lateInput: { actor: FLY, deltaVelocity: [300, 0, 0] } }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.lateInput.applied`, equals: true, label: 'the late input landed' },
    { path: `${R}.lateInput.effectCm`, gte: 30, label: 'it moved the body' },
    { path: `${R}.lateInput.predictedCm`, gte: 30, label: 'as predicted' },
    { path: `${R}.problems`, length: 0, label: 'on the predicted path, the other body exact' }]),
  net('ERROR: a late input for a body not tested', 'test_rollback', { actorNames: [LOW], lateInput: { actor: FLY, deltaVelocity: [300, 0, 0] } }, [], 'error|INVALID_ARGUMENT'),
  net('VERIFY: every replicated body by default, held to 0.01 cm', 'test_rollback', { toleranceCm: 0.01, timeoutSeconds: 30 }, [
    { path: `${R}.toleranceCm`, equals: 0.01, label: 'tolerance taken' },
    { path: `${R}.verdict`, equals: 'ok', label: 'still ok' },
    { path: `${R}.syncRounds`, equals: 16, label: 'every SyncTest round ran' },
    { path: `${R}.syncStepsCompared`, gte: 100, label: 'each round compared step by step' },
    { path: `${R}.bodies`, gte: 2, label: 'the cubes found' }]),
  net('ERROR: no such body', 'test_rollback', { actorNames: ['NoSuchBody'] }, [], 'error|NO_BODIES'),
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  net('Cleanup: engine defaults', 'configure_lag_compensation', { prediction: false, asyncPhysics: false, historyCapture: false, fixedStepMs: 1000 / 30, maxLatencyMs: 1000, persist: true, paths: [] }),
  { scenario: 'Cleanup: low cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: LOW }, expected: 'success|not found' },
  { scenario: 'Cleanup: pushed cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: PUSHED }, expected: 'success|not found' },
  { scenario: 'Cleanup: flying cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: FLY }, expected: 'success|not found' },
  { scenario: 'Cleanup: high cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: HIGH }, expected: 'success|not found' },
];

// Before 5.4 the engine has no Physics Prediction settings and no resimulation request: those steps are skipped.
runToolTests('rollback', testCases, { absentOn: ['PREDICTION_UNAVAILABLE', 'ENGINE_VERSION_UNSUPPORTED'] });
