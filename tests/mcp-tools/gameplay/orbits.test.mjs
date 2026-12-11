#!/usr/bin/env node
// animation_physics compile_orbits and audit_orbits: a star with two planets and a moon is compiled into an orbit
// director; the proof holds every periapsis clear, the moon inside its planet's sphere of influence and every pair apart
// over the span, with the outer pair proved by their apsis annuli. The audit of the placed director agrees, also over a
// box of insertion errors. Two bodies sharing one circle the opposite way round, and a comet whose periapsis dives into
// the star, are found (clearance with the instant, impact). A Lambert transfer from the inner planet to the outer one
// arrives where the outer planet is. The kept Play test finds every body where its orbit puts it in the running game,
// and an actor moved off its orbit is found by the audit. Bodies whose labels hold spaces are kept in their Play test
// (quoted) and found there too. Bad requests are refused.
// (tests/mcp-tools/gameplay/orbits.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Orbits_${ts}`;
const BP = `${DIR}/BP_Orbits`;
const BAD = `${DIR}/BP_BadOrbits`;
const SHIP = `${DIR}/BP_Transfer`;
const SUN = `Sun_${ts}`, INNER = `Inner_${ts}`, OUTER = `Outer_${ts}`, MOON = `Moon_${ts}`;
const L1 = `Lone 1 ${ts}`, L2 = `Lone 2 ${ts}`; // labels with spaces: the kept Play test names them quoted
const A = `RingA_${ts}`, B = `RingB_${ts}`, COMET = `Comet_${ts}`, CRAFT = `Craft_${ts}`, FROM = `Home_${ts}`, TO = `Goal_${ts}`;
const MU = 2.7e9; // cm^3/s^2: the inner planet (a = 3000 cm) goes round in about 20 s
const spawn = (name, x, scale = 1) => ({ scenario: `Setup: ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: name, location: { x, y: 0, z: 500 }, scale: { x: scale, y: scale, z: scale } }, expected: 'success' });
const SYSTEM = { centre: SUN, mu: MU, keepOutCm: 50, bodies: [
  { actor: MOON, parent: INNER, altitudeCm: 300, radiusCm: 25 },
  { actor: INNER, semiMajorAxisCm: 3000, eccentricity: 0.1, mu: 1.6e8, radiusCm: 50 },
  { actor: OUTER, semiMajorAxisCm: 6000, eccentricity: 0.05, inclinationDeg: 10, trueAnomalyDeg: 120, radiusCm: 50 },
] };

const testCases = [
  // A level of its own, saved: a kept Play test opens it again.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Orbits_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  spawn(SUN, 0, 4), spawn(INNER, 3000), spawn(OUTER, 6000), spawn(MOON, 3300, 0.5), spawn(A, -3000), spawn(B, 3000), spawn(COMET, 9000), spawn(CRAFT, 0), spawn(FROM, 3000), spawn(TO, 6000),
  { scenario: 'COMPILE: two planets and a moon, placed and proved', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, actorName: `Orbits_${ts}`, ...SYSTEM, keepPlayTest: true }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'orbitTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.director', equals: `Orbits_${ts}`, label: 'placed' },
    { path: 'structuredContent.result.proof.bodies', length: 3, label: 'three bodies' },
    { path: 'structuredContent.result.proof.bodies', includesObject: { actor: MOON, orbits: INNER, semiMajorAxisCm: 350 }, label: 'the moon about the inner planet at its altitude' },
    { path: 'structuredContent.result.proof.pairsByAnnulus', gte: 1, label: 'the planets proved apart by their annuli' },
    { path: 'structuredContent.result.proof.pairsProved', equals: 3, label: 'every pair proved' },
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'Play test kept' },
    { path: 'structuredContent.result.playTest.expect', length: 9, label: 'each body at three game times' },
  ] },
  { scenario: 'RUN: the bodies are where their orbits put them in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:orbitTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: the placed director, over a box of insertion errors', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: BP, actorName: `Orbits_${ts}`, insertionErrorCm: 20, velocityErrorFraction: 0.002 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'still proved' },
    { path: 'structuredContent.result.problems', length: 0, label: 'no problem' },
  ] },
  { scenario: 'Setup: the outer planet moved off its orbit', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: OUTER, location: { x: 0, y: 0, z: 5000 } }, expected: 'success' },
  { scenario: 'AUDIT: the move is found', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: BP, actorName: `Orbits_${ts}` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'placement' }, label: 'placement' },
  ] },
  { scenario: 'COMPILE: one circle run both ways round, and a comet into the star', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BAD, actorName: `Bad_${ts}`, centre: SUN, mu: MU, bodies: [
    { actor: A, semiMajorAxisCm: 3000, radiusCm: 50 },
    { actor: B, semiMajorAxisCm: 3000, inclinationDeg: 180, trueAnomalyDeg: 180, radiusCm: 50 },
    { actor: COMET, periapsisCm: 100, apoapsisCm: 9000, argPeriapsisDeg: 180, trueAnomalyDeg: 180, radiusCm: 50 },
  ] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.proof.problems', includesObject: { check: 'clearance' }, label: 'the meeting found' },
    { path: 'structuredContent.result.proof.problems', includesObject: { check: 'impact' }, label: 'the dive found' },
    { path: 'structuredContent.result.proof.pairs', includesObject: { a: A, b: B, verdict: 'violated' }, label: 'with the instant' },
  ] },
  { scenario: 'COMPILE: a Lambert transfer between the planets', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: SHIP, actorName: `Ship_${ts}`, centre: SUN, mu: MU, bodies: [
    { actor: FROM, semiMajorAxisCm: 3000, eccentricity: 0.1, radiusCm: 50 },
    { actor: TO, semiMajorAxisCm: 6000, eccentricity: 0.05, inclinationDeg: 10, trueAnomalyDeg: 120, radiusCm: 50 },
    { actor: CRAFT, transfer: { from: FROM, to: TO, departSeconds: 0, flightSeconds: 25 }, radiusCm: 10 },
  ] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.transfers', length: 1, label: 'one transfer' },
    { path: 'structuredContent.result.transfers.0.arrivalMissCm', lte: 1, label: 'arrives on the outer planet' },
    { path: 'structuredContent.result.transfers.0.deltaVCmS', gte: 1, label: 'a burn' },
  ] },
  // A fixed centre point given by its surface gravity, run twice as fast as game time, proved over a span asked for.
  spawn(L1, 3000), spawn(L2, -6000),
  { scenario: 'COMPILE: about a fixed point, by surface gravity, at double speed', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: `${DIR}/BP_Fixed`, actorName: `Fixed_${ts}`, centreLocation: { x: 0, y: 20000, z: 500 }, centreRadiusCm: 100, surfaceGravity: MU / 1e4, timeScale: 2, spanSeconds: 10, maxDepth: 14, bodies: [{ actor: L1, semiMajorAxisCm: 3000 }, { actor: L2, semiMajorAxisCm: 6000, trueAnomalyDeg: 180 }], keepPlayTest: true }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'fixedTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.proof.spanSeconds', equals: 10, label: 'over the game seconds asked' },
    { path: 'structuredContent.result.proof.orbitSpanSeconds', equals: 20, label: 'twice as many orbit seconds' },
    { path: 'structuredContent.result.playTest.expect', length: 6, label: 'both bodies, their labels holding spaces, at three game times' },
  ] },
  { scenario: 'RUN: the bodies with spaces in their labels are where their orbits put them', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:fixedTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'ERROR: a moon of a body not listed', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, mu: MU, bodies: [{ actor: MOON, parent: `Nobody_${ts}`, altitudeCm: 100 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a body that is no actor', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, mu: MU, bodies: [{ actor: `Nothing_${ts}`, semiMajorAxisCm: 1000 }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: no pull', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, bodies: [{ actor: INNER, semiMajorAxisCm: 1000 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a hyperbola', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, mu: MU, bodies: [{ actor: INNER, semiMajorAxisCm: 1000, eccentricity: 1.2 }] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a director that is not there', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: BP, actorName: `Nobody_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:orbitTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the fixed-point test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:fixedTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`Orbits_${ts}`, `Bad_${ts}`, `Ship_${ts}`, `Fixed_${ts}`, L1, L2, SUN, INNER, OUTER, MOON, A, B, COMET, CRAFT, FROM, TO] }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR] }, expected: 'success' },
];

runToolTests('orbits', testCases);
