#!/usr/bin/env node
/**
 * compile_fire_spread seen in a rendered frame: a 30 m floor with a 3 m road across it, lit by its own sun and sky
 * light, in a level of its own, grass ignited south of the road under a 2 m/s wind toward +X. A look is kept of the whole scene before the
 * fire; once compiled, the editor shows the fire at previewMinutes (fuel colour ahead, a glowing front, char behind),
 * so the scene looks changed, and the view across the road (no fuel there or beyond, under any weather in the box)
 * stays the same. Needs an editor that renders.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPFireLook_${ts}`;
const DIR = `/Game/MCPTest/FireLook_${ts}`;
const FLOOR = `FLFloor_${ts}`, ROAD = `FLRoad_${ts}`, FAR = `FLFar_${ts}`, DIRECTOR = `FLDirector_${ts}`;
const WIDE = `FLWideCam_${ts}`, ACROSS = `FLAcrossCam_${ts}`;
const X = 64000, Y = 64000;
const R = 'structuredContent.result';
const spawn = (actorName, classPath, location, extra = {}) => ({ scenario: `Setup: ${actorName}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath, actorName, location, tags: [TAG], ...extra }, options: { generateTest: false }, expected: 'success' });
const capture = (name, camera) => ({ scenario: `CREATE: the ${name} look before the fire`, toolName: 'inspect', arguments: { action: 'capture_look', name: `${name}_${ts}`, camera, width: 384 }, expected: 'success', timeoutMs: 600000, assertions: [
  { path: `${R}.black`, exists: false, label: 'the frame shows the scene' }] });
const diff = (name, camera, verdict, label) => ({ scenario: `READ: ${label}`, toolName: 'inspect', arguments: { action: 'diff_look', name: `${name}_${ts}`, camera }, expected: 'success', timeoutMs: 600000, assertions: [
  { path: `${R}.verdict`, equals: verdict, label: verdict }] });

const testCases = [
  // a level of its own: the editor's default open world has its own landscape, which would be the ground
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `FireLook_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  spawn(FLOOR, '/Engine/BasicShapes/Cube', { x: X, y: Y, z: -50 }, { scale: [32, 32, 1] }),
  spawn(ROAD, '/Engine/BasicShapes/Cube', { x: X, y: Y + 600, z: -48 }, { scale: [32, 3, 1] }),
  spawn(FAR, '/Engine/BasicShapes/Cube', { x: X, y: Y + 1250, z: -47 }, { scale: [32, 10, 1] }),
  spawn(`FLSun_${ts}`, '/Script/Engine.DirectionalLight', { x: X, y: Y, z: 1500 }, { rotation: { pitch: -50, yaw: 30, roll: 0 } }),
  spawn(`FLSky_${ts}`, '/Script/Engine.SkyLight', { x: X, y: Y, z: 1600 }),
  // the whole scene from the south-west, and the strip beyond the road straight down
  spawn(WIDE, '/Script/Engine.CameraActor', { x: X - 1700, y: Y - 1700, z: 1500 }, { rotation: { pitch: -38, yaw: 45, roll: 0 } }),
  spawn(ACROSS, '/Script/Engine.CameraActor', { x: X, y: Y + 1150, z: 500 }, { rotation: { pitch: -89, yaw: 0, roll: 0 } }),
  capture('FireWide', WIDE),
  capture('FireAcross', ACROSS),
  diff('FireWide', WIDE, 'same', 'the whole scene before the fire (its frame kept)'),

  { scenario: 'COMPILE: the fire, shown at 4 minutes', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: { x: X, y: Y, z: 0 }, sizeCm: { x: 3000, y: 3000 }, cellCm: 100, fuels: [{ actorName: FLOOR, fuelModel: 1 }, { actorName: ROAD, fuelModel: 0 }, { actorName: FAR, fuelModel: 0 }], ignitions: [{ x: X - 600, y: Y - 600, z: 0 }], windMs: [1.5, 2.5], windTowardDeg: [-10, 10], previewMinutes: 4, blueprintPath: `${DIR}/BP_FireDirector`, actorName: DIRECTOR, fireFolder: `${DIR}/Fire` }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.previewBurntCells`, gte: 20, label: 'a fire under way at 4 minutes' },
    { path: `${R}.material`, includes: `${DIR}/Fire/`, label: 'its material, in the folder named' }] },
  diff('FireWide', WIDE, 'changed', 'the whole scene burning south of the road'),
  diff('FireAcross', ACROSS, 'same', 'beyond the road, nothing burns'),

  { scenario: 'Cleanup: the director', toolName: 'control_actor', arguments: { action: 'delete', actorName: DIRECTOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: its cells', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${DIRECTOR}_Cells` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('fire-look', testCases, {});
