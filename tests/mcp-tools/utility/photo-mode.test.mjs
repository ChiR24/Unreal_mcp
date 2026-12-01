#!/usr/bin/env node
/**
 * Photo mode integration tests: verify_photo_mode pauses Play, sees a fan whose spinner ticks when paused, and finds
 * the free camera cramped in a small room around the player start; a smaller limit fits the room.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const X = 64000;
const START = `PM_Start_${ts}`;
const FAN = `PM_Fan_${ts}`;
const WALLS = ['N', 'S', 'E', 'W', 'Roof', 'Floor'].map((side) => `PM_${side}_${ts}`);
const box = (name, dx, dy, dz, sx, sy, sz) => ({ actorName: name, classPath: '/Engine/BasicShapes/Cube', location: { x: X + dx, y: dy, z: 150 + dz }, scale: { x: sx, y: sy, z: sz } });
const props = (actorName, componentName, properties) => ({ action: 'set_component_properties', actorName, componentName, properties });

const testCases = [
  // A level of its own, so Play starts at this suite's player start: the editor's start map (an Open World template)
  // has a player start of its own, and Play started there found the view point inside geometry.
  { scenario: 'Setup: an empty level of the suite\'s own', toolName: 'manage_level_structure', arguments: { action: 'create_level', discardUnsaved: true, levelName: `PM_Room_${ts}`, levelPath: 'Game/MCPTest', bCreateWorldPartition: false, loadAfterCreate: true, save: true }, expected: 'success' },
  { scenario: 'Setup: a player start in a small room, and a fan', toolName: 'control_actor', arguments: { action: 'spawn', actors: [
    { actorName: START, classPath: '/Script/Engine.PlayerStart', location: { x: X, y: 0, z: 150 } },
    box(WALLS[0], 130, 0, 0, 0.2, 3, 3), box(WALLS[1], -130, 0, 0, 0.2, 3, 3), box(WALLS[2], 0, 130, 0, 3, 0.2, 3),
    box(WALLS[3], 0, -130, 0, 3, 0.2, 3), box(WALLS[4], 0, 0, 130, 3, 3, 0.2), box(WALLS[5], 0, 0, -130, 3, 3, 0.2),
    box(FAN, 600, 0, 0, 1, 1, 1)] }, expected: 'success' },
  { scenario: 'Setup: the fan can move', toolName: 'control_actor', arguments: props(FAN, 'StaticMeshComponent0', { Mobility: 'Movable' }), expected: 'success' },
  { scenario: 'Setup: the fan gets a spinner', toolName: 'control_actor', arguments: { action: 'add_component', actorName: FAN, componentType: 'RotatingMovementComponent', componentName: 'Spin' }, expected: 'success' },
  { scenario: 'Setup: the spinner ticks when paused', toolName: 'control_actor', arguments: props(FAN, 'Spin', { 'PrimaryComponentTick.bTickEvenWhenPaused': true }), expected: 'success' },
  { scenario: 'ERROR: verify_photo_mode outside Play', toolName: 'manage_sequence', arguments: { action: 'verify_photo_mode' }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'VERIFY: verify_photo_mode finds the fan spinning and the room cramped', toolName: 'manage_sequence', arguments: { action: 'verify_photo_mode', seconds: 1, directions: 96 }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'faults found' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'moves_while_paused' }, label: 'something moves while paused' },
    { path: 'structuredContent.result.movers', includesObject: { actor: FAN, why: 'its Spin ticks when paused' }, label: 'the fan, through its spinner' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'cramped_envelope' }, label: 'the room is too small for a free camera' },
    { path: 'structuredContent.result.envelope.suggestedRadiusCm', approximately: 117, tolerance: 15, label: 'about to the walls' },
    { path: 'structuredContent.result.envelope.playerSeenShare', equals: 1, label: 'the player always in sight' },
    { path: 'structuredContent.result.worldSecondsWhilePaused', equals: 0, label: 'the clock stops' },
    { path: 'structuredContent.result.pausedByProbe', equals: true, label: 'the probe paused the game' }] },
  { scenario: 'VERIFY: the pause was lifted, so a second run pauses again', toolName: 'manage_sequence', arguments: { action: 'verify_photo_mode', seconds: 0.25, minRadiusCm: 50, probeRadiusCm: 20, maxRadiusCm: 300 }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: 'structuredContent.result.pausedByProbe', equals: true, label: 'not paused any more' },
    { path: 'structuredContent.result.problems', length: 1, label: 'a 50 cm radius fits: only the fan is left' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'moves_while_paused' }, label: 'the fan' },
    { path: 'structuredContent.result.envelope.probeRadiusCm', equals: 20, label: 'the bigger camera' },
    { path: 'structuredContent.result.envelope.maxRadiusCm', equals: 300, label: 'the shorter reach' }] },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  ...[START, FAN, ...WALLS].map((name) => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
];

runToolTests('photo-mode', testCases);
