#!/usr/bin/env node
// manage_ai compile_squad_tactics and audit_squad_tactics: four soldiers in the open and a threat beyond a row of
// walls. The compiled Behavior Tree, EQS cover query, Blackboard and contexts are proved in the engine: each soldier's
// query passes the points and scores the model gives, and picks its point; every pick is hidden from the threat, the
// squad keeps apart, reaches its cover and chooses as close as the best assignment. A retune through every value still
// proves, a spacing too wide for the walls leaves a soldier without cover, and bad requests are refused.
// (tests/mcp-tools/gameplay/compile-squad-tactics.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Squad_${ts}`;
const SOLDIER = `${DIR}/BP_Soldier`;
const TUNED = `${DIR}/BP_Tuned`;
const PLAIN = `${DIR}/BP_Plain`;
const FRESH = `${DIR}/BP_Fresh`;
const TAG = `MCP_Squad_${ts}`;
const BOUNDS = `MCP_SquadNav_${ts}`;
const O = { x: -90000, y: 0, z: 2000 };
const at = (dx, dy, dz = 0) => [O.x + dx, O.y + dy, O.z + dz];
const wall = (i, x, y) => ({ actorName: `MCP_SquadWall${i}_${ts}`, location: { x: O.x + x, y: O.y + y, z: O.z + 60 }, scale: [0.4, 3, 1.2] });
const SQUAD = [at(-800, -1400), at(-800, -1100), at(-800, 1100), at(-800, 1400)];
const THREAT = at(2500, 0);
const PROVED = [
  { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  { path: 'structuredContent.result.proof.rules.wiring.failed', equals: 0, label: 'the assets name each other' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the engine query agrees with the model' },
  { path: 'structuredContent.result.proof.rules.cover.failed', equals: 0, label: 'every pick hidden' },
  { path: 'structuredContent.result.proof.rules.spacing.failed', equals: 0, label: 'kept apart' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.covered', equals: 4, label: 'all four in cover' },
];

const testCases = [
  // A level of its own, saved and without World Partition: a kept Play test opens it again, and all of it is in play.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Squad_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the soldier', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: SOLDIER, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a second soldier', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: TUNED, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a soldier never compiled', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FRESH, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no pawn', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a floor and five walls between the squad and the threat', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_SquadFloor_${ts}`, location: { x: O.x, y: O.y, z: O.z - 50 }, scale: [60, 60, 1] },
    wall(0, 900, -900), wall(1, 900, -300), wall(2, 1000, 300), wall(3, 900, 900), wall(4, 400, 0),
  ] }, expected: 'success' },
  { scenario: 'Setup: nav mesh bounds over the floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: BOUNDS, location: O, extent: { x: 3200, y: 3200, z: 600 } }, expected: 'success' },
  { scenario: 'Setup: build the nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'COMPILE: the squad takes cover, proved', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: SOLDIER, squad: SQUAD, threat: THREAT, threatYaw: 180 }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.createdAssets', length: 5, label: 'Blackboard, query, tree and two contexts' },
    { path: 'structuredContent.result.proof.rules.capacity.failed', equals: 0, label: 'covers as many as the best' },
    { path: 'structuredContent.result.proof.bestProved', equals: true, label: 'the best assignment searched out' },
    { path: 'structuredContent.result.proof.soldiers', length: 4, label: 'a row per soldier' },
  ] },
  { scenario: 'COMPILE: unproved without a scenario', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: SOLDIER }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'unproved', label: 'unproved' },
    { path: 'structuredContent.result.createdAssets', length: 0, label: 'the assets rewritten in place' },
  ] },
  { scenario: 'AUDIT: the squad passes as it stands', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: SQUAD, threat: THREAT, threatYaw: 180, maxGap: 1.2 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'the engine query agrees with the model' },
  ] },
  // Kept as a Play test: two placed soldiers in the running game take cover from the player, who starts at the threat.
  { scenario: 'Setup: the player starts at the threat', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: `MCP_SquadStart_${ts}`, location: { x: THREAT[0], y: THREAT[1], z: THREAT[2] + 100 }, rotation: { pitch: 0, yaw: 180, roll: 0 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: place two soldiers', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: SOLDIER, tags: [TAG] }, actors: [
    { actorName: `MCP_Soldier1_${ts}`, location: { x: SQUAD[0][0], y: SQUAD[0][1], z: SQUAD[0][2] + 90 } },
    { actorName: `MCP_Soldier2_${ts}`, location: { x: SQUAD[2][0], y: SQUAD[2][1], z: SQUAD[2][2] + 90 } },
  ] }, expected: 'success' },
  { scenario: 'COMPILE: again, the placed soldiers kept as a Play test', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: SOLDIER, keepPlayTest: true, playTestHoldSeconds: 8 }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'squadTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'kept' },
    { path: 'structuredContent.result.playTest.holdSeconds', equals: 8, label: 'held 8 s, as playTestHoldSeconds asks' },
    { path: 'structuredContent.result.playTest.expect', length: 2, label: 'one for each soldier' },
    { path: 'structuredContent.result.playTest.expect.0', includes: 'near player within', label: 'within the fighting range of the player' },
  ] },
  { scenario: 'RUN: the soldiers keep to their fighting range in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:squadTest}'], holdSeconds: 6 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Setup: a soldier sent far off the field', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: `MCP_Soldier2_${ts}`, location: { x: O.x - 6000, y: O.y, z: O.z + 90 } }, expected: 'success' },
  { scenario: 'RUN: the kept test catches it', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:squadTest}'], holdSeconds: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.message', includes: `MCP_Soldier2_${ts}`, label: 'on that soldier' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:squadTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the placed soldiers', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`MCP_Soldier1_${ts}`, `MCP_Soldier2_${ts}`] }, expected: 'success' },
  { scenario: 'COMPILE: retuned through every value, proved', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: TUNED, gridSize: 1500, gridSpacing: 100, maxMove: 2000, minThreatDistance: 600, maxThreatDistance: 3500, spacing: 300, crouchHeight: 50, peekHeight: 140, threatEyeHeight: 70, moveWeight: 1.5, peekWeight: 0.8, flankWeight: 0.2, holdSeconds: 4, holdJitter: 0.5, acceptRadius: 60, squad: SQUAD, threat: THREAT, threatYaw: 180, maxGap: 2 }, expected: 'success', timeoutMs: 300000, assertions: [
    ...PROVED,
  ] },
  { scenario: 'COMPILE: spacing too wide for the walls leaves a soldier out', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: TUNED, spacing: 2500, squad: SQUAD, threat: THREAT, threatYaw: 180 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.capacity.failed', gte: 1, label: 'the best covers fewer than the squad' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the engine query still agrees with the model' },
  ] },
  { scenario: 'ERROR: an actor that is no pawn', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: PLAIN }, expected: 'error|NOT_A_PAWN_BLUEPRINT' },
  { scenario: 'ERROR: the threat\'s near range past its far one', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: FRESH, minThreatDistance: 3000, maxThreatDistance: 1000 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a squad of none', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: [], threat: THREAT }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a threat not in the level', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: SQUAD, threat: `MCP_NoSuchThreat_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a soldier never compiled', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: FRESH, squad: SQUAD, threat: THREAT }, expected: 'error|NOT_COMPILED' },
  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOUNDS }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR] }, expected: 'success' },
];

runToolTests('compile-squad-tactics', testCases);
