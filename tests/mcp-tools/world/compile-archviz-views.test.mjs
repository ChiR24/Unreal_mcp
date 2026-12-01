#!/usr/bin/env node
// build_environment compile_archviz_views and audit_archviz_views: a 6 m x 5 m living room of walls and a floor with a
// sofa in it gets presentation cameras placed for coverage, level, on one lens and one manual exposure, the sun turned
// to noon at an equinox at 45 degrees; the audit proves them. Compiling again moves the same cameras rather than adding
// more, a camera tilted down fails the level rule, and bad requests are refused.
// (tests/mcp-tools/world/compile-archviz-views.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const x0 = 520000, y0 = 520000;
const TAG = `mcp.test.archviz.${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
const PREFIX = `AV${ts}`;
const SUN = `AVSun_${ts}`;
const rooms = [{ name: 'Living', room: { min: { x: x0, y: y0, z: 0 }, max: { x: x0 + 600, y: y0 + 500, z: 280 } } }];
const box = (name, x, y, z, sx, sy, sz) => ({ scenario: `Setup: ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: `AV${name}_${ts}`, location: { x: x0 + x, y: y0 + y, z }, scale: { x: sx, y: sy, z: sz }, tags: [TAG] }, expected: 'success' });
const compile = { action: 'compile_archviz_views', rooms, namePrefix: PREFIX, viewsPerRoom: 3, sun: { latitude: 45, dayOfYear: 80, hour: 12, sunActor: SUN } };

const testCases = [
  box('Floor', 300, 250, -10, 6.4, 5.4, 0.2),
  box('WallW', -10, 250, 140, 0.2, 5.4, 2.8),
  box('WallE', 610, 250, 140, 0.2, 5.4, 2.8),
  box('WallS', 300, -10, 140, 6.4, 0.2, 2.8),
  box('WallN', 300, 510, 140, 6.4, 0.2, 2.8),
  box('Sofa', 300, 400, 40, 2.2, 0.9, 0.8),
  { scenario: 'Setup: a sun', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DirectionalLight', actorName: SUN, location: { x: x0, y: y0, z: 800 }, rotation: { pitch: -40, yaw: 150, roll: 0 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'COMPILE: views placed for coverage and proved', toolName: 'build_environment', arguments: compile, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.views.0.camera', equals: `${PREFIX}_Living_1`, label: 'named for the room' },
    { path: 'structuredContent.result.rooms.0.spots', gte: 4, label: 'spots clear of the walls and the sofa' },
    { path: 'structuredContent.result.rooms.0.solver', equals: 'cp-sat', label: 'laid by CP-SAT' },
    { path: 'structuredContent.result.rooms.0.optimal', equals: true, label: 'its set proved the best' },
    { path: 'structuredContent.result.rooms.0.annealAccepted', gte: 1, label: 'annealed off the grid' },
    { path: 'structuredContent.result.proof.rules.level.failed', equals: 0, label: 'level' },
    { path: 'structuredContent.result.proof.rules.exposure.failed', equals: 0, label: 'one exposure' },
    { path: 'structuredContent.result.proof.rules.coverage.failed', equals: 0, label: 'the room shown' },
    { path: 'structuredContent.result.proof.rooms.0.coverage', gte: 0.6, label: 'most of the room' },
    { path: 'structuredContent.result.sunElevationDeg', approximately: 45, tolerance: 1.5, label: 'the equinox noon sun at 45' },
    { path: 'structuredContent.result.focalMm', approximately: 23.5, tolerance: 0.1, label: 'a 75 degree lens' },
  ] },
  { scenario: 'COMPILE: again, the same cameras moved, none added', toolName: 'build_environment', arguments: { ...compile, sun: undefined }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.removed', length: 0, label: 'nothing stale' },
  ] },
  { scenario: 'AUDIT: the tagged cameras pass', toolName: 'build_environment', arguments: { action: 'audit_archviz_views', rooms }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.cameras.0.fovDeg', approximately: 75, tolerance: 0.5, label: '75 degrees' },
  ] },
  { scenario: 'Setup: the first camera tilted down', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: `${PREFIX}_Living_1`, rotation: { pitch: -12, yaw: 0, roll: 0 } }, expected: 'success' },
  { scenario: 'AUDIT: the tilted camera fails level', toolName: 'build_environment', arguments: { action: 'audit_archviz_views', cameras: [`${PREFIX}_Living_1`], eyeMinCm: 100, eyeMaxCm: 200, fovMinDeg: 40, fovMaxDeg: 100, minViewCoverage: 0, minRoomCoverage: 0, sampleCm: 60, clearanceCm: 20 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.level.failed', equals: 1, label: 'verticals converge' },
  ] },
  { scenario: 'COMPILE: a narrower lens, on a coarser grid, with limits of its own', toolName: 'build_environment', arguments: { action: 'compile_archviz_views', rooms, namePrefix: PREFIX, hfovDeg: 60, eyeHeightCm: 150, viewsPerRoom: 2, gridCm: 75, sampleCm: 60, clearanceCm: 35, minGain: 0.05, ev100: 8, fstop: 5.6, iso: 200, minRoomCoverage: 0.3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.focalMm', approximately: 31.2, tolerance: 0.1, label: 'a 60 degree lens' },
    { path: 'structuredContent.result.proof.rules.level.failed', equals: 0, label: 'levelled again' },
  ] },
  { scenario: 'COMPILE: left on the grid poses, views 3 m and 90 degrees apart, 10 s to solve', toolName: 'build_environment', arguments: { ...compile, sun: undefined, annealSteps: 0, separationCm: 300, separationDeg: 90, solveSeconds: 10 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rooms.0.annealAccepted', equals: 0, label: 'no annealing step taken' },
    { path: 'structuredContent.result.rooms.0.solver', equals: 'cp-sat', label: 'still laid by CP-SAT' },
    { path: 'structuredContent.result.proof.rules.level.failed', equals: 0, label: 'level' },
  ] },
  { scenario: 'ERROR: no rooms', toolName: 'build_environment', arguments: { action: 'compile_archviz_views', rooms: [] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: the sun is down at midnight', toolName: 'build_environment', arguments: { ...compile, sun: { latitude: 45, dayOfYear: 80, hour: 0, northYawDeg: 0, sunActor: SUN } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no such sun', toolName: 'build_environment', arguments: { ...compile, sun: { sunActor: `NoSun_${ts}` } }, expected: 'error|SUN_NOT_FOUND' },
  { scenario: 'ERROR: no such camera', toolName: 'build_environment', arguments: { action: 'audit_archviz_views', cameras: [`NoCamera_${ts}`] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the cameras', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: 'mcp.archviz' }, expected: 'success' },
  { scenario: 'Cleanup: the room', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('compile-archviz-views', testCases, {});
