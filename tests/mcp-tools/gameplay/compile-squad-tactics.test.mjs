#!/usr/bin/env node
// manage_ai compile_squad_tactics and audit_squad_tactics: four soldiers in the open and a threat beyond a row of
// walls. The compiled Behavior Tree, EQS cover query, Blackboard and contexts are proved in the engine: each soldier's
// query passes the points and scores the model gives, and picks its point; every pick is hidden from the threat, the
// squad keeps apart, reaches its cover and chooses as close as the best assignment. The squad planner (an HTN planner
// in the soldier's graphs) is held to its model on seeded squads and on the staged one: in the open the squad
// recovers to cover; behind the walls but far off it bounds forward under overwatch, which the running game shows (one
// soldier advances while the other stays and suppresses, firing its rifle at the threat in bursts). A retune through
// every value still proves, a spacing too wide for the walls leaves a soldier without cover, and bad requests are
// refused.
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
// Behind the middle wall and the left one, each hidden at crouch and seeing the threat standing, both beyond engageDistance.
const BEHIND = [at(300, 0), at(800, -900), at(850, 900)];
const THREAT = at(2500, 0);
const PROVED = [
  { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  { path: 'structuredContent.result.proof.rules.wiring.failed', equals: 0, label: 'the assets name each other' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the engine query agrees with the model' },
  { path: 'structuredContent.result.proof.rules.cover.failed', equals: 0, label: 'every pick hidden' },
  { path: 'structuredContent.result.proof.rules.spacing.failed', equals: 0, label: 'kept apart' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.covered', equals: 4, label: 'all four in cover' },
  { path: 'structuredContent.result.proof.rules.planner.failed', equals: 0, label: 'the planner gathers the squad as the model' },
  { path: 'structuredContent.result.proof.rules.orders.failed', equals: 0, label: 'the planner orders as the HTN model' },
  { path: 'structuredContent.result.proof.rules.recover.failed', equals: 0, label: 'the seen take cover' },
  { path: 'structuredContent.result.proof.rules.overwatch.failed', equals: 0, label: 'no advance without overwatch' },
  { path: 'structuredContent.result.proof.planAgreed', equals: 200, label: 'every seeded squad agrees' },
  { path: 'structuredContent.result.proof.rules.assignment.failed', equals: 0, label: 'the leader assigns cover as the model searches' },
  { path: 'structuredContent.result.proof.assignAgreed', equals: 100, label: 'every drawn squad assigned alike' },
  { path: 'structuredContent.result.proof.rules.fire.failed', equals: 0, label: 'the suppressing soldier fires as the model' },
  { path: 'structuredContent.result.proof.fireAgreed', equals: 600, label: 'every drawn frame alike' },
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
  { scenario: 'Setup: the soldier carries a rifle', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: SOLDIER }, expected: 'success', timeoutMs: 240000 },
  { scenario: 'Setup: the soldier can crouch', toolName: 'manage_character', arguments: { action: 'configure_crouch', blueprintPath: SOLDIER, canCrouch: true }, expected: 'success' },
  { scenario: 'COMPILE: the squad takes cover, proved', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', planStates: 200, fireFrames: 600, blueprintPath: SOLDIER, squad: SQUAD, threat: THREAT, threatYaw: 180 }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.createdAssets', length: 6, label: 'Blackboard, two queries, tree and two contexts' },
    { path: 'structuredContent.result.proof.plan.methods.1', equals: 'Recover(0)', label: 'in the open the squad recovers to cover' },
    { path: 'structuredContent.result.proof.plan.orders.0.order', equals: 'cover', label: 'sent to cover' },
    { path: 'structuredContent.result.proof.rules.capacity.failed', equals: 0, label: 'covers as many as the best' },
    { path: 'structuredContent.result.proof.bestProved', equals: true, label: 'the best assignment searched out' },
    { path: 'structuredContent.result.proof.assignProved', equals: true, label: 'the leader\'s own search finishes' },
    { path: 'structuredContent.result.proof.gap', lte: 1.000001, label: 'the leader\'s cover is the best' },
    { path: 'structuredContent.result.proof.soldiers', length: 4, label: 'a row per soldier' },
    { path: 'structuredContent.result.proof.armed', equals: true, label: 'the soldier holds its rifle\'s trigger' },
    { path: 'structuredContent.result.proof.fireFiring', gte: 1, label: 'the drawn frames fire' },
    { path: 'structuredContent.result.proof.canCrouch', equals: true, label: 'the soldier can crouch' },
    { path: 'structuredContent.result.proof.crouchFrames', gte: 1, label: 'the drawn frames crouch behind cover' },
  ] },
  { scenario: 'COMPILE: unproved without a scenario', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: SOLDIER }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'unproved', label: 'unproved' },
    { path: 'structuredContent.result.createdAssets', length: 0, label: 'the assets rewritten in place' },
  ] },
  { scenario: 'AUDIT: the squad passes as it stands', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: SQUAD, threat: THREAT, threatYaw: 180, maxGap: 1.2 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'the engine query agrees with the model' },
  ] },
  { scenario: 'AUDIT: behind the walls but far off, the squad bounds forward under overwatch', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: BEHIND, threat: THREAT, threatYaw: 180, maxGap: 100 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.rules.orders.failed', equals: 0, label: 'the planner orders as the HTN model' },
    { path: 'structuredContent.result.rules.planner.failed', equals: 0, label: 'gathered as the model' },
    { path: 'structuredContent.result.rules.overwatch.failed', equals: 0, label: 'overwatch kept' },
    { path: 'structuredContent.result.plan.methods.1', equals: 'Advance(0)', label: 'the advance taken' },
    { path: 'structuredContent.result.plan.methods.2', equals: 'Watch(1)', label: 'one watches' },
    { path: 'structuredContent.result.plan.methods.4', equals: 'Bound(1)', label: 'one bounds' },
  ] },
  // Kept as a Play test: two placed soldiers in the running game take cover from the player, who starts at the threat.
  { scenario: 'Setup: the player starts at the threat', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: `MCP_SquadStart_${ts}`, location: { x: THREAT[0], y: THREAT[1], z: THREAT[2] + 100 }, rotation: { pitch: 0, yaw: 180, roll: 0 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: place two soldiers', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: SOLDIER, tags: [TAG] }, actors: [
    { actorName: `MCP_Soldier1_${ts}`, location: { x: SQUAD[0][0], y: SQUAD[0][1], z: SQUAD[0][2] + 90 } },
    { actorName: `MCP_Soldier2_${ts}`, location: { x: SQUAD[2][0], y: SQUAD[2][1], z: SQUAD[2][2] + 90 } },
  ] }, expected: 'success' },
  { scenario: 'COMPILE: again, the placed soldiers kept as a Play test', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: SOLDIER, boundMove: 900, keepPlayTest: true, playTestHoldSeconds: 8 }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'squadTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'kept' },
    { path: 'structuredContent.result.playTest.holdSeconds', equals: 8, label: 'held 8 s, as playTestHoldSeconds asks' },
    { path: 'structuredContent.result.playTest.expect', length: 2, label: 'one for each soldier' },
    { path: 'structuredContent.result.playTest.expect.0', includes: 'near player within', label: 'within the fighting range of the player' },
  ] },
  { scenario: 'RUN: the soldiers keep to their fighting range in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:squadTest}'], holdSeconds: 6 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  // The leader (whichever the level lists first) assigns both their cover in one search; both leave the open for it.
  { scenario: 'RUN: the leader assigns both their cover and they walk to it', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [
    `eventually 1..6: (MCP_Soldier1_${ts}.TacticsCoverSoldiers == 2 or MCP_Soldier2_${ts}.TacticsCoverSoldiers == 2)`,
    `eventually 1..6: (MCP_Soldier1_${ts}.TacticsCoverNodes > 0 or MCP_Soldier2_${ts}.TacticsCoverNodes > 0)`,
    `eventually 2..10: MCP_Soldier1_${ts}.location.x > ${O.x - 500}`,
    `eventually 2..10: MCP_Soldier2_${ts}.location.x > ${O.x - 500}`,
  ], holdSeconds: 10 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Setup: a soldier sent far off the field', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: `MCP_Soldier2_${ts}`, location: { x: O.x - 6000, y: O.y, z: O.z + 90 } }, expected: 'success' },
  { scenario: 'RUN: the kept test catches it', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:squadTest}'], holdSeconds: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.message', includes: `MCP_Soldier2_${ts}`, label: 'on that soldier' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:squadTest}' }, expected: 'success' },
  { scenario: 'Cleanup: the placed soldiers', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`MCP_Soldier1_${ts}`, `MCP_Soldier2_${ts}`] }, expected: 'success' },
  // A soldier no AI runs (listed first) does not lead: the next one does, and takes cover.
  { scenario: 'Setup: a soldier no AI runs, then one it does', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: SOLDIER, tags: [TAG] }, actors: [
    { actorName: `MCP_Fallen_${ts}`, location: { x: SQUAD[1][0], y: SQUAD[1][1], z: SQUAD[1][2] + 90 } },
    { actorName: `MCP_Standing_${ts}`, location: { x: SQUAD[3][0], y: SQUAD[3][1], z: SQUAD[3][2] + 90 } },
  ] }, expected: 'success' },
  { scenario: 'Setup: no AI controller for the first', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_Fallen_${ts}`, propertyName: 'AutoPossessAI', value: 'Disabled' }, expected: 'success' },
  { scenario: 'RUN: the soldier an AI runs leads itself to cover', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [
    `eventually 1..6: MCP_Standing_${ts}.TacticsCoverSoldiers == 1`,
    `eventually 2..10: MCP_Standing_${ts}.location.x > ${O.x - 500}`,
    `during 1..10: MCP_Fallen_${ts}.location.x < ${O.x - 700}`,
  ], holdSeconds: 10 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: those two', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`MCP_Fallen_${ts}`, `MCP_Standing_${ts}`] }, expected: 'success' },
  // Two squads of one class: each soldier's squad name picks its squad, and each squad has its own leader and cover.
  { scenario: 'Setup: four soldiers, two squads', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: SOLDIER, tags: [TAG] }, actors: [
    { actorName: `MCP_Red1_${ts}`, location: { x: SQUAD[0][0], y: SQUAD[0][1], z: SQUAD[0][2] + 90 } },
    { actorName: `MCP_Red2_${ts}`, location: { x: SQUAD[1][0], y: SQUAD[1][1], z: SQUAD[1][2] + 90 } },
    { actorName: `MCP_Blue1_${ts}`, location: { x: SQUAD[2][0], y: SQUAD[2][1], z: SQUAD[2][2] + 90 } },
    { actorName: `MCP_Blue2_${ts}`, location: { x: SQUAD[3][0], y: SQUAD[3][1], z: SQUAD[3][2] + 90 } },
  ] }, expected: 'success' },
  { scenario: 'Setup: Red1 in squad Red', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_Red1_${ts}`, propertyName: 'TacticsSquadName', value: 'Red' }, expected: 'success' },
  { scenario: 'Setup: Red2 in squad Red', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_Red2_${ts}`, propertyName: 'TacticsSquadName', value: 'Red' }, expected: 'success' },
  { scenario: 'Setup: Blue1 in squad Blue', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_Blue1_${ts}`, propertyName: 'TacticsSquadName', value: 'Blue' }, expected: 'success' },
  { scenario: 'Setup: Blue2 in squad Blue', toolName: 'inspect', arguments: { action: 'set_property', actorName: `MCP_Blue2_${ts}`, propertyName: 'TacticsSquadName', value: 'Blue' }, expected: 'success' },
  { scenario: 'RUN: each squad\'s leader assigns its own two their cover', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [
    `eventually 1..6: (MCP_Red1_${ts}.TacticsCoverSoldiers == 2 or MCP_Red2_${ts}.TacticsCoverSoldiers == 2)`,
    `eventually 1..6: (MCP_Blue1_${ts}.TacticsCoverSoldiers == 2 or MCP_Blue2_${ts}.TacticsCoverSoldiers == 2)`,
    `during 1..10: (MCP_Red1_${ts}.TacticsCoverSoldiers < 3 and MCP_Blue1_${ts}.TacticsCoverSoldiers < 3)`,
  ], holdSeconds: 10 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: the two squads', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`MCP_Red1_${ts}`, `MCP_Red2_${ts}`, `MCP_Blue1_${ts}`, `MCP_Blue2_${ts}`] }, expected: 'success' },
  // Fire and maneuver in the running game: the farther soldier bounds to the walls ahead while the nearer one stays.
  { scenario: 'Setup: two soldiers behind the walls, far off', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: SOLDIER, tags: [TAG] }, actors: [
    { actorName: `MCP_Bounder_${ts}`, location: { x: BEHIND[0][0], y: BEHIND[0][1], z: BEHIND[0][2] + 90 }, rotation: { pitch: 0, yaw: 0, roll: 0 } },
    { actorName: `MCP_Watcher_${ts}`, location: { x: BEHIND[1][0], y: BEHIND[1][1], z: BEHIND[1][2] + 90 }, rotation: { pitch: 0, yaw: 0, roll: 0 } },
  ] }, expected: 'success' },
  { scenario: 'RUN: one bounds forward while the other holds and suppresses', toolName: 'control_editor', arguments: { action: 'run_play_tests', assertions: [
    `eventually 2..16: MCP_Bounder_${ts}.location.x > ${O.x + 700}`,
    `during 0.5..4: MCP_Watcher_${ts}.location.x < ${O.x + 900}`,
    `during 0.5..4: MCP_Watcher_${ts}.location.x > ${O.x + 700}`,
    `eventually 1..16: MCP_Watcher_${ts}.TacticsFiring == true`,
    `eventually 1..16: MCP_Watcher_${ts}.WeaponShots > 0`,
    `eventually 1..16: MCP_Watcher_${ts}.bIsCrouched == true`,
  ], holdSeconds: 16 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: the two soldiers', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`MCP_Bounder_${ts}`, `MCP_Watcher_${ts}`] }, expected: 'success' },
  { scenario: 'COMPILE: retuned through every value, proved', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: TUNED, gridSize: 1500, gridSpacing: 100, maxMove: 2000, minThreatDistance: 600, maxThreatDistance: 3500, spacing: 300, crouchHeight: 50, peekHeight: 140, threatEyeHeight: 70, moveWeight: 1.5, peekWeight: 0.8, flankWeight: 0.2, holdSeconds: 4, holdJitter: 0.5, acceptRadius: 60, planner: true, overwatch: 2, maxBounders: 2, engageDistance: 1200, boundMove: 800, minBoundMove: 200, advanceWeight: 1.5, planPeriod: 0.5, suppressBurst: 0.4, suppressPause: 1.2, crouchInCover: false, restSpeed: 30, squad: SQUAD, threat: THREAT, threatYaw: 180, maxGap: 2 }, expected: 'success', timeoutMs: 300000, assertions: [
    ...PROVED,
  ] },
  { scenario: 'COMPILE: spacing too wide for the walls leaves a soldier out', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: TUNED, spacing: 2500, squad: SQUAD, threat: THREAT, threatYaw: 180 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.capacity.failed', gte: 1, label: 'the best covers fewer than the squad' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the engine query still agrees with the model' },
  ] },
  { scenario: 'ERROR: an actor that is no pawn', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: PLAIN }, expected: 'error|NOT_A_PAWN_BLUEPRINT' },
  { scenario: 'ERROR: the threat\'s near range past its far one', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: FRESH, minThreatDistance: 3000, maxThreatDistance: 1000 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no soldier allowed to advance', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: FRESH, maxBounders: 0 }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a part of a soldier on overwatch', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: FRESH, overwatch: 1.5 }, expected: 'error|INVALID_PARAMETER_TYPE' },
  { scenario: 'ERROR: an advance whose least move passes its farthest', toolName: 'manage_ai', arguments: { action: 'compile_squad_tactics', blueprintPath: FRESH, boundMove: 600, minBoundMove: 900 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a squad of none', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: [], threat: THREAT }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a threat not in the level', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: SOLDIER, squad: SQUAD, threat: `MCP_NoSuchThreat_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a soldier never compiled', toolName: 'manage_ai', arguments: { action: 'audit_squad_tactics', blueprintPath: FRESH, squad: SQUAD, threat: THREAT }, expected: 'error|NOT_COMPILED' },
  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOUNDS }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-squad-tactics', testCases);
