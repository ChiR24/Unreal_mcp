#!/usr/bin/env node
/**
 * audit_fire_spread and compile_fire_spread on a level built from EngineWire's own tools: a 42 m floor of the engine's
 * cube and a 4 m road across it, given fuel model 0 (not burnable). Short grass (fuel model 1) at the default moisture
 * (6, 7, 8, 60 and 90 percent) spreads with no wind on level ground at Rothermel's no-wind, no-slope rate, 1.40369678
 * m/min (the independent reference): ten 1 m cells east of the ignition burn at 10 / 1.40369678 = 7.124 min, bounds
 * and samples alike, since the weather box is a point. Under a box of weather (1 h moisture 4 to 8 percent, a
 * 1 to 3 m/s wind blowing toward +X within 15 degrees) every cell south of the road is proven to burn between bounds the
 * sampled weathers fall inside, the downwind cell sooner than the upwind one (which the fire reaches backing), and a cell across the road is never
 * reached (unbounded). compile writes the fire director Blueprint and its cells, shows the fire through a material
 * made with the material tools, and keeps a Play test that each watched cell burns inside its proven bounds in the
 * running game. A missing fuel actor, too many cells and Play are refused.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/FireSpread_${ts}`;
const FLOOR = `FFloor_${ts}`, ROAD = `FRoad_${ts}`, DIRECTOR = `FireDirector_${ts}`;
const Y = 120000;
const R = 'structuredContent.result';
const CUBE = '/Engine/BasicShapes/Cube';
const REGION = { center: { x: 0, y: Y, z: 0 }, sizeCm: { x: 4000, y: 4000 } };
const FUELS = [{ actorName: FLOOR, fuelModel: 1 }, { actorName: ROAD, fuelModel: 0 }];
const IGNITE = { x: 50, y: Y - 950, z: 0 };
const EAST = { x: 1050, y: Y - 950, z: 0 }, WEST = { x: -950, y: Y - 950, z: 0 }, NORTH = { x: 50, y: Y + 1450, z: 0 };
const WEATHER = { oneHourPct: [4, 8], windMs: [1, 3], windTowardDeg: [-15, 15] };
const CALM = 10 / 1.40369678;

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `FireSpread_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a 42 m floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: FLOOR, location: { x: 0, y: Y, z: -50 }, scale: [42, 42, 1] }, expected: 'success' },
  { scenario: 'Setup: a 4 m road across it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: ROAD, location: { x: 0, y: Y + 500, z: -48 }, scale: [42, 4, 1] }, expected: 'success' },
  { scenario: 'Setup: saved', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },

  { scenario: 'AUDIT: calm, level grass spreads at the no-wind rate', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: FUELS, ignitions: [IGNITE], watch: [EAST] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.grid.nx`, equals: 41, label: '41 cell centres across 40 m' },
    { path: `${R}.grid.burnable`, equals: 1476, label: 'the road\'s 5 rows of centres do not burn' },
    { path: `${R}.grid.fuels.0.fuelModel`, equals: 1, label: 'short grass' },
    { path: `${R}.grid.fuels.0.baseRateMMin`, approximately: 1.4037, tolerance: 1e-4, label: 'the reference\'s no-wind rate, m/min' },
    { path: `${R}.watch.0.loMinutes`, approximately: CALM, tolerance: 0.01, label: 'ten cells at R0: lower bound' },
    { path: `${R}.watch.0.hiMinutes`, approximately: CALM, tolerance: 0.01, label: 'and upper bound' },
    { path: `${R}.watch.0.seenLoMinutes`, approximately: CALM, tolerance: 0.001, label: 'the point weather itself' },
    { path: `${R}.watch.0.tightness`, equals: 1, label: 'as tight as a point can be' },
    { path: `${R}.proof.samplesOutside`, equals: 0, label: 'no sample outside' }] },
  { scenario: 'AUDIT: a weather box; the road holds', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: FUELS, ignitions: [IGNITE], watch: [EAST, WEST, NORTH], ...WEATHER }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'unbounded', label: 'a watched cell is never reached' },
    { path: `${R}.watch.0.bounded`, equals: true, label: 'downwind is proven to burn' },
    { path: `${R}.watch.1.bounded`, equals: true, label: 'upwind too' },
    { path: `${R}.watch.2.bounded`, equals: false, label: 'across the road: never' },
    { path: `${R}.watch.2.loMinutes`, equals: -1, label: 'not even possibly' },
    { path: `${R}.watch.0.loMinutes`, lte: 2, label: 'a 3 m/s wind brings the head to the downwind cell within 2 min' },
    { path: `${R}.watch.1.loMinutes`, gte: 2, label: 'the upwind cell, reached backing, not that soon' },
    { path: `${R}.watch.0.tightness`, gte: 0.5, label: 'the samples reach most of the proven range' },
    { path: `${R}.watch.0.tightness`, lte: 1, label: 'and never beyond it' },
    { path: `${R}.weather.windMs.1`, equals: 3, label: 'the box as given' },
    { path: `${R}.proof.samplesOutside`, equals: 0, label: 'every sampled weather inside the proof' },
    { path: `${R}.proof.boxes`, gte: 2, label: 'the box was cut' }] },
  { scenario: 'ERROR: a fuel on no actor', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: [{ actorName: `Nothing_${ts}`, fuelModel: 2 }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: too many cells', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', center: REGION.center, sizeCm: { x: 100000, y: 100000 }, cellCm: 25 }, expected: 'error|INVALID_ARGUMENT' },

  { scenario: 'COMPILE: the fire written, shown, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], watch: [EAST, WEST, NORTH], ...WEATHER, blueprintPath: `${DIR}/BP_FireDirector`, actorName: DIRECTOR, fireFolder: `${DIR}/Fire`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'fireTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'unbounded', label: 'the road still holds' },
    { path: `${R}.blueprintPath`, equals: `${DIR}/BP_FireDirector.BP_FireDirector`, label: 'the director Blueprint' },
    { path: `${R}.director`, equals: DIRECTOR, label: 'placed' },
    { path: `${R}.cellsActor`, equals: `${DIRECTOR}_Cells`, label: 'its cells' },
    { path: `${R}.material`, includes: 'M_Fire_', label: 'the fire\'s material' },
    { path: `${R}.clockCollection`, includes: 'MPC_Fire_', label: 'its clock' },
    { path: `${R}.previewBurntCells`, gte: 1, label: 'the editor shows a fire under way' },
    { path: `${R}.timeScale`, gte: 0.1, label: 'fire minutes per game second' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' },
    { path: `${R}.playTest.expect`, length: 4, label: 'two cells in their bounds, the upwind one not yet at 0.5 s, the one across the road never' }] },
  { scenario: 'RUN: in the running game each watched cell burns inside its proven bounds', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:fireTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: again over the same director, calm', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], watch: [EAST], blueprintPath: `${DIR}/BP_FireDirector`, actorName: DIRECTOR, fireFolder: `${DIR}/Fire` }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.director`, equals: DIRECTOR, label: 'the same director' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:fireTest}' }, expected: 'success|not found' },
  ...[DIRECTOR, `${DIRECTOR}_Cells`, FLOOR, ROAD].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('fire-spread', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
