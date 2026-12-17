#!/usr/bin/env node
// animation_physics compile_flight and audit_flight: a box flown as a Navion-like light aircraft (its mass and inertia
// set on the Chaos body) trims for level flight at 5364 cm/s with every mode inside MIL-F-8785C Level 1 and every
// 300 cm/s sharp-edged gust proved to stay below the stall; the kept Play test finds it in steady level flight in the
// running game. The audit of the placed director agrees, finds a 2000 cm/s gust that stalls it, and judges another
// phase. An aircraft with almost no pitch, roll and yaw damping is found outside Level 1, and tuned back inside it; its
// director compiled again into a Blueprint at another path is replaced in place, so one director of that name remains.
// Too slow a trim speed, an unknown derivative and missing actors are refused; a box refused for too slow a trim speed
// is left as it was (not simulating, its mass not overridden), and inertia no rigid body can have is refused up front.
// The level's changes are one undo step: the director Blueprint is saved before it opens. Two aircraft compiled one
// after the other with the default director and Blueprint each get their own (<aircraft>_Flight), so the first one's
// kept Play test still finds it flying at its own trim after the second compile; an audit naming no director is told
// there are two, and a compile that would take another aircraft's director or share its Blueprint is refused.
// An aircraft made as a Blueprint (an Actor Blueprint whose root is a mesh it adds, made with manage_blueprint) is
// compiled and flies; an edit of its hull taken back reruns its construction script, which makes its root anew, and it
// still flies, since the director takes its body from the aircraft when Play begins. A second director for an aircraft
// another director flies is refused before anything is written. The first aircraft moved into a sublevel, its director
// left in the persistent level, is compiled again: its director is replaced in the aircraft's level under its name (the
// engine will not save a level whose actor refers to an actor of another level), the open level then saves, and the
// aircraft flies there. (tests/mcp-tools/gameplay/flight.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Flight_${ts}`;
const BP = `${DIR}/BP_Flight`;
const LOOSE = `${DIR}/BP_Loose`, LOOSE2 = `${DIR}/BP_Loose2`;
const CRAFT_BP = `${DIR}/BP_Craft`; // an aircraft made as a Blueprint: its root is a mesh the Blueprint adds
const PLANE = `Plane_${ts}`, OTHER = `Loose_${ts}`, STALL = `Stall_${ts}`, WING = `Wing_${ts}`, GLIDER = `Glider_${ts}`, CRAFT = `Craft_${ts}`;
const OWN = `/Game/Flight/Flight_${ts}`; // the default Blueprints' folder: /Game/Flight/<level>
const SUB = `FlightSub_${ts}`; // a sublevel the first aircraft is moved into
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
  spawn(PLANE, 0), spawn(OTHER, 5000), spawn(STALL, 10000), spawn(WING, 15000), spawn(GLIDER, 20000),
  { scenario: 'COMPILE: a light aircraft, trimmed, judged and gust-proved', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, blueprintPath: BP, actorName: `Flight_${ts}`, ...NAVION, category: 'B', gustCms: 300, proofSeconds: 280, keepPlayTest: true, playTestHoldSeconds: 3.5, toleranceCm: 10 }, expected: 'success', timeoutMs: 330000, captureResult: { key: 'flightTest', fromField: 'result.playTest.id' }, assertions: [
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
    { path: 'structuredContent.result.proof.gust.seconds', lte: 120, label: 'inside its budget' },
    { path: 'structuredContent.result.proof.frame.mode', equals: 'roll', label: 'the roll mode bounds the frame step' },
    { path: 'structuredContent.result.proof.frame.stepBoundSeconds', gte: 0.1, label: 'far above a 20 fps frame' },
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
  { scenario: 'AUDIT: a 2000 cm/s gust stalls it', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: BP, actorName: `Flight_${ts}`, gustCms: 2000, proofSeconds: 60 }, expected: 'success', timeoutMs: 120000, assertions: [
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
  // The director compiled again under its name into a Blueprint at another path replaces the one placed.
  { scenario: 'COMPILE: the same director into a Blueprint at another path replaces it', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: OTHER, blueprintPath: LOOSE2, actorName: `Loose_${ts}d`, ...NAVION, derivatives: LOOSE_DERIVATIVES, tune: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.director', equals: `Loose_${ts}d`, label: 'under the same name' },
    { path: 'structuredContent.result.blueprintPath', equals: `${LOOSE2}.BP_Loose2`, label: 'running the Blueprint asked for' },
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'ok' },
  ] },
  { scenario: 'ERROR: no director of the earlier Blueprint answers to that name', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: LOOSE, actorName: `Loose_${ts}d` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: two directors are placed, not three', toolName: 'animation_physics', arguments: { action: 'audit_flight' }, expected: 'error|AMBIGUOUS_DIRECTOR', assertions: [
    { path: 'structuredContent.message', includes: '2 flight directors are placed', label: 'the replaced one is gone' }] },
  // Two aircraft, each compiled with the default director and Blueprint: each gets its own, at its own trim speed.
  { scenario: 'COMPILE: a first aircraft with the default director', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: WING, ...NAVION, keepPlayTest: true, playTestHoldSeconds: 3.5 }, expected: 'success', timeoutMs: 120000, captureResult: { key: 'wingTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.director', equals: `${WING}_Flight`, label: 'a director named for the aircraft' },
    { path: 'structuredContent.result.blueprintPath', equals: `${OWN}/BP_${WING}_Flight.BP_${WING}_Flight`, label: 'a Blueprint of its own' },
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'Play test kept' },
  ] },
  { scenario: 'COMPILE: a second aircraft at another speed, with the default director', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: GLIDER, ...NAVION, speedCms: 6000, keepPlayTest: true, playTestHoldSeconds: 3.5 }, expected: 'success', timeoutMs: 120000, captureResult: { key: 'gliderTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.director', equals: `${GLIDER}_Flight`, label: 'a director of its own' },
    { path: 'structuredContent.result.blueprintPath', equals: `${OWN}/BP_${GLIDER}_Flight.BP_${GLIDER}_Flight`, label: 'and a Blueprint of its own' },
    { path: 'structuredContent.result.proof.trim.speedCms', equals: 6000, label: 'trimmed at its own speed' },
  ] },
  { scenario: 'RUN: the first aircraft still flies at its own trim after the second compile', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:wingTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'RUN: and the second at its own', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:gliderTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: the first aircraft\'s director by name alone', toolName: 'animation_physics', arguments: { action: 'audit_flight', actorName: `${WING}_Flight` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.director', equals: `${WING}_Flight`, label: 'that director' },
    { path: 'structuredContent.result.trim.speedCms', equals: 5364, label: 'at its own trim speed' },
  ] },
  { scenario: 'ERROR: an audit naming no director, with several placed', toolName: 'animation_physics', arguments: { action: 'audit_flight' }, expected: 'error|AMBIGUOUS_DIRECTOR' },
  { scenario: 'ERROR: the first aircraft\'s director taken for another aircraft', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: GLIDER, actorName: `${WING}_Flight`, blueprintPath: `${OWN}/BP_${WING}_Flight`, ...NAVION }, expected: 'error|DIRECTOR_IN_USE' },
  { scenario: 'ERROR: a Blueprint that already serves another director', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, actorName: `Shared_${ts}`, blueprintPath: `${OWN}/BP_${WING}_Flight`, ...NAVION }, expected: 'error|BLUEPRINT_IN_USE' },
  // The first aircraft moved into a sublevel, its director left in the persistent level.
  { scenario: 'Setup: a sublevel, always loaded', toolName: 'manage_level_structure', arguments: { action: 'create_sublevel', sublevelName: SUB, sublevelPath: DIR, streamingMethod: 'AlwaysLoaded', save: true }, expected: 'success' },
  { scenario: 'Setup: the first aircraft moved into it, its director left in the persistent level', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [WING], levelPath: `${DIR}/${SUB}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.moved', includes: WING, label: 'the aircraft moved, its label kept' }] },
  { scenario: 'COMPILE: the moved aircraft, its director replaced in the aircraft\'s level', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: WING, ...NAVION, keepPlayTest: true, playTestHoldSeconds: 3.5 }, expected: 'success', timeoutMs: 120000, captureResult: { key: 'wingSubTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.director', equals: `${WING}_Flight`, label: 'under its own name' },
    { path: 'structuredContent.result.blueprintPath', equals: `${OWN}/BP_${WING}_Flight.BP_${WING}_Flight`, label: 'on its own Blueprint' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'VERIFY: one director, standing in the aircraft\'s sublevel', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `${WING}_Flight` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.actors', length: 1, label: 'the old director taken away, not left beside the new one' },
    { path: 'structuredContent.result.actors.0.path', includes: `/${SUB}.${SUB}:PersistentLevel.`, label: 'in the sublevel' }] },
  { scenario: 'ACTION: the open level saves, no actor of it referring to one in the sublevel', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'RUN: the moved aircraft holds steady level flight in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:wingSubTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  // An aircraft made as a Blueprint: an Actor Blueprint whose root is a mesh it adds, placed stretched like the boxes.
  { scenario: 'Setup: an aircraft Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: CRAFT_BP, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: its hull, a cube the Blueprint adds', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: CRAFT_BP, componentClass: 'StaticMeshComponent', componentName: 'Hull', meshPath: '/Engine/BasicShapes/Cube.Cube' }, expected: 'success' },
  { scenario: 'Setup: the hull made its root', toolName: 'manage_blueprint', arguments: { action: 'reparent_scs_component', blueprintPath: CRAFT_BP, componentName: 'Hull', makeRoot: true }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: the Blueprint aircraft placed', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: CRAFT_BP, actorName: CRAFT, location: { x: 0, y: 25000, z: 20000 }, scale: { x: 8, y: 1, z: 1 } }, expected: 'success' },
  { scenario: 'COMPILE: the Blueprint aircraft, with the default director', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: CRAFT, ...NAVION, keepPlayTest: true, playTestHoldSeconds: 3.5 }, expected: 'success', timeoutMs: 120000, captureResult: { key: 'craftTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.director', equals: `${CRAFT}_Flight`, label: 'a director named for it' },
    { path: 'structuredContent.result.blueprintPath', equals: `${OWN}/BP_${CRAFT}_Flight.BP_${CRAFT}_Flight`, label: 'a Blueprint of its own' },
    { path: 'structuredContent.result.proof.trim.trimmed', equals: true, label: 'trimmed' },
    { path: 'structuredContent.result.proof.mass.massKg', equals: 1247.4, label: 'the mass set on the hull, read back' },
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'Play test kept' },
  ] },
  { scenario: 'VERIFY: the hull the Blueprint added is the body that simulates', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: CRAFT, componentName: 'Hull', propertyName: 'BodyInstance.bSimulatePhysics' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: true, label: 'simulating' }] },
  { scenario: 'RUN: the Blueprint aircraft holds steady level flight in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:craftTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  // An undone edit of the hull reruns the Blueprint's construction script, which makes the hull anew.
  { scenario: 'Setup: an edit of the hull', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: CRAFT, componentName: 'Hull', propertyName: 'bCastShadow', value: false }, expected: 'success', foldTwin: false },
  { scenario: 'UNDO: the edit taken back, the construction script run again', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.transaction', equals: 'Set Component Properties', label: 'the hull edit' }] },
  { scenario: 'RUN: the Blueprint aircraft still flies with its hull made anew', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:craftTest}'] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'ERROR: a second director for an aircraft another director flies', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: CRAFT, actorName: `Second_${ts}`, ...NAVION }, expected: 'error|AIRCRAFT_FLOWN', assertions: [
    { path: 'structuredContent.message', includes: `${CRAFT}_Flight`, label: 'the director flying it named' }] },
  { scenario: 'VERIFY: the refused compile wrote no Blueprint', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${OWN}/BP_Second_${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing written' }] },
  { scenario: 'ERROR: a director name another actor answers to', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, actorName: STALL, blueprintPath: BP, ...NAVION }, expected: 'error|ACTOR_NAME_TAKEN' },
  { scenario: 'ERROR: too slow to fly level', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, blueprintPath: BP, actorName: `Flight_${ts}`, ...NAVION, speedCms: 1500 }, expected: 'error|NO_TRIM' },
  // The trim needs the prepared body's mass and inertia; a refusal takes the preparation back.
  { scenario: 'ERROR: a fresh box too slow to fly level', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: STALL, blueprintPath: `${DIR}/BP_Stall`, ...NAVION, speedCms: 1500 }, expected: 'error|NO_TRIM', assertions: [
    { path: 'structuredContent.message', includes: 'left as it was', label: 'the refusal says the body is unchanged' }] },
  { scenario: 'VERIFY: the refused box does not simulate', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: STALL, componentName: 'StaticMeshComponent0', propertyName: 'BodyInstance.bSimulatePhysics' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: false, label: 'simulation not left on' }] },
  { scenario: 'VERIFY: the refused box keeps its own mass', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: STALL, componentName: 'StaticMeshComponent0', propertyName: 'BodyInstance.bOverrideMass' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: false, label: 'the mass override taken back' }] },
  { scenario: 'ERROR: inertia no rigid body can have', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: STALL, blueprintPath: `${DIR}/BP_Stall`, ...NAVION, inertiaKgCm2: [100, 100, 500] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'triangle inequality', label: 'named before anything is changed' }] },
  { scenario: 'ERROR: a derivative the model does not have', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: PLANE, blueprintPath: BP, ...NAVION, derivatives: { Cxx: 1 } }, expected: 'error|UNDECLARED_PARAMETER' },
  { scenario: 'ERROR: an aircraft that is no actor', toolName: 'animation_physics', arguments: { action: 'compile_flight', aircraft: `Nothing_${ts}`, blueprintPath: BP, ...NAVION }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a director that is not there', toolName: 'animation_physics', arguments: { action: 'audit_flight', blueprintPath: BP, actorName: `Nobody_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:flightTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the first aircraft\'s kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:wingTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the second aircraft\'s kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:gliderTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprint aircraft\'s kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:craftTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the moved aircraft\'s kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:wingSubTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the actors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`Flight_${ts}`, `Loose_${ts}d`, `${WING}_Flight`, `${GLIDER}_Flight`, `${CRAFT}_Flight`, PLANE, OTHER, STALL, WING, GLIDER, CRAFT] }, expected: 'success' },
  { scenario: 'Cleanup: the sublevel', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: `${DIR}/${SUB}`, discardUnsaved: true }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR, OWN] }, expected: 'success' },
];

runToolTests('flight', testCases);
