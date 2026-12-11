#!/usr/bin/env node
// animation_physics compile_flight and audit_flight: a box flown as a Navion-like light aircraft (its mass and inertia
// set on the Chaos body) trims for level flight at 5364 cm/s with every mode inside MIL-F-8785C Level 1 and every
// 300 cm/s sharp-edged gust proved to stay below the stall; the kept Play test finds it in steady level flight in the
// running game. The audit of the placed director agrees, finds a 2000 cm/s gust that stalls it, and judges another
// phase. An aircraft with almost no pitch, roll and yaw damping is found outside Level 1, and tuned back inside it.
// Too slow a trim speed, an unknown derivative and missing actors are refused; a box refused for too slow a trim speed
// is left as it was (not simulating, its mass not overridden), and inertia no rigid body can have is refused up front.
// The level's changes are one undo step: the director Blueprint is saved before it opens.
// (tests/mcp-tools/gameplay/flight.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Flight_${ts}`;
const BP = `${DIR}/BP_Flight`;
const LOOSE = `${DIR}/BP_Loose`;
const PLANE = `Plane_${ts}`, OTHER = `Loose_${ts}`, STALL = `Stall_${ts}`;
const spawn = (name, y) => ({ scenario: `Setup: ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: name, location: { x: 0, y, z: 20000 }, scale: { x: 8, y: 1, z: 1 } }, expected: 'success' });
const NAVION = {
  speedCms: 5364, wingAreaCm2: 170940, chordCm: 173.7, spanCm: 1018, maxThrustN: 3000, airDensityKgM3: 1.225, massKg: 1247.4,
  inertiaKgCm2: [14209000, 40675000, 47860000], stallAlphaDeg: 15.5, maxElevatorDeg: 20, maxAileronDeg: 20, maxRudderDeg: 20,
  derivatives: { CL0: 0.41, CD0: 0.0347705, K: 0.0906 },
};
const LOOSE_DERIVATIVES = { CL0: 0.41, CD0: 0.0347705, K: 0.0906, Cmq: -1.5, Clp: -0.06, Cnr: -0.012 };

const testCases = [
  // A level of its own, saved: a kept Play test opens it again.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Flight_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  spawn(PLANE, 0), spawn(OTHER, 5000), spawn(STALL, 10000),
  { scenario: 'COMPILE: a light aircraft, trimmed, judged and gust-proved', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, blueprintPath: BP, actorName: `Flight_${ts}`, ...NAVION, category: 'B', gustCms: 300, keepPlayTest: true, playTestHoldSeconds: 3.5, toleranceCm: 10 }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'flightTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.director', equals: `Flight_${ts}`, label: 'placed' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step for the level (the Blueprint saved outside it)' },
    { path: 'structuredContent.result.proof.trim.trimmed', equals: true, label: 'trimmed' },
    { path: 'structuredContent.result.proof.mass.massKg', equals: 1247.4, label: 'the body\'s mass read back' },
    { path: 'structuredContent.result.proof.modes', includesObject: { mode: 'short_period', met: true }, label: 'short period inside Level 1' },
    { path: 'structuredContent.result.proof.modes', includesObject: { mode: 'dutch_roll', met: true }, label: 'Dutch roll inside Level 1' },
    { path: 'structuredContent.result.proof.modes', length: 5, label: 'five modes' },
    { path: 'structuredContent.result.proof.gust.verdict', equals: 'proved', label: 'every 300 cm/s gust proved' },
    { path: 'structuredContent.result.proof.gust.alphaHiDeg', lte: 15.5, label: 'below the stall' },
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'Play test kept' },
    { path: 'structuredContent.result.playTest.expect', length: 3, label: 'level flight at three game times' },
  ] },
  { scenario: 'RUN: the aircraft holds steady level flight in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:flightTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: the placed director, read back', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: BP, actorName: `Flight_${ts}`, category: 'B' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'ok' },
    { path: 'structuredContent.result.trim.speedCms', equals: 5364, label: 'at the trim speed it holds' },
    { path: 'structuredContent.result.problems', length: 0, label: 'no problem' },
  ] },
  { scenario: 'AUDIT: a 2000 cm/s gust stalls it', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: BP, actorName: `Flight_${ts}`, gustCms: 2000 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'gust' }, label: 'the gust found' },
    { path: 'structuredContent.result.gust.verdict', equals: 'violated', label: 'violated, flown' },
  ] },
  { scenario: 'AUDIT: judged for approach and landing at a faster speed', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: BP, actorName: `Flight_${ts}`, category: 'C', speedCms: 6000 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.category', equals: 'C', label: 'category C' },
    { path: 'structuredContent.result.trim.speedCms', equals: 6000, label: 'at the speed asked' },
  ] },
  { scenario: 'COMPILE: almost no damping is found outside Level 1', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: OTHER, blueprintPath: LOOSE, actorName: `Loose_${ts}d`, ...NAVION, derivatives: LOOSE_DERIVATIVES }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.proof.problems', includesObject: { check: 'flying_qualities' }, label: 'flying qualities' },
  ] },
  { scenario: 'COMPILE: tuned back inside Level 1', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: OTHER, blueprintPath: LOOSE, actorName: `Loose_${ts}d`, ...NAVION, derivatives: LOOSE_DERIVATIVES, tune: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'ok' },
    { path: 'structuredContent.result.tuned', minLength: 1, label: 'derivatives moved' },
  ] },
  { scenario: 'ERROR: too slow to fly level', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, blueprintPath: BP, ...NAVION, speedCms: 1500 }, expected: 'error|NO_TRIM' },
  // The trim needs the prepared body's mass and inertia; a refusal takes the preparation back.
  { scenario: 'ERROR: a fresh box too slow to fly level', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: STALL, blueprintPath: BP, ...NAVION, speedCms: 1500 }, expected: 'error|NO_TRIM', assertions: [
    { path: 'structuredContent.message', includes: 'left as it was', label: 'the refusal says the body is unchanged' }] },
  { scenario: 'VERIFY: the refused box does not simulate', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: STALL, componentName: 'StaticMeshComponent0', propertyName: 'BodyInstance.bSimulatePhysics' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: false, label: 'simulation not left on' }] },
  { scenario: 'VERIFY: the refused box keeps its own mass', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: STALL, componentName: 'StaticMeshComponent0', propertyName: 'BodyInstance.bOverrideMass' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: false, label: 'the mass override taken back' }] },
  { scenario: 'ERROR: inertia no rigid body can have', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: STALL, blueprintPath: BP, ...NAVION, inertiaKgCm2: [100, 100, 500] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'triangle inequality', label: 'named before anything is changed' }] },
  { scenario: 'ERROR: a derivative the model does not have', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, blueprintPath: BP, ...NAVION, derivatives: { Cxx: 1 } }, expected: 'error|UNDECLARED_PARAMETER' },
  { scenario: 'ERROR: an aircraft that is no actor', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: `Nothing_${ts}`, blueprintPath: BP, ...NAVION }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a director that is not there', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: BP, actorName: `Nobody_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:flightTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`Flight_${ts}`, `Loose_${ts}d`, PLANE, OTHER, STALL] }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR] }, expected: 'success' },
];

runToolTests('flight', testCases);
