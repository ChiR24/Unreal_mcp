#!/usr/bin/env node
// manage_ai compile_companion and audit_companion: a pet compiled onto one Character Blueprint and a mount onto
// another, on a floor with a wall across it and a nav mesh. The compiled decision, slot and camera sight are held to
// their model; a leader walked to seeded stops is followed, the companion settling at each, never in the way, its
// teleports on the nav mesh. A leader faster than the companion runs fails the follow, a retune through every value
// still proves, the mount gets its controls and its key, and bad requests are refused.
// The placed pet is kept as a Play test and holds in the running game, following the player from the level's one
// Player Start; in Play get_live_ai_state reads where its path following takes it, though it runs no tree.
// (tests/mcp-tools/gameplay/compile-companion.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Companion_${ts}`;
const PET = `${DIR}/BP_Pet`;
const MOUNT = `${DIR}/BP_Mount`;
const PLAIN = `${DIR}/BP_Plain`;
const LEASHED = `${DIR}/BP_Leashed`;
const FRESH = `${DIR}/BP_Fresh`;
const TAG = `MCP_Companion_${ts}`;
const BOUNDS = `MCP_CompanionNav_${ts}`;
const O = { x: 260000, y: 0, z: 2000 };
const at = (dx, dy, dz = 0) => [O.x + dx, O.y + dy, O.z + dz];
const loc = (dx, dy, dz = 0) => ({ x: O.x + dx, y: O.y + dy, z: O.z + dz });
const START = at(-1500, 0, 90);
const PROVED = [
  { path: 'structuredContent.result.proof.rules.wiring.failed', equals: 0, label: 'the functions, dispatchers and timer are there' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint agrees with its model' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.steps', gte: 3000, label: 'decisions held to the model' },
];

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Companion_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the pet', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PET, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: the mount', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: MOUNT, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a companion on a short leash', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: LEASHED, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a companion never compiled', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: FRESH, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no character', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a floor and a wall across it', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_CompanionFloor_${ts}`, location: loc(0, 0, -50), scale: [60, 60, 1] },
    { actorName: `MCP_CompanionWall_${ts}`, location: loc(500, -800, 150), scale: [1, 20, 3] },
  ] }, expected: 'success' },
  { scenario: 'Setup: nav mesh bounds over the floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: BOUNDS, location: loc(0, 0), extent: { x: 3200, y: 3200, z: 600 } }, expected: 'success' },
  { scenario: 'Setup: build the nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'COMPILE: a pet, followed from a start', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: PET, start: START, stops: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.halfHeight', equals: 88, label: 'its capsule' },
    { path: 'structuredContent.result.mount', equals: false, label: 'not ridden' },
    { path: 'structuredContent.result.proof.follow.ran', equals: true, label: 'the follow ran' },
  ] },
  { scenario: 'Setup: place it', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: PET, tags: [TAG] }, actors: [{ actorName: `MCP_Pet_${ts}`, location: loc(-1700, 150, 90) }] }, expected: 'success' },
  { scenario: 'AUDIT: it keeps up through the level', toolName: 'manage_ai', arguments: { action: 'audit_companion', blueprintPath: PET, stops: 5, seed: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.companions', equals: 1, label: 'the placed pet' },
    { path: 'structuredContent.result.follow.stops', equals: 5, label: 'five stops' },
    { path: 'structuredContent.result.follow.settledStops', equals: 5, label: 'settled at each' },
    { path: 'structuredContent.result.rules.block.failed', equals: 0, label: 'never in the way' },
    { path: 'structuredContent.result.rules.teleport.failed', equals: 0, label: 'teleports on the nav mesh' },
  ] },
  // Kept as a Play test: the placed pet in the running game, following the player from the level's one Player Start.
  { scenario: 'Setup: the player starts by the pet', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: `MCP_CompanionStart_${ts}`, location: loc(-1500, 0, 100), tags: [TAG] }, expected: 'success' },
  { scenario: 'COMPILE: again, the placed pet kept as a Play test', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: PET, start: START, stops: 3, keepPlayTest: true, playTestHoldSeconds: 5 }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'petTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'kept' },
    { path: 'structuredContent.result.playTest.holdSeconds', equals: 5, label: 'held 5 s, as playTestHoldSeconds asks' },
    { path: 'structuredContent.result.playTest.expect', length: 4, label: 'mode, speed, not mounted, and near the player' },
    { path: 'structuredContent.result.playTest.expect.3', includes: 'near player within', label: 'within its leash of the player' },
  ] },
  { scenario: 'RUN: the pet holds its model in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:petTest}'], holdSeconds: 6 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:petTest}' }, expected: 'success' },
  // In Play the pet runs no Behavior Tree: its live state is where its path following takes it and how it moves.
  { scenario: 'Setup: start Play with the pet', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 40000 },
  { scenario: 'READ: get_live_ai_state reads the pet\'s movement though it runs no tree', toolName: 'manage_ai', arguments: { action: 'get_live_ai_state', actorName: `MCP_Pet_${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.treeRunning', equals: false, label: 'no tree' },
    { path: 'structuredContent.result.movement.status', exists: true, label: 'its path following read' },
    { path: 'structuredContent.result.movement.speed', gte: 0, label: 'its speed read' },
    { path: 'structuredContent.result.movement.movementMode', equals: 'Walking', label: 'walking' },
  ] },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  { scenario: 'AUDIT: a leader faster than it runs leaves it behind', toolName: 'manage_ai', arguments: { action: 'audit_companion', blueprintPath: PET, start: START, leaderSpeed: 900, leaderHalfHeight: 90, routeRadius: 2000, stops: 2, seed: 5, settleSeconds: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.follow.failed', gte: 1, label: 'the follow fails' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'it still agrees with its model' },
  ] },
  { scenario: 'COMPILE: a mount retuned through every value, with its controls and key', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: MOUNT, followForward: -250, followRight: -180, arriveDistance: 90, runDistance: 500, leashDistance: 3000, walkSpeed: 350, runSpeed: 800, clearance: 140, idleAfterSeconds: 2, wanderRadius: 300, wanderSeconds: 3, viewAngle: 100, sightRange: 15000, repathDistance: 120, mount: true, mountKey: 'F', mountReach: 300, seatHeight: 120, dismountSide: -160, start: START, leaderSpeed: 500, leaderHalfHeight: 88, routeRadius: 2200, stops: 3, seed: 7, settleSeconds: 8 }, expected: 'success', timeoutMs: 300000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.mount', equals: true, label: 'ridden' },
    { path: 'structuredContent.result.mountKey', equals: 'F', label: 'its key' },
    { path: 'structuredContent.result.controlsAdded', equals: true, label: 'walk and look controls' },
    { path: 'structuredContent.result.proof.rules.mount.failed', equals: 0, label: 'no rider, no mount' },
  ] },
  { scenario: 'COMPILE: again, its controls kept', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: MOUNT, mount: true, mappingContextPath: '/Game/Input/IMC_MCP' }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.controlsAdded', equals: false, label: 'not written twice' },
    { path: 'structuredContent.result.mappingContextPath', exists: true, label: 'its context' },
  ] },
  { scenario: 'COMPILE: on a short leash and slower than its leader, it falls behind and is teleported, unseen, onto the nav mesh', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: LEASHED, arriveDistance: 60, runDistance: 300, leashDistance: 650, runSpeed: 350, start: START, leaderSpeed: 480, stops: 3, seed: 2 }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.proof.follow.teleports', gte: 1, label: 'teleported' },
    { path: 'structuredContent.result.proof.rules.follow.failed', gte: 1, label: 'it does not outrun the leader' },
    { path: 'structuredContent.result.proof.rules.teleport.failed', equals: 0, label: 'onto the nav mesh' },
  ] },
  { scenario: 'ERROR: an actor that is no character', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: PLAIN }, expected: 'error|NOT_A_CHARACTER_BLUEPRINT' },
  { scenario: 'ERROR: arriving past the run distance', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: FRESH, arriveDistance: 900 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a mount key that is no key', toolName: 'manage_ai', arguments: { action: 'compile_companion', blueprintPath: FRESH, mount: true, mountKey: 'NoSuchKey' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a companion never compiled', toolName: 'manage_ai', arguments: { action: 'audit_companion', blueprintPath: FRESH }, expected: 'error|NOT_COMPILED' },
  { scenario: 'ERROR: a start not in the level', toolName: 'manage_ai', arguments: { action: 'audit_companion', blueprintPath: PET, start: `MCP_NoSuchStart_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOUNDS }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-companion', testCases);
