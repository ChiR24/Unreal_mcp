#!/usr/bin/env node
// manage_blueprint compile_vertical_slice and audit_vertical_slice: a generated two-key dungeon with a treasure is made
// into a game by a director Blueprint; the proof finds the level playable, every key and door within reach along the
// level's own play, the play ending in the win, and the compiled director agreeing with its model on every touch, with
// every actor put back. A director whose reach is too short to touch a key from where the player stands fails reach.
// Bad requests are refused.
// Its keys, doors and treasure are also named: named, they are the only ones (the tags stand in for a kind left out).
// With place, CP-SAT moves the keys and the treasure as their relations ask, each layout played by the lock-and-key
// search, and the slice still proves; an item that is not the slice's and relations no place keeps are refused.
// (tests/mcp-tools/gameplay/compile-vertical-slice.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Slice_${ts}`;
const BP = `${DIR}/BP_Director`;
const SHORT = `${DIR}/BP_ShortReach`;
const PLAIN = `${DIR}/BP_Plain`;
const PLACED = `${DIR}/BP_Placed`;
const DUNGEON = `SliceDungeon_${ts}`;
const ORIGIN = { x: 16000, y: -16000, z: 3000 };
const LEVEL = { startActor: `${DUNGEON}_Start`, pawnClass: '/Script/Engine.Character' };

const testCases = [
  // A level of its own, saved and without World Partition: the level an earlier suite left open holds its own actors,
  // which the proof reads as part of the level to be played.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Slice_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a two-key dungeon with a treasure', toolName: 'manage_level_structure', arguments: { action: 'generate_dungeon', keys: 2, treasures: 1, seed: 3, name: DUNGEON, origin: ORIGIN, cellSize: 400, wallHeight: 300, pawnClass: '/Script/Engine.Character' }, expected: 'success', timeoutMs: 180000 },
  { scenario: 'Setup: the director Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BP, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a second one', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: SHORT, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: one whose items CP-SAT places', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLACED, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: one that is no slice', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: the dungeon made a game, placed and proved', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: BP, keys: [{ actor: `${DUNGEON}_Key1`, key: 'key1' }, { actor: `${DUNGEON}_Key2`, key: 'key2' }], locks: [{ actor: `${DUNGEON}_Door1`, key: 'key1' }, { actor: `${DUNGEON}_Door2`, key: 'key2' }], treasures: [`${DUNGEON}_Treasure1`], requireTreasures: true, timeLimit: 600, actorName: `Director_${ts}`, ...LEVEL }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.compiled', equals: true, label: 'compiled' },
    { path: 'structuredContent.result.director', equals: `Director_${ts}`, label: 'placed' },
    { path: 'structuredContent.result.proof.keys', equals: 2, label: 'two keys' },
    { path: 'structuredContent.result.proof.doors', equals: 2, label: 'two doors' },
    { path: 'structuredContent.result.proof.treasures', equals: 1, label: 'the treasure' },
    { path: 'structuredContent.result.proof.level.verdict', equals: 'playable', label: 'the level playable' },
    { path: 'structuredContent.result.proof.level.timing.redone', equals: 0, label: 'the level checked off the game thread' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every key and door within reach' },
    { path: 'structuredContent.result.proof.rules.wins.failed', equals: 0, label: 'the play wins' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the director agrees with its model' },
    { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'everything put back' },
    { path: 'structuredContent.result.proof.runs', gte: 15, label: 'the play, each door first and twelve random orders' },
  ] },
  { scenario: 'AUDIT: the placed director passes', toolName: 'manage_blueprint', arguments: { action: 'audit_vertical_slice', blueprintPath: BP, actorName: `Director_${ts}`, budgetMs: 8000, maxCells: 20000, ...LEVEL }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.slots.failed', equals: 0, label: 'every slot holds its actor' },
  ] },
  { scenario: 'PLACE: CP-SAT puts the keys and the treasure by their relations, the play checks every layout', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: PLACED, treasures: [`${DUNGEON}_Treasure1`], requireTreasures: true, actorName: `Placed_${ts}`, place: { items: [{ actor: `${DUNGEON}_Key1`, againstWall: true }, { actor: `${DUNGEON}_Key2`, farFrom: 'start', atLeastCm: 800 }, { actor: `${DUNGEON}_Treasure1`, far: true }], spacingCm: 300 }, ...LEVEL }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved after placing' },
    { path: 'structuredContent.result.placement.solver', equals: 'cp-sat', label: 'placed by CP-SAT' },
    { path: 'structuredContent.result.placement.timing.redone', equals: 0, label: 'placed off the game thread, the level still' },
    { path: 'structuredContent.result.placement.items', length: 3, label: 'three items placed' },
    { path: 'structuredContent.result.placement.rooms', gte: 3, label: 'the doors cut the floor into rooms' },
    { path: 'structuredContent.result.proof.level.verdict', equals: 'playable', label: 'the level still playable' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every key and door within reach' },
    { path: 'structuredContent.result.proof.rules.wins.failed', equals: 0, label: 'the play wins' },
  ] },
  { scenario: 'ERROR: place names an actor that is no item of the slice', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: PLACED, place: { items: [{ actor: `${DUNGEON}_Start` }] }, ...LEVEL }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a place seed past a 32-bit whole number', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: PLACED, place: { items: [{ actor: `${DUNGEON}_Key1` }], seed: 2 ** 40 }, ...LEVEL }, expected: 'error|OUT_OF_RANGE|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a place spacing wider than 100000 cm', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: PLACED, place: { items: [{ actor: `${DUNGEON}_Key1` }], spacingCm: 1e300 }, ...LEVEL }, expected: 'error|OUT_OF_RANGE|INVALID_ARGUMENT' },
  { scenario: 'ERROR: relations no place keeps', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: PLACED, place: { items: [{ actor: `${DUNGEON}_Key1`, near: `${DUNGEON}_Start`, withinCm: 300, farFrom: 'start', atLeastCm: 5000 }] }, ...LEVEL }, expected: 'error|NO_LAYOUT', timeoutMs: 120000 },
  { scenario: 'COMPILE: a reach too short to touch a key fails reach', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: SHORT, reach: 10, actorName: `Short_${ts}`, ...LEVEL }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.reach.failed', gte: 1, label: 'out of reach found' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the director still agrees with its model' },
  ] },
  { scenario: 'ERROR: a goal that is no actor', toolName: 'manage_blueprint', arguments: { action: 'compile_vertical_slice', blueprintPath: SHORT, goals: [`Nothing_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a Blueprint that is no slice', toolName: 'manage_blueprint', arguments: { action: 'audit_vertical_slice', blueprintPath: PLAIN }, expected: 'error|NOT_A_SLICE' },
  { scenario: 'ERROR: a director that is not there', toolName: 'manage_blueprint', arguments: { action: 'audit_vertical_slice', blueprintPath: BP, actorName: `Nobody_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the directors', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`Director_${ts}`, `Short_${ts}`, `Placed_${ts}`] }, expected: 'success' },
  { scenario: 'Cleanup: the dungeon', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.dungeon:${DUNGEON}` }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-vertical-slice', testCases);
