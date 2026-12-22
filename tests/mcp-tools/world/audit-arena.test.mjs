#!/usr/bin/env node
// manage_level_structure audit_arena: a 28 m floor with spawns well placed passes with the player's own pawn and its
// fitted camera. With a pit beside it (a drop with no way back), a low ceiling over a third of the floor, a spawn down
// in the pit, one at the start and two side by side, the traps, headroom and spawns rules fail. Bad requests are
// refused.
// (tests/mcp-tools/world/audit-arena.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Arena_${ts}`;
const HERO = `${DIR}/BP_Hero`;
const TAG = `mcp.test.arena.${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
const X = -36000, Y = 36000, Z = 3000;
const PAWN = { pawnClass: '/Script/Engine.Character' };
const FLOOR = { center: { x: X, y: Y, z: Z + 100 }, extent: { x: 1400, y: 1400, z: 300 } };
const WITH_PIT = { center: { x: X + 1000, y: Y, z: Z - 200 }, extent: { x: 2400, y: 1400, z: 700 } };
const START = { x: X, y: Y, z: Z + 100 };
const box = (name, x, y, z, sx, sy, sz) => ({ actorName: `AR${name}_${ts}`, location: { x, y, z }, scale: [sx, sy, sz] });

const testCases = [
  { scenario: 'Setup: the floor and, past its east edge, a pit 6 m down', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG] }, actors: [
    box('Floor', X, Y, Z, 30, 30, 0.2), box('Pit', X + 2500, Y, Z - 600, 20, 30, 0.2),
  ] }, expected: 'success' },
  { scenario: 'Setup: a spawn marker on the floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.TargetPoint', actorName: `ARSpawn_${ts}`, location: { x: X - 900, y: Y + 900, z: Z + 100 }, tags: [TAG, 'mcp.spawn'] }, expected: 'success' },
  { scenario: 'Setup: the hero', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: HERO, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: its camera fitted to the floor', toolName: 'manage_character', arguments: { action: 'compile_camera_envelope', blueprintPath: HERO, ...FLOOR }, expected: 'success', timeoutMs: 240000 },
  { scenario: 'AUDIT: the floor holds', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', ...FLOOR, ...PAWN, start: START, spawns: [{ x: X + 900, y: Y + 900, z: Z + 100 }, { x: X + 900, y: Y - 900, z: Z + 100 }], camera: HERO }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.floorArea', gte: 600, label: 'the floor measured' },
    { path: 'structuredContent.result.room', gte: 1000, label: 'room to fight' },
    { path: 'structuredContent.result.spawns', equals: 3, label: 'the two given and the tagged one' },
    { path: 'structuredContent.result.rules.camera.failed', equals: 0, label: 'the camera holds' },
    { path: 'structuredContent.result.trapped', equals: 0, label: 'no traps' },
  ] },
  { scenario: 'AUDIT: the floor named as the area, with every bar set', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', area: `ARFloor_${ts}`, ...PAWN, start: START, clearRadius: 500, headroom: 300, headroomShare: 0.05, spawnSpacing: 500, safeRadius: 800, maxCells: 5000, budgetMs: 6000, minFloor: 200, camera: HERO, pitches: [-20], yaws: 8, minArmFraction: 0.3, coverage: 0.8, popCm: 300 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.headroom', equals: 300, label: 'the headroom asked' },
    { path: 'structuredContent.result.camera.views', gte: 8, label: 'the camera judged at the views asked' },
  ] },
  { scenario: 'Setup: a low ceiling over the west third', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG] }, actors: [box('Ceiling', X - 1000, Y, Z + 220, 10, 30, 0.2)] }, expected: 'success' },
  { scenario: 'AUDIT: the pit, the ceiling and badly placed spawns fail', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', ...WITH_PIT, ...PAWN, start: START, spawns: [{ x: X + 2500, y: Y, z: Z - 540 }, { x: X + 100, y: Y, z: Z + 100 }, { x: X + 600, y: Y + 600, z: Z + 100 }, { x: X + 700, y: Y + 600, z: Z + 100 }] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.trapped', gte: 1, label: 'the pit found' },
    { path: 'structuredContent.result.rules.traps.failed', gte: 1, label: 'traps' },
    { path: 'structuredContent.result.rules.headroom.failed', equals: 1, label: 'headroom' },
    { path: 'structuredContent.result.rules.spawns.failed', gte: 3, label: 'the pit spawn, the one at the start and the pair' },
    { path: 'structuredContent.result.rules.floor.failed', equals: 0, label: 'the floor itself is fine' },
  ] },
  { scenario: 'ERROR: no area', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', ...PAWN }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a pawn that is no Character', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', ...FLOOR, pawnClass: '/Script/Engine.Actor' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a spawn that is no actor', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', ...FLOOR, ...PAWN, spawns: [`Nobody_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a camera that is no Blueprint', toolName: 'manage_level_structure', arguments: { action: 'audit_arena', ...FLOOR, ...PAWN, camera: `${DIR}/BP_Missing` }, expected: 'error|BLUEPRINT_NOT_FOUND' },
  { scenario: 'Cleanup: the arena', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('audit-arena', testCases);
