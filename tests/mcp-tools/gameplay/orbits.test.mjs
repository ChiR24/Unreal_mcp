#!/usr/bin/env node
// animation_physics compile_orbits and audit_orbits: a star with two planets and a moon is compiled into an orbit
// director; the proof holds every periapsis clear, the moon inside its planet's sphere of influence and every pair apart
// over the span, with the outer pair proved by their apsis annuli. The audit of the placed director agrees, also over a
// box of insertion errors; over a span of a million seconds it stops at its segment budget or its time budget at once,
// unproved, naming the budget. Two bodies sharing one circle the opposite way round, and a comet whose periapsis dives
// into the star, are found (clearance with the instant, impact). A Lambert transfer from the inner planet to the outer
// one arrives where the outer planet is. The kept Play test finds every body where its orbit puts it in the running
// game, and an actor moved off its orbit is found by the audit. A sungrazer at e = 0.995 is run by the director at the
// three game times where Newton's method from E = M lands tens of kilometres off (M = 0.04, 0.05, 0.06), and its Play
// test passes. Two systems compiled without a blueprintPath get a Blueprint each, and each director still reads back its
// own bodies; a director compiled again under its name with another blueprintPath is replaced by one of that Blueprint
// (the old Blueprint then runs none). A Blueprint another director runs, an actorName another actor holds, a body
// another director already moves (BODY_IN_USE, naming it, nothing written), and an audit that names no director among
// several are refused. A director whose Blueprint lacks the recipe marker (as one compiled before the recipe was
// versioned, with the old Newton graph) is refused by the audit until it is compiled again, and so is one whose
// recompile was undone (the level holds the earlier build, its saved Blueprint the later: BUILD_MISMATCH). Bodies whose labels hold
// spaces are kept in their Play test (quoted) and found there too. Bad requests are refused.
// (tests/mcp-tools/gameplay/orbits.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Orbits_${ts}`;
const BP = `${DIR}/BP_Orbits`;
const BAD = `${DIR}/BP_BadOrbits`;
const SHIP = `${DIR}/BP_Transfer`;
const MOVED = `${DIR}/BP_FixedMoved`; // the fixed-point director's second Blueprint
const SUN = `Sun_${ts}`, INNER = `Inner_${ts}`, OUTER = `Outer_${ts}`, MOON = `Moon_${ts}`;
const L1 = `Lone 1 ${ts}`, L2 = `Lone 2 ${ts}`; // labels with spaces: the kept Play test names them quoted
const A = `RingA_${ts}`, B = `RingB_${ts}`, COMET = `Comet_${ts}`, CRAFT = `Craft_${ts}`, FROM = `Home_${ts}`, TO = `Goal_${ts}`;
const GRAZER = `Grazer_${ts}`;
const OWN = `/Game/Orbits/Orbits_${ts}`; // where a director with no blueprintPath gets its Blueprint (the level's name)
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
  spawn(SUN, 0, 4), spawn(INNER, 3000), spawn(OUTER, 6000), spawn(MOON, 3300, 0.5), spawn(A, -3000), spawn(B, 3000), spawn(COMET, 9000), spawn(CRAFT, 0), spawn(FROM, 3000), spawn(TO, 6000), spawn(GRAZER, 1500),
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
  // The proof's work is bounded: a span of a million seconds (some 300000 of the moon's periods) stops at the budget.
  { scenario: 'AUDIT: a million seconds on a budget of 40 segments, by actorName alone', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Orbits_${ts}`, spanSeconds: 1000000, maxSegments: 40 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'unproved', label: 'unproved' },
    { path: 'structuredContent.result.budgetSpent', equals: 'maxSegments', label: 'the segment budget spent' },
    { path: 'structuredContent.result.maxSegments', equals: 40, label: 'the budget asked' },
    { path: 'structuredContent.result.clearanceSegments', lte: 40, label: 'kept to it' },
    { path: 'structuredContent.result.pairs', includesObject: { a: MOON, verdict: 'unproved', limit: 'maxSegments' }, label: 'each open pair names it' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'unproved' }, label: 'noted' },
    { path: 'structuredContent.result.problems', length: 0, label: 'nothing fails' },
  ] },
  { scenario: 'AUDIT: a million seconds on 100 ms, by blueprintPath alone', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: BP, spanSeconds: 1000000, maxSegments: 1000000, budgetMs: 100 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'unproved', label: 'unproved' },
    { path: 'structuredContent.result.budgetSpent', equals: 'budgetMs', label: 'the time budget spent' },
    { path: 'structuredContent.result.budgetMs', equals: 100, label: 'the budget asked' },
    { path: 'structuredContent.result.pairs', includesObject: { verdict: 'unproved', limit: 'budgetMs' }, label: 'an open pair names it' },
    { path: 'structuredContent.result.elapsedMs', lte: 5000, label: 'answered at once' },
  ] },
  { scenario: 'Setup: the outer planet moved off its orbit', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: OUTER, location: { x: 0, y: 0, z: 5000 } }, expected: 'success' },
  { scenario: 'AUDIT: the move is found', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: BP, actorName: `Orbits_${ts}` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'placement' }, label: 'placement' },
  ] },
  { scenario: 'COMPILE: the same director again, in place, over a million seconds on 40 segments', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, actorName: `Orbits_${ts}`, ...SYSTEM, spanSeconds: 1000000, maxSegments: 40, budgetMs: 60000 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.director', equals: `Orbits_${ts}`, label: 'the same director' },
    { path: 'structuredContent.result.replaced', equals: false, label: 'compiled again in place, not replaced' },
    { path: 'structuredContent.result.verdict', equals: 'unproved', label: 'unproved' },
    { path: 'structuredContent.result.proof.budgetSpent', equals: 'maxSegments', label: 'the segment budget spent' },
    { path: 'structuredContent.result.proof.budgetMs', equals: 60000, label: 'the time budget asked' },
    { path: 'structuredContent.result.proof.problems', length: 0, label: 'the outer planet back on its orbit' },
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
  // A director compiled before the recipe was versioned has no OrbitRecipe in its Blueprint (its graph was the 8-step
  // Newton loop): the audit cannot vouch for what such a graph runs, so it is refused until the director is compiled again.
  { scenario: 'Setup: the transfer director\'s Blueprint without its recipe marker', toolName: 'manage_blueprint', arguments: { action: 'remove_variable', blueprintPath: SHIP, variableName: 'OrbitRecipe' }, expected: 'success' },
  { scenario: 'ERROR: an audit of a director another recipe wrote', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Ship_${ts}` }, expected: 'error|DIRECTOR_OUTDATED', assertions: [
    { path: 'structuredContent.message', includes: 'Compile it again', label: 'says to compile it again' },
  ] },
  { scenario: 'COMPILE: the transfer director again, in place', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: SHIP, actorName: `Ship_${ts}`, centre: SUN, mu: MU, bodies: [
    { actor: FROM, semiMajorAxisCm: 3000, eccentricity: 0.1, radiusCm: 50 },
    { actor: TO, semiMajorAxisCm: 6000, eccentricity: 0.05, inclinationDeg: 10, trueAnomalyDeg: 120, radiusCm: 50 },
    { actor: CRAFT, transfer: { from: FROM, to: TO, departSeconds: 0, flightSeconds: 25 }, radiusCm: 10 },
  ] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.director', equals: `Ship_${ts}`, label: 'the same director' },
    { path: 'structuredContent.result.replaced', equals: false, label: 'in place' },
  ] },
  { scenario: 'AUDIT: the transfer director compiled again is audited', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Ship_${ts}` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.bodies', length: 3, label: 'its three bodies' },
  ] },
  // Undone, the level's director holds the three bodies again while its saved Blueprint holds the two-body system: the
  // director sees the level holds another build than its class, so the audit refuses it (and in Play it moves nothing).
  { scenario: 'COMPILE: the transfer director again, in place, without the craft', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: SHIP, actorName: `Ship_${ts}`, centre: SUN, mu: MU, bodies: [
    { actor: FROM, semiMajorAxisCm: 3000, eccentricity: 0.1, radiusCm: 50 },
    { actor: TO, semiMajorAxisCm: 6000, eccentricity: 0.05, inclinationDeg: 10, trueAnomalyDeg: 120, radiusCm: 50 },
  ] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.replaced', equals: false, label: 'in place' },
  ] },
  { scenario: 'UNDO: the two-body recompile taken back in the level', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.transaction', equals: 'Compile Orbits', label: 'the compile\'s step' },
  ] },
  { scenario: 'ERROR: an audit of a director whose level holds another compile than its Blueprint', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Ship_${ts}` }, expected: 'error|BUILD_MISMATCH', assertions: [
    { path: 'structuredContent.message', includes: 'Compile it again', label: 'says to compile it again' },
  ] },
  { scenario: 'COMPILE: the three-body transfer once more, in place', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: SHIP, actorName: `Ship_${ts}`, centre: SUN, mu: MU, bodies: [
    { actor: FROM, semiMajorAxisCm: 3000, eccentricity: 0.1, radiusCm: 50 },
    { actor: TO, semiMajorAxisCm: 6000, eccentricity: 0.05, inclinationDeg: 10, trueAnomalyDeg: 120, radiusCm: 50 },
    { actor: CRAFT, transfer: { from: FROM, to: TO, departSeconds: 0, flightSeconds: 25 }, radiusCm: 10 },
  ] }, expected: 'success', timeoutMs: 240000 },
  { scenario: 'AUDIT: compiled again, the level and the Blueprint hold one build', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Ship_${ts}` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.bodies', length: 3, label: 'its three bodies' },
  ] },
  // A sungrazer: periapsis 1500 cm, apoapsis 600000 cm (e = 0.995), its Blueprint and director made for it. At timeScale 32
  // the game seconds 1, 2 and 3 are mean anomalies 0.040, 0.050 and 0.060, where an 8-step Newton loop from E = M puts
  // it 34 to 200 km from its orbit; the Play test allows under 1 km (two frames of its motion).
  { scenario: 'COMPILE: a sungrazer at e 0.995 with a director of its own', toolName: 'animation_physics', arguments: { action: 'compile_orbits', actorName: `GrazerOrbits_${ts}`, centre: SUN, mu: MU, timeScale: 32, bodies: [
    { actor: GRAZER, periapsisCm: 1500, apoapsisCm: 600000, meanAnomalyDeg: 1.7188733853924696, radiusCm: 50 },
  ], keepPlayTest: true }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'grazerTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.director', equals: `GrazerOrbits_${ts}`, label: 'placed under its name' },
    { path: 'structuredContent.result.blueprintPath', includes: `${OWN}/BP_GrazerOrbits_${ts}`, label: 'a Blueprint of its own' },
    { path: 'structuredContent.result.proof.bodies', includesObject: { actor: GRAZER, periapsisCm: 1500, apoapsisCm: 600000, eccentricity: 0.995012 }, label: 'the sungrazer\'s orbit' },
    { path: 'structuredContent.result.playTest.expect', length: 3, label: 'at three game times' },
  ] },
  { scenario: 'RUN: the sungrazer is where its orbit puts it near periapsis', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:grazerTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  // A fixed centre point given by its surface gravity, run twice as fast as game time, proved over a span asked for; a
  // second director with no blueprintPath, so a second Blueprint of its own.
  spawn(L1, 3000), spawn(L2, -6000),
  { scenario: 'COMPILE: about a fixed point, by surface gravity, at double speed', toolName: 'animation_physics', arguments: { action: 'compile_orbits', actorName: `Fixed_${ts}`, centreLocation: { x: 0, y: 20000, z: 500 }, centreRadiusCm: 100, surfaceGravity: MU / 1e4, timeScale: 2, spanSeconds: 10, maxDepth: 14, bodies: [{ actor: L1, semiMajorAxisCm: 3000 }, { actor: L2, semiMajorAxisCm: 6000, trueAnomalyDeg: 180 }], keepPlayTest: true }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'fixedTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.proof.spanSeconds', equals: 10, label: 'over the game seconds asked' },
    { path: 'structuredContent.result.proof.orbitSpanSeconds', equals: 20, label: 'twice as many orbit seconds' },
    { path: 'structuredContent.result.blueprintPath', includes: `${OWN}/BP_Fixed_${ts}`, label: 'a Blueprint of its own' },
    { path: 'structuredContent.result.playTest.expect', length: 6, label: 'both bodies, their labels holding spaces, at three game times' },
  ] },
  { scenario: 'RUN: the bodies with spaces in their labels are where their orbits put them', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:fixedTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  // The same director compiled again under its name with another Blueprint: the director that ran the first is replaced
  // by one of the second (not a second director beside it), so the first Blueprint runs none.
  { scenario: 'COMPILE: the fixed-point director again with another blueprintPath', toolName: 'animation_physics', arguments: { action: 'compile_orbits', actorName: `Fixed_${ts}`, blueprintPath: MOVED, centreLocation: { x: 0, y: 20000, z: 500 }, centreRadiusCm: 100, surfaceGravity: MU / 1e4, timeScale: 2, spanSeconds: 10, maxDepth: 14, bodies: [{ actor: L1, semiMajorAxisCm: 3000 }, { actor: L2, semiMajorAxisCm: 6000, trueAnomalyDeg: 180 }] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.director', equals: `Fixed_${ts}`, label: 'under the same name' },
    { path: 'structuredContent.result.replaced', equals: true, label: 'replaced' },
    { path: 'structuredContent.result.blueprintPath', includes: MOVED, label: 'running the Blueprint asked for' },
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
  ] },
  { scenario: 'ERROR: the first Blueprint runs no director any more', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: `${OWN}/BP_Fixed_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'AUDIT: the replacing director runs both bodies', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Fixed_${ts}`, spanSeconds: 10 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.bodies', length: 2, label: 'two bodies' },
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
  ] },
  { scenario: 'ERROR: a body another director already moves', toolName: 'animation_physics', arguments: { action: 'compile_orbits', actorName: `Thief_${ts}`, centreLocation: { x: 0, y: -20000, z: 500 }, mu: MU, bodies: [{ actor: INNER, semiMajorAxisCm: 4000 }] }, expected: 'error|BODY_IN_USE', assertions: [
    { path: 'structuredContent.message', includes: `Orbits_${ts}`, label: 'names the director that moves it' },
  ] },
  { scenario: 'ERROR: the refused compile wrote no Blueprint', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: `${OWN}/BP_Thief_${ts}` }, expected: 'error|BLUEPRINT_NOT_FOUND' },
  { scenario: 'ERROR: a Blueprint another director runs', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, actorName: `Other_${ts}`, centre: SUN, mu: MU, bodies: [{ actor: L1, semiMajorAxisCm: 4000 }] }, expected: 'error|BLUEPRINT_IN_USE' },
  { scenario: 'ERROR: an actorName another actor holds', toolName: 'animation_physics', arguments: { action: 'compile_orbits', actorName: INNER, centre: SUN, mu: MU, bodies: [{ actor: L1, semiMajorAxisCm: 4000 }] }, expected: 'error|ACTOR_NAME_TAKEN' },
  { scenario: 'ERROR: an audit naming no director among several', toolName: 'animation_physics', arguments: { action: 'audit_orbits' }, expected: 'error|AMBIGUOUS_DIRECTOR' },
  { scenario: 'AUDIT: the sungrazer\'s director still runs the sungrazer alone', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `GrazerOrbits_${ts}` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.bodies', length: 1, label: 'one body' },
    { path: 'structuredContent.result.bodies', includesObject: { actor: GRAZER }, label: 'the sungrazer' },
  ] },
  { scenario: 'AUDIT: the first director still runs its own three bodies', toolName: 'animation_physics', arguments: { action: 'audit_orbits', actorName: `Orbits_${ts}` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'proved' },
    { path: 'structuredContent.result.bodies', length: 3, label: 'three bodies' },
    { path: 'structuredContent.result.bodies', includesObject: { actor: MOON, orbits: INNER }, label: 'the moon about the inner planet' },
  ] },
  { scenario: 'ERROR: a moon of a body not listed', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, mu: MU, bodies: [{ actor: MOON, parent: `Nobody_${ts}`, altitudeCm: 100 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a body that is no actor', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, mu: MU, bodies: [{ actor: `Nothing_${ts}`, semiMajorAxisCm: 1000 }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: no pull', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, bodies: [{ actor: INNER, semiMajorAxisCm: 1000 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a hyperbola', toolName: 'animation_physics', arguments: { action: 'compile_orbits', blueprintPath: BP, centre: SUN, mu: MU, bodies: [{ actor: INNER, semiMajorAxisCm: 1000, eccentricity: 1.2 }] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a director that is not there', toolName: 'animation_physics', arguments: { action: 'audit_orbits', blueprintPath: BP, actorName: `Nobody_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:orbitTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the fixed-point test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:fixedTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the sungrazer\'s kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:grazerTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`Orbits_${ts}`, `Bad_${ts}`, `Ship_${ts}`, `Fixed_${ts}`, `GrazerOrbits_${ts}`, L1, L2, SUN, INNER, OUTER, MOON, A, B, COMET, CRAFT, FROM, TO, GRAZER] }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR, OWN], force: true }, expected: 'success' },
];

runToolTests('orbits', testCases);
