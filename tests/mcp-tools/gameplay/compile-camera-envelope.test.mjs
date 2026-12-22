#!/usr/bin/env node
// manage_character compile_camera_envelope and audit_camera_envelope: a Character with no camera, in a walled 30 m
// room, gets a spring arm and camera fitted to the room, and the proof finds the arm kept, the pawn in view, no
// clipping and no pops, with the engine's own spring arm agreeing with the model. The same camera in a corridor too
// narrow for it fails, and a pawn is never placed inside a solid block, even one with a roof set into it or cut by the top of the area, nor on a floor marked Unwalkable, and only surfaces reachable from the start are judged. A start past a ledge's edge stands on nothing. Bad requests are refused.
// (tests/mcp-tools/gameplay/compile-camera-envelope.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/CamEnv_${ts}`;
const HERO = `${DIR}/BP_Hero`;
const BARE = `${DIR}/BP_Bare`;
const SHOULDER = `${DIR}/BP_Shoulder`;
const PLAIN = `${DIR}/BP_Plain`;
const TAG = `mcp.test.camenv.${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
const X = -30000, Y = 30000, Z = 3000;
const ROOM = { center: { x: X, y: Y, z: Z + 100 }, extent: { x: 1400, y: 1400, z: 300 } };
const HALL = { center: { x: X, y: Y + 4000, z: Z + 100 }, extent: { x: 1000, y: 100, z: 300 } };
const box = (name, x, y, z, sx, sy, sz) => ({ actorName: `CE${name}_${ts}`, location: { x, y, z }, scale: [sx, sy, sz] });

const testCases = [
  { scenario: 'Setup: a walled room and a narrow corridor', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG] }, actors: [
    box('Floor', X, Y, Z, 30, 30, 0.2), box('WallN', X, Y + 1520, Z + 210, 30, 0.4, 4), box('WallS', X, Y - 1520, Z + 210, 30, 0.4, 4),
    box('WallE', X + 1520, Y, Z + 210, 0.4, 30, 4), box('WallW', X - 1520, Y, Z + 210, 0.4, 30, 4),
    box('HallFloor', X, Y + 4000, Z, 24, 4, 0.2), box('HallN', X, Y + 4130, Z + 210, 24, 0.4, 4), box('HallS', X, Y + 3870, Z + 210, 24, 0.4, 4),
  ] }, expected: 'success' },
  { scenario: 'Setup: the hero, with no camera', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: HERO, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an over-the-shoulder hero', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: SHOULDER, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a character left bare', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BARE, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no character', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'COMPILE: a camera fitted to the room, proved', toolName: 'manage_character', arguments: { action: 'compile_camera_envelope', blueprintPath: HERO, ...ROOM }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.rigAdded', equals: true, label: 'the boom and camera added' },
    { path: 'structuredContent.result.fits', equals: true, label: 'an arm keeps the envelope' },
    { path: 'structuredContent.result.armLength', gte: 150, label: 'an arm at least the shortest tried' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' },
    { path: 'structuredContent.result.proof.rules.engine.failed', equals: 0, label: 'the engine\'s spring arm agrees with the model' },
    { path: 'structuredContent.result.proof.rules.engine.checked', gte: 1, label: 'the engine was asked' },
    { path: 'structuredContent.result.proof.occluded', equals: 0, label: 'the pawn always in view' },
    { path: 'structuredContent.result.proof.clipping', equals: 0, label: 'no clipping' },
  ] },
  { scenario: 'AUDIT: the fitted camera holds in the room', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...ROOM }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.arm', equals: 'CameraBoom', label: 'the boom judged' },
    { path: 'structuredContent.result.views', gte: 100, label: 'views all round' },
  ] },
  { scenario: 'AUDIT: the same camera crushed in a corridor', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...HALL }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.crush.failed', gte: 1, label: 'the arm crushed' },
    { path: 'structuredContent.result.rules.engine.failed', equals: 0, label: 'the engine still agrees' },
  ] },
  { scenario: 'COMPILE: an over-the-shoulder camera within set bounds, on the floor named as the area', toolName: 'manage_character', arguments: { action: 'compile_camera_envelope', blueprintPath: SHOULDER, area: `CEFloor_${ts}`, minArm: 200, maxArm: 400, shoulder: 60, socketHeight: 40, pitches: [-30, 0], yaws: 8, minArmFraction: 0.5, coverage: 0.85, popCm: 200, maxPoints: 300 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.armLength', lte: 400, label: 'no longer than maxArm' },
    { path: 'structuredContent.result.socketOffset.1', equals: 60, label: 'over the shoulder' },
    { path: 'structuredContent.result.socketOffset.2', equals: 40, label: 'at the socket height asked' },
    { path: 'structuredContent.result.proof.views', gte: 16, label: 'eight yaws at two pitches' },
  ] },
  { scenario: 'Setup: a solid block sunk into the room floor, its collision its own triangles', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: `CEBlock_${ts}`, location: { x: X, y: Y, z: Z + 150 }, dimensions: { x: 600, y: 600, z: 400 } }, expected: 'success' },
  { scenario: 'Setup: a roof slab set into the top of the block', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: `CERoof_${ts}`, location: { x: X, y: Y, z: Z + 350 }, dimensions: { x: 700, y: 700, z: 40 } }, expected: 'success' },
  { scenario: 'AUDIT: nobody stands inside the solid block, so no view hides the pawn in it', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...ROOM }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.occluded', equals: 0, label: 'the pawn always in view' },
    { path: 'structuredContent.result.clipping', equals: 0, label: 'no clipping' },
  ] },
  { scenario: 'AUDIT: an area whose top cuts through the block still places nobody inside it', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...ROOM, extent: { x: 1400, y: 1400, z: 200 } }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.occluded', equals: 0, label: 'the pawn always in view' },
    { path: 'structuredContent.result.clipping', equals: 0, label: 'no clipping' },
  ] },
  { scenario: 'AUDIT: from the room floor, the top of the block (3.5 m up, out of jump reach) is not judged', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...ROOM, from: [X + 1000, Y + 1000, Z + 10] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.unreached', gte: 1, label: 'the block top left unjudged' },
    { path: 'structuredContent.result.from.0', includes: `X=${X + 1000}`, label: 'reached from the point named' },
    { path: 'structuredContent.result.occluded', equals: 0, label: 'the pawn always in view' },
  ] },
  { scenario: 'ERROR: a start that stands on nothing', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...ROOM, from: [X, Y - 20000, Z + 20000] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: a ledge 6 m wide with nothing round it', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG] }, actors: [box('Ledge', X, Y - 4000, Z, 6, 6, 0.2)] }, expected: 'success' },
  { scenario: 'ERROR: a start 40 cm past the ledge\'s edge stands on nothing, though a stand point on the ledge is within a cell of it', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, center: { x: X, y: Y - 4000, z: Z + 100 }, extent: { x: 500, y: 500, z: 300 }, from: [X + 340, Y - 4000, Z + 10] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the block', toolName: 'control_actor', arguments: { action: 'delete', actorName: `CEBlock_${ts}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the roof', toolName: 'control_actor', arguments: { action: 'delete', actorName: `CERoof_${ts}` }, expected: 'success|not found' },
  { scenario: 'ERROR: an actor that is no character', toolName: 'manage_character', arguments: { action: 'compile_camera_envelope', blueprintPath: PLAIN, ...ROOM }, expected: 'error|NOT_A_CHARACTER_BLUEPRINT' },
  { scenario: 'ERROR: a character with no spring arm to audit', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: BARE, ...ROOM }, expected: 'error|NO_SPRING_ARM' },
  { scenario: 'ERROR: an area that is no actor', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, area: `Nowhere_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: an area where nothing stands', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, center: { x: X, y: Y - 20000, z: Z + 20000 }, extent: { x: 500, y: 500, z: 200 } }, expected: 'error|NO_STAND_POINTS' },
  { scenario: 'Setup: the corridor floor marked Unwalkable', toolName: 'inspect', arguments: { action: 'set_property', actorName: `CEHallFloor_${ts}`, properties: { 'StaticMeshComponent.BodyInstance.bOverrideWalkableSlopeOnInstance': true, 'StaticMeshComponent.BodyInstance.WalkableSlopeOverride.WalkableSlopeBehavior': 'WalkableSlope_Unwalkable' } }, expected: 'success' },
  { scenario: 'ERROR: nobody stands on a floor marked Unwalkable', toolName: 'manage_character', arguments: { action: 'audit_camera_envelope', blueprintPath: HERO, ...HALL }, expected: 'error|NO_STAND_POINTS' },
  { scenario: 'Cleanup: the room', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-camera-envelope', testCases);
