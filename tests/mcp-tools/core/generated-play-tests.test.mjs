#!/usr/bin/env node
// Play tests generated from a call's expect and require (McpContracts, McpPlayTests): when every expectation of a call
// that changes the level holds in the editor, the statement is kept as a test of the running game, and control_editor
// run_play_tests plays the level at a fixed step and judges it at every sample. A table with a lamp on it, which keeps
// holding in the game, and a crate that stands high in the editor and falls once the game simulates it. In a level of
// its own, saved, so a check can be kept as a test of it whatever level the editor had open before.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPPlayTestTag_${ts}`;
const FLOOR = `MCP_PlayTestFloor_${ts}`;
const TABLE = `MCP_PlayTestTable_${ts}`;
const LAMP = `MCP_PlayTestLamp_${ts}`;
const CRATE = `MCP_PlayTestCrate_${ts}`;
const BP_FOLDER = '/Game/MCPTest/PlayTests';
const BP_NAME = `BP_PlayCheck_${ts}`;
const BP_PATH = `${BP_FOLDER}/${BP_NAME}`;
const PRINTED = `PlayCheck ran ${ts}`;

const testCases = [
  { scenario: 'Setup: a level of its own, saved', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `PlayTests_${ts}`, levelPath: BP_FOLDER, useWorldPartition: false }, expected: 'success' },
  { scenario: 'Setup: a floor and a table on it', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: FLOOR, location: { x: 1500, y: 1500, z: 0 }, scale: [10, 10, 0.2] },
    { actorName: TABLE, location: { x: 1500, y: 1500, z: 50 }, scale: [2, 1, 0.8] },
  ] }, expected: 'success' },
  // Generated Play tests: a statement that holds in the editor becomes a test of the running game.
  { scenario: 'CREATE: a lamp on the table, and the statement becomes a Play test', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: LAMP, location: { x: 1500, y: 1500, z: 115 }, scale: [0.3, 0.3, 0.5], tags: [TAG] }, options: { expect: [`${LAMP} on ${TABLE}`], require: [`${TABLE} exists`, `not ${LAMP} exists`] }, expected: 'success', captureResult: { key: 'lampTest', fromField: 'receipt.playTest.id' }, assertions: [
    { path: 'structuredContent.receipt.expectations.0.verdict', equals: 'ok', label: 'the lamp rests on the table' },
    { path: 'structuredContent.receipt.playTest.expect.0', equals: `${LAMP} on ${TABLE}`, label: 'the expectation is the test' },
    { path: 'structuredContent.receipt.playTest.invariants.0', equals: `${TABLE} exists`, label: 'the requirement that still holds is kept' },
    { path: 'structuredContent.receipt.playTest.dropped.0.assertion', equals: `not ${LAMP} exists`, label: 'a precondition the call itself changed is left out, with why' },
    { path: 'structuredContent.receipt.playTest.runCall.action', equals: 'run_play_tests', label: 'with the call that runs it' },
  ] },
  { scenario: 'CREATE: a crate held up in the editor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: CRATE, location: { x: 2300, y: 2300, z: 600 }, scale: [0.5, 0.5, 0.5], tags: [TAG] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'UPDATE: the crate is set to simulate, and stands high in the editor', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: CRATE, componentName: 'StaticMeshComponent0', properties: { SimulatePhysics: true } }, options: { expect: [`${CRATE}.location.z > 500`] }, expected: 'success', captureResult: { key: 'crateTest', fromField: 'receipt.playTest.id' }, assertions: [
    { path: 'structuredContent.receipt.expectations.0.verdict', equals: 'ok', label: 'the editor does not step physics' },
    { path: 'structuredContent.receipt.playTest.path', includes: 'Tests/EngineWire/PlayTests/PT_', label: 'a Play test of it is kept' },
  ] },
  { scenario: 'UPDATE: generateTest false keeps no test', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: LAMP, location: { x: 1510, y: 1500, z: 115 } }, options: { expect: [`${LAMP} on ${TABLE}`], generateTest: false }, expected: 'success', assertions: [
    { path: 'structuredContent.receipt.playTest', exists: false, label: 'nothing generated' },
  ] },
  { scenario: 'READ: an expectation that fails in the editor makes no test', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: LAMP, location: { x: 1500, y: 1500, z: 115 } }, options: { expect: [`${LAMP}.location.z > 5000`] }, expected: 'success', assertions: [
    { path: 'structuredContent.receipt.playTest.skipped', exists: true, label: 'skipped, with why' },
  ] },
  { scenario: 'ERROR: generateTest is a boolean', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: LAMP }, options: { expect: [`${LAMP} exists`], generateTest: 'yes' }, expected: 'error|INVALID_OPTIONS' },
  { scenario: 'READ: both tests are listed for this level', toolName: 'control_editor', arguments: { action: 'list_play_tests' }, expected: 'success', captureResult: { key: 'openLevel', fromField: 'result.openLevel' }, assertions: [
    { path: 'structuredContent.result.tests', minLength: 2, label: 'kept tests of the open level' },
    { path: 'structuredContent.result.unloadable', exists: true, label: 'with the kept tests that do not load' },
  ] },
  { scenario: 'READ: only this level\'s tests, by its name', toolName: 'control_editor', arguments: { action: 'list_play_tests', level: '${captured:openLevel}' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tests', minLength: 2, label: 'both are of the open level' },
  ] },
  { scenario: 'READ: no tests for a level that has none', toolName: 'control_editor', arguments: { action: 'list_play_tests', level: `/Game/NoSuchLevel_${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tests', length: 0, label: 'none' },
  ] },
  { scenario: 'RUN: the lamp stays on the table in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:lampTest}'], holdSeconds: 2, fps: 30 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.results.0.assertions.0.verdict', equals: 'ok', label: 'held at every sample' },
    { path: 'structuredContent.result.results.0.assertions.0.samples', gte: 4, label: 'judged at several game times' },
  ] },
  { scenario: 'RUN: the crate falls in the running game, so its test fails', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:crateTest}'], holdSeconds: 2 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.assertions.0.verdict', equals: 'failed', label: 'the crate is no longer high' },
    { path: 'structuredContent.result.results.0.assertions.0.failedAt', gte: 0, label: 'with the game time it failed at' },
  ] },
  // A trajectory over game time t: the crate, off the floor's edge, falls freely from 600 (z = 600 - g t^2 / 2, g 980),
  // reaches below 300 at some time in its window, and is below its start at 1 s.
  { scenario: 'RUN: the crate follows free fall over game time', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`during 0.1..0.6: ${CRATE}.location.z in 600 - 490 * t * t - 40 .. 600 - 490 * t * t + 40`, `eventually 0.5..1: ${CRATE}.location.z < 300`, `at 1: ${CRATE}.location.z < 500`], holdSeconds: 0.5, fps: 60 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.results.0.assertions.0.samples', gte: 10, label: 'the fall judged at every frame of its window' },
    { path: 'structuredContent.result.results.0.assertions.2.samples', equals: 1, label: 'at judges one sample' },
  ] },
  { scenario: 'RUN: a trajectory the crate does not follow fails at the time it leaves it', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`during 0.1..0.6: ${CRATE}.location.z in 600 - 100 * t - 20 .. 600 - 100 * t + 20`], holdSeconds: 0.5, fps: 60 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.assertions.0.failedAt', gte: 0.1, label: 'failed inside its window' },
  ] },
  // Input: the player's pawn is still until W is pressed, moves while it is held, and stops after.
  { scenario: 'RUN: the player moves while W is held, and only then', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [
    'during 0.1..0.45: abs(player.MovementComponent.Velocity.X) + abs(player.MovementComponent.Velocity.Y) < 1',
    'eventually 0.6..1: abs(player.MovementComponent.Velocity.X) + abs(player.MovementComponent.Velocity.Y) > 100',
    'eventually 1.2..1.8: abs(player.MovementComponent.Velocity.X) + abs(player.MovementComponent.Velocity.Y) < 1',
  ], input: [{ key: 'W', at: 0.5, holdSeconds: 0.5 }], holdSeconds: 0.5, fps: 30 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'ERROR: an input that names no key', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: ['player exists'], input: [{ key: 'NoSuchKey', at: 1 }] }, expected: 'error|INVALID_ARGUMENT' },
  // Runtime behaviour: what the running game logs, judged there alone (inPlay), counted since Play began.
  { scenario: 'CREATE: what the game logs as it starts is left to its Play test', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: TABLE, location: { x: 1500, y: 1500, z: 50 } }, options: { expect: [`${TABLE} exists`, 'inPlay logged "up for play" == 1', `inPlay logged "MCP_NeverLogged_${ts}"`] }, expected: 'success', captureResult: { key: 'logTest', fromField: 'receipt.playTest.id' }, assertions: [
    { path: 'structuredContent.receipt.expectations.1.verdict', equals: 'deferred', label: 'not judged in the editor' },
    { path: 'structuredContent.receipt.playTest.expect.1', equals: 'inPlay logged "up for play" == 1', label: 'kept for the game' },
  ] },
  { scenario: 'RUN: the world came up for play once, and the line never logged fails', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:logTest}'], holdSeconds: 1 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail, for the line never logged' },
    { path: 'structuredContent.result.results.0.assertions.1.verdict', equals: 'ok', label: 'logged once since Play began' },
    { path: 'structuredContent.result.results.0.assertions.2.verdict', equals: 'failed', label: 'never logged' },
  ] },
  { scenario: 'DELETE: the log test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:logTest}' }, expected: 'success' },
  { scenario: 'ERROR: an unknown test id', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['PT_000000000000'] }, expected: 'error|NOT_FOUND' },

  // Logic written into a Blueprint is checked in the running game, not only compiled: write_graph_from_code answers the
  // run_play_tests call that judges what its events print, and run_play_tests judges assertions given to it.
  { scenario: 'Setup: an actor Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: BP_NAME, savePath: BP_FOLDER, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'CREATE: logic written as code answers the Play check of what it prints', toolName: 'manage_blueprint', arguments: { action: 'write_graph_from_code', blueprintPath: BP_PATH, code: `(event EventBeginPlay\n  (Development|PrintString "${PRINTED}"))` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.compiled', equals: true, label: 'it compiles' },
    { path: 'structuredContent.result.checkInPlay.nextCall.action', equals: 'run_play_tests', label: 'the check that it runs' },
    { path: 'structuredContent.result.checkInPlay.nextCall.params.assertions.0', equals: `logged "${PRINTED}" >= 1`, label: 'judging what BeginPlay prints' },
    { path: 'structuredContent.result.checkInPlay.why', includes: 'Play world only', label: 'none is in the level yet, so the check brings one' },
    { path: 'structuredContent.result.checkInPlay.nextCall.params.spawn.0.class', includes: BP_NAME, label: 'of this Blueprint' },
  ] },
  // The check spawns its own instance into the Play world alone: a task that forbids placing the Blueprint can still see it run.
  { scenario: 'READ: the Play check spawns the Blueprint into Play only and sees BeginPlay print', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "${PRINTED}" >= 1`], spawn: [{ class: BP_PATH, location: [1500, 1700, 100] }], holdSeconds: 1 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'it ran in the game' },
  ] },
  // The same code again, with no node ids in it: its PrintString is a new node, so the write removes the old one and
  // needs replace (destructive scope, explicit consent).
  { scenario: 'READ: the spawn left nothing in the level', toolName: 'manage_blueprint', arguments: { action: 'write_graph_from_code', replace: true, blueprintPath: BP_PATH, code: `(event EventBeginPlay\n  (Development|PrintString "${PRINTED}"))` }, consent: { capability: 'blueprint.write_graph_from_code', acknowledge: 'explicit' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.checkInPlay.nextCall.params.spawn.0.class', includes: BP_NAME, label: 'still no instance in the level, so the check still brings one' },
  ] },
  { scenario: 'ERROR: spawn names a class that is no actor', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "${PRINTED}" >= 1`], spawn: [{ class: '/Script/Engine.StaticMesh' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: spawn without assertions', toolName: 'control_editor', arguments: { action: 'run_play_tests', spawn: [{ class: BP_PATH }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: an instance of it in the level', toolName: 'control_actor', arguments: { action: 'spawn_blueprint', blueprintPath: BP_PATH, actorName: `MCP_PlayCheck_${ts}`, location: { x: 1500, y: 1700, z: 100 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'READ: the Play check sees BeginPlay print', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "${PRINTED}" >= 1`], holdSeconds: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'it ran in the game' },
    { path: 'structuredContent.result.keptId', exists: false, label: 'nothing kept without keep' },
  ] },
  { scenario: 'READ: a text the game never prints fails the check', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "never printed ${ts}" >= 1`], holdSeconds: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'it did not run that' },
  ] },
  { scenario: 'CREATE: keep makes the check a test of the level', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "${PRINTED}" >= 1`], keep: true, holdSeconds: 1 }, expected: 'success', captureResult: { key: 'printTest', fromField: 'result.keptId' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'it passed' },
    { path: 'structuredContent.result.keptId', exists: true, label: 'and is kept' },
    { path: 'structuredContent.result.kept', equals: true, label: 'the level is saved, so it could be kept' },
  ] },
  { scenario: 'RUN: the kept test holds for the 1 s it was proved over, not the default 3 s', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:printTest}'] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'it still passes' },
    { path: 'structuredContent.result.results.0.gameSeconds', lte: 2, label: 'over the hold the keeping call gave' },
  ] },
  { scenario: 'ERROR: an assertion that does not parse is refused, not left out of the run', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "${PRINTED}" >= 1`, 'Lamp.Intensity >> 5'], holdSeconds: 1 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: noWarnings reads a reply the game does not make, so it is refused', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [`logged "${PRINTED}" >= 1`, 'noWarnings'], holdSeconds: 1 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: ids and assertions at once', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:printTest}'], assertions: [`logged "${PRINTED}" >= 1`] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DELETE: the kept print test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:printTest}' }, expected: 'success' },

  // Cleanup: both tests, and the scene by its tag.
  { scenario: 'DELETE: the lamp test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:lampTest}' }, expected: 'success' },
  { scenario: 'DELETE: the crate test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:crateTest}' }, expected: 'success' },
  { scenario: 'ERROR: a deleted test is gone', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:lampTest}' }, expected: 'error|NOT_FOUND' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'DELETE: the Blueprint and the level', toolName: 'manage_asset', arguments: { action: 'delete', paths: [BP_PATH, `${BP_FOLDER}/PlayTests_${ts}`], force: true }, expected: 'success', assertions: [
    { path: 'structuredContent.data.details.deletedCount', equals: 2, label: 'both are gone' },
  ] },
];

runToolTests('generated-play-tests', testCases, {});
