#!/usr/bin/env node
/**
 * audit_fire_spread and compile_fire_spread on a level built from EngineWire's own tools: a 42 m floor of the engine's
 * cube and a 4 m road across it, given fuel model 0 (not burnable). Short grass (fuel model 1) at the default moisture
 * (6, 7, 8, 60 and 90 percent) spreads with no wind on level ground at Rothermel's no-wind, no-slope rate, 1.40369678
 * m/min (the independent reference): ten 1 m cells east of the ignition burn at 10 / 1.40369678 = 7.124 min, bounds
 * and samples alike, since the weather box is a point. Under a box of weather (1 h moisture 4 to 8 percent, a
 * 1 to 3 m/s wind blowing toward +X within 15 degrees) every cell south of the road is proven to burn between bounds the
 * sampled weathers fall inside, the downwind cell sooner than the upwind one (which the fire reaches backing), and a cell across the road is never
 * reached (unbounded). A 3 m raised planter of grass is a wall the fire does not climb at the default maxSlope (no
 * step of the 16-neighbour stencil rises less than 3 m over 2.24 m), and is reached once steps up to 3 in 1 are
 * crossed. Chaparral (model 4: its live fuel is shrub foliage, live woody) spreads at the reference's 1.4925 m/min at
 * the default moisture whatever the herbaceous moisture, and at 1.7803 m/min in a drought's 70% live woody moisture.
 * Timber grass and understory (model 2) under a moisture range is proven between the driest and wettest corners'
 * arrivals (10 / 0.87216 and 10 / 0.70740 min), cutting the box at most maxBoxes times and not at all once tolerance
 * is met. compile writes the fire director Blueprint and its cells, shows the fire through a material
 * made with the material tools, and keeps a Play test that each watched cell burns inside its proven bounds in the
 * running game; again over seven fuels at once, its graph one loop over the fuels, with a Play test of its own. A
 * missing fuel actor, too many cells and a timeScale of 0 are refused before anything is written, and so is a compile
 * during Play (EDITOR_STATE_MISMATCH, as every change is; an audit then is refused PIE_ACTIVE); so is a
 * timeScale too slow for the kept Play test's hold (once the fire is proven, nothing written), and a director name or a
 * cells label another actor already answers to. A mesa 1.5 km up is found once center.z says where to look; a fine
 * grid's proof stops at its budget, still a proof. A ranch fire and a canyon fire, compiled in two levels with every
 * default, get a director Blueprint each: back in the ranch its kept Play test still passes on the ranch's grid, and
 * naming the ranch's Blueprint from the canyon is refused. The ranch saved as a copy and compiled there with every
 * default gets a Blueprint and a look of the copy's own, its copied director replaced, not joined by a second (and
 * replaced again when the copy names another Blueprint): one director and its cells remain, and the copy's kept Play
 * test passes. Two levels of the same name in different folders each get a director Blueprint and a look of their own.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/FireSpread_${ts}`;
const FLOOR = `FFloor_${ts}`, ROAD = `FRoad_${ts}`, PLANTER = `FPlanter_${ts}`, DIRECTOR = `FireDirector_${ts}`;
const Y = 120000;
// six 3 m patches of other fuels for the director over seven fuels at once (its graph loops over the fuels)
const PATCHES = [[-1500, -1700, 2], [0, -1700, 3], [1500, -1700, 5], [-1500, 1300, 8], [1500, 1300, 9], [-1500, -200, 10]]
  .map(([x, y, model], i) => ({ name: `FPatch${i}_${ts}`, at: { x, y: Y + y, z: 1 }, model }));
const R = 'structuredContent.result';
const CUBE = '/Engine/BasicShapes/Cube';
const REGION = { center: { x: 0, y: Y, z: 0 }, sizeCm: { x: 4000, y: 4000 } };
const FUELS = [{ actorName: FLOOR, fuelModel: 1 }, { actorName: ROAD, fuelModel: 0 }];
const IGNITE = { x: 50, y: Y - 950, z: 0 };
const EAST = { x: 1050, y: Y - 950, z: 0 }, WEST = { x: -950, y: Y - 950, z: 0 }, NORTH = { x: 50, y: Y + 1450, z: 0 };
const WEATHER = { oneHourPct: [4, 8], windMs: [1, 3], windTowardDeg: [-15, 15] };
const CALM = 10 / 1.40369678;
const ON_PLANTER = { x: -1500, y: Y - 1500, z: 0 };
// the independent reference's no-wind rates, m/min (Andrews 2018 over Anderson's loads; models 4 and 2)
const CHAPARRAL = 1.49246584, CHAPARRAL_DROUGHT = 1.78031132;
const GRASS_UNDER_DRY = 0.87216146, GRASS_UNDER_WET = 0.70739869, GRASS_UNDER_MID = 0.78199185;
const MOIST_RANGE = { tenHourPct: [6, 9], hundredHourPct: [8, 12], liveHerbPct: [60, 120] };
const MESA = `FMesa_${ts}`, MESA_AT = { x: 300000, y: Y, z: 0 };
// two levels, each with a fire compiled with every default: /Game/Fire/<level>/BP_FireDirector each
const RANCH = `FireRanch_${ts}`, CANYON = `FireCanyon_${ts}`;
const RANCH_FLOOR = `RFloor_${ts}`, BARN = `RBarn_${ts}`, CANYON_FLOOR = `CFloor_${ts}`;
const RANCH_BP = `/Game/Fire/${RANCH}/BP_FireDirector`, CANYON_BP = `/Game/Fire/${CANYON}/BP_FireDirector`;
// the ranch saved as a copy: the copied director runs the ranch's Blueprint, so a compile there replaces it
const RANCH_COPY = `FireRanchCopy_${ts}`, COPY_BP = `/Game/Fire/${RANCH_COPY}/BP_FireDirector`, COPY_FIRE = `${DIR}/BP_CopyFire`;
const FIRE_TAG = 'EngineWire fire spread';
// two levels of one name in two folders: /Game/Fire/<name>/BP_FireDirector, then BP_FireDirector_2, each with its own look
const PLAIN = `FirePlain_${ts}`, PLAIN_FIRE = `/Game/Fire/${PLAIN}`;
const PLAIN_ARGS = { action: 'compile_fire_spread', center: { x: 0, y: 0, z: 0 }, sizeCm: { x: 1600, y: 1600 }, cellCm: 200, fuelModel: 1, ignitions: [{ x: -600, y: 0, z: 0 }], watch: [{ x: 600, y: 0, z: 0 }] };
const TAKEN = `FireTaken_${ts}`;

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `FireSpread_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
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
  // 16.4 km at 25 cm cells is 65536 cells a side: their count, 2^32, is 0 in a 32-bit integer, which once passed the cap
  { scenario: 'ERROR: a 16.4 km valley at 25 cm cells is refused, its cells counted', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', center: REGION.center, sizeCm: { x: 1638375, y: 1638375 }, cellCm: 25 }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: '65536 by 65536 cells', label: 'the real count, not a wrapped one' }] },
  { scenario: 'ERROR: compiling a 12.5 km valley at 25 cm cells is refused before anything is written', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: REGION.center, sizeCm: { x: 1250000, y: 1250000 }, cellCm: 25, blueprintPath: `${DIR}/BP_HugeFire`, actorName: `HugeFire_${ts}` }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: '50001 by 50001 cells', label: 'a count past 2^31, named as it is' }] },
  { scenario: 'VERIFY: the editor still answers, the floor where it was', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: FLOOR }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.location.2', approximately: -50, tolerance: 0.001, label: 'the level as it was' }] },
  { scenario: 'VERIFY: the refused compile wrote no Blueprint', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/BP_HugeFire` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing written' }] },

  { scenario: 'Setup: a 3 m raised planter of grass, 6 m square', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: PLANTER, location: { x: -1500, y: Y - 1500, z: 150 }, scale: [6, 6, 3] }, expected: 'success' },
  { scenario: 'AUDIT: the fire does not climb the planter\'s 3 m wall', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: FUELS, ignitions: [IGNITE], watch: [ON_PLANTER] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unbounded', label: 'a watched cell is never reached' },
    { path: `${R}.watch.0.bounded`, equals: false, label: 'the planter top is cut off' },
    { path: `${R}.watch.0.loMinutes`, equals: -1, label: 'not even possibly' },
    { path: `${R}.watch.0.z`, approximately: 300, tolerance: 1, label: 'watched on its top' },
    { path: `${R}.defaultFuelOn`, includes: PLANTER, label: 'the planter took the default fuel' }] },
  { scenario: 'AUDIT: with steps up to 3 in 1 crossed, the fire reaches the planter top', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: FUELS, ignitions: [IGNITE], watch: [ON_PLANTER], maxSlope: 3 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.watch.0.bounded`, equals: true, label: 'the planter top burns' },
    { path: `${R}.watch.0.loMinutes`, gte: 12.7 / 1.40369678, label: 'no sooner than the 12.7 m to the planter\'s near corner at the no-wind rate' },
    { path: `${R}.watch.0.tightness`, equals: 1, label: 'a point weather' }] },
  { scenario: 'Cleanup: the planter', toolName: 'control_actor', arguments: { action: 'delete', actorName: PLANTER }, expected: 'success' },

  { scenario: 'Setup: a 12 m mesa top 1.5 km up, far east', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: MESA, location: { x: MESA_AT.x, y: MESA_AT.y, z: 150000 }, scale: [12, 12, 1] }, expected: 'success' },
  { scenario: 'ERROR: looked for at the origin\'s height, the mesa is out of the traces\' reach, and the refusal says so', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', center: MESA_AT, sizeCm: { x: 1000, y: 1000 } }, expected: 'error|INVALID_ARGUMENT', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.message', includes: 'No ground under the region', label: 'the cause named' },
    { path: 'structuredContent.message', includes: 'center.z', label: 'and what to give' }] },
  { scenario: 'AUDIT: with center.z at the mesa, its top burns', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', center: { ...MESA_AT, z: 150000 }, sizeCm: { x: 1000, y: 1000 }, watch: [{ x: MESA_AT.x + 400, y: MESA_AT.y, z: 0 }] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.watch.0.z`, approximately: 150050, tolerance: 1, label: 'on the mesa\'s top' },
    { path: `${R}.watch.0.seenLoMinutes`, approximately: 4 / 1.40369678, tolerance: 0.001, label: 'four cells at the no-wind rate' }] },
  { scenario: 'Cleanup: the mesa', toolName: 'control_actor', arguments: { action: 'delete', actorName: MESA }, expected: 'success' },

  // 6400 cells of 50 cm under a moisture and wind range, asking for far more than a second allows
  { scenario: 'AUDIT: a fine grid\'s proof stops at its budget, still a proof', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', center: REGION.center, sizeCm: { x: 3950, y: 3950 }, cellCm: 50, fuels: FUELS, ignitions: [IGNITE], watch: [EAST], oneHourPct: [4, 9], windMs: [0, 4], maxBoxes: 256, samples: 512, tolerance: 0.0001, budgetMs: 1000 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.grid.cells`, equals: 6400, label: 'the cap' },
    { path: `${R}.proof.stoppedBy`, equals: 'budgetMs', label: 'stopped by the budget' },
    { path: `${R}.proof.budgetMs`, equals: 1000, label: 'the budget as given' },
    { path: `${R}.proof.ms`, gte: 1000, label: 'which was spent' },
    { path: `${R}.proof.samples`, gte: 1, label: 'the centre at least was sampled' },
    { path: `${R}.proof.samplesOutside`, equals: 0, label: 'and inside the proof' },
    { path: `${R}.watch.0.bounded`, equals: true, label: 'the downwind watch is still proven to burn' }] },

  { scenario: 'AUDIT: chaparral by default, at the default moisture', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: [{ actorName: ROAD, fuelModel: 0 }], fuelModel: 4, ignitions: [IGNITE], watch: [EAST] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.grid.fuels.0.fuelModel`, equals: 4, label: 'the floor, named in no fuel, is chaparral' },
    { path: `${R}.grid.fuels.0.baseRateMMin`, approximately: CHAPARRAL, tolerance: 1e-4, label: 'the reference\'s no-wind rate, m/min' },
    { path: `${R}.watch.0.seenLoMinutes`, approximately: 10 / CHAPARRAL, tolerance: 0.001, label: 'ten cells at that rate' },
    { path: `${R}.defaultFuelOn`, includes: FLOOR, label: 'the floor took the default fuel' }] },
  { scenario: 'AUDIT: wet grass leaves chaparral alone: its live fuel is woody', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: [{ actorName: ROAD, fuelModel: 0 }], fuelModel: 4, ignitions: [IGNITE], watch: [EAST], liveHerbPct: 120, tenHourPct: 7, hundredHourPct: 8 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.grid.fuels.0.baseRateMMin`, approximately: CHAPARRAL, tolerance: 1e-4, label: 'the same rate' },
    { path: `${R}.weather.liveHerbPct.0`, equals: 120, label: 'the herbaceous moisture as given' }] },
  { scenario: 'AUDIT: chaparral in a drought (70% live woody) spreads faster', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: [{ actorName: ROAD, fuelModel: 0 }], fuelModel: 4, ignitions: [IGNITE], watch: [EAST], liveWoodyPct: 70 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.grid.fuels.0.baseRateMMin`, approximately: CHAPARRAL_DROUGHT, tolerance: 1e-4, label: 'the reference\'s rate at 70% live woody' },
    { path: `${R}.watch.0.seenLoMinutes`, approximately: 10 / CHAPARRAL_DROUGHT, tolerance: 0.001, label: 'ten cells at that rate' }] },
  { scenario: 'AUDIT: grass and understory over a moisture range, the box cut at most 4 times', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: [{ actorName: ROAD, fuelModel: 0 }], fuelModel: 2, ignitions: [IGNITE], watch: [EAST], ...MOIST_RANGE, maxBoxes: 4, tolerance: 0.001 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.grid.fuels.0.baseRateMMin`, approximately: GRASS_UNDER_MID, tolerance: 1e-4, label: 'the box centre\'s rate' },
    { path: `${R}.watch.0.seenLoMinutes`, approximately: 10 / GRASS_UNDER_DRY, tolerance: 0.002, label: 'the driest corner\'s arrival' },
    { path: `${R}.watch.0.seenHiMinutes`, approximately: 10 / GRASS_UNDER_WET, tolerance: 0.002, label: 'the wettest corner\'s arrival' },
    { path: `${R}.watch.0.loMinutes`, lte: 10 / GRASS_UNDER_DRY + 0.001, label: 'proven no later than the driest' },
    { path: `${R}.watch.0.hiMinutes`, gte: 10 / GRASS_UNDER_WET - 0.001, label: 'nor sooner than the wettest' },
    { path: `${R}.proof.boxes`, equals: 4, label: 'cut to the cap, the tolerance not met' },
    { path: `${R}.proof.worstRelativeWidth`, gte: 0.001, label: 'wider than the tolerance' },
    { path: `${R}.proof.samplesOutside`, equals: 0, label: 'every sampled weather inside the proof' }] },
  { scenario: 'AUDIT: the same range at a loose tolerance is not cut', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: [{ actorName: ROAD, fuelModel: 0 }], fuelModel: 2, ignitions: [IGNITE], watch: [EAST], ...MOIST_RANGE, maxBoxes: 64, tolerance: 0.5 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.proof.boxes`, equals: 1, label: 'one box already within the tolerance' },
    { path: `${R}.proof.worstRelativeWidth`, lte: 0.5, label: 'within it' },
    { path: `${R}.proof.samplesOutside`, equals: 0, label: 'every sampled weather inside the proof' }] },

  { scenario: 'ERROR: a fire clock that does not run', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], watch: [EAST], timeScale: 0, blueprintPath: `${DIR}/BP_NoFire` }, expected: 'error|OUT_OF_RANGE', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: 'timeScale must be >= ', label: 'named before anything is written' }] },
  { scenario: 'VERIFY: no director Blueprint was written', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/BP_NoFire` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing written' }] },
  // the schema takes 0.01, so the compile's own check judges it: calm grass reaches the east watch in 7.12 fire minutes,
  // 712 game seconds at 0.01, while the kept test checks it at 12 s
  { scenario: 'ERROR: a fire clock too slow for its kept Play test is refused once the fire is proven', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], watch: [EAST], timeScale: 0.01, keepPlayTest: true, blueprintPath: `${DIR}/BP_SlowFire`, actorName: `SlowFire_${ts}` }, expected: 'error|TIME_SCALE_TOO_SLOW', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: 'Give timeScale at least', label: 'the least timeScale that fits named' },
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'and nothing written' }] },
  { scenario: 'VERIFY: the slow clock wrote no director Blueprint', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/BP_SlowFire` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing written' }] },
  { scenario: 'ERROR: a director name the floor already answers to is refused', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], actorName: FLOOR, blueprintPath: `${DIR}/BP_TakenFire` }, expected: 'error|ACTOR_NAME_TAKEN', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.message', includes: FLOOR, label: 'the name named' }] },
  { scenario: 'Setup: a cube labelled as a fire\'s cells would be, far from the region', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: `${TAKEN}_Cells`, location: { x: 600000, y: Y, z: 0 } }, expected: 'success' },
  { scenario: 'ERROR: a director whose cells label another actor answers to is refused', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], actorName: TAKEN, blueprintPath: `${DIR}/BP_TakenFire` }, expected: 'error|ACTOR_NAME_TAKEN', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.message', includes: `${TAKEN}_Cells`, label: 'the cells label named' }] },
  { scenario: 'VERIFY: neither refused name wrote a director Blueprint', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/BP_TakenFire` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing written' }] },
  { scenario: 'Cleanup: the cube under the cells label', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${TAKEN}_Cells` }, expected: 'success' },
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
    { path: `${R}.playTest.expect`, length: 4, label: 'two cells in their bounds, the upwind one not yet at 0.5 s, the one across the road never' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the director and its cells are one undo step' },
    { path: `${R}.proof.budgetMs`, equals: 30000, label: 'proven within the default budget' }] },
  { scenario: 'RUN: in the running game each watched cell burns inside its proven bounds', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:fireTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: again over the same director, calm, the floor chaparral in a drought', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: [{ actorName: ROAD, fuelModel: 0 }], fuelModel: 4, ignitions: [IGNITE], watch: [EAST], liveWoodyPct: 70, liveHerbPct: 60, tenHourPct: [6, 8], hundredHourPct: 8, maxSlope: 1.5, maxBoxes: 8, tolerance: 0.05, blueprintPath: `${DIR}/BP_FireDirector`, actorName: DIRECTOR, fireFolder: `${DIR}/Fire` }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.director`, equals: DIRECTOR, label: 'the same director' },
    { path: `${R}.grid.fuels.0.fuelModel`, equals: 4, label: 'chaparral' },
    { path: `${R}.weather.tenHourPct.1`, equals: 8, label: 'the 10 h range as given' },
    { path: `${R}.proof.boxes`, lte: 8, label: 'at most 8 sub-boxes' }] },
  ...PATCHES.map(p => ({ scenario: `Setup: a 3 m patch of fuel model ${p.model}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: p.name, location: p.at, scale: [3, 3, 0.02] }, expected: 'success' })),
  { scenario: 'COMPILE: seven fuels at once over the same director, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: [...FUELS, ...PATCHES.map(p => ({ actorName: p.name, fuelModel: p.model }))], ignitions: [IGNITE], watch: [EAST, WEST, NORTH], ...WEATHER, blueprintPath: `${DIR}/BP_FireDirector`, actorName: DIRECTOR, fireFolder: `${DIR}/Fire`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'manyFuelTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.grid.fuels`, minLength: 7, label: 'seven fuels burn' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: over seven fuels each watched cell burns inside its proven bounds', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:manyFuelTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  // play-testing the level, the designer asks for another fire and how fast it would spread: the compile writes the
  // editor level, so Play refuses it as it refuses every change (EDITOR_STATE_MISMATCH, the code the record lists); the
  // audit only reads, and is refused by the fire itself, its ground being the editor level's
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling a second fire while the level is being played', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', ...REGION, cellCm: 200, fuels: FUELS, ignitions: [IGNITE], blueprintPath: `${DIR}/BP_PlayFire`, actorName: `PlayFire_${ts}` }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'ERROR: auditing the spread while the level is being played', toolName: 'animation_physics', arguments: { action: 'audit_fire_spread', ...REGION, fuels: FUELS, ignitions: [IGNITE], watch: [EAST] }, expected: 'error|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  { scenario: 'VERIFY: the compile refused during Play wrote no director Blueprint', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/BP_PlayFire` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing written' }] },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:fireTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the seven-fuel test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:manyFuelTest}' }, expected: 'success|not found' },
  ...[DIRECTOR, `${DIRECTOR}_Cells`, PLANTER, FLOOR, ROAD, ...PATCHES.map(p => p.name)].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),

  // a ranch and a canyon, each with a fire compiled with every default
  { scenario: 'Setup: the ranch level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: RANCH, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the ranch\'s 30 m paddock', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: RANCH_FLOOR, location: { x: 0, y: 0, z: -50 }, scale: [30, 30, 1] }, expected: 'success' },
  { scenario: 'Setup: a 6 m barn in it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: BARN, location: { x: 600, y: 0, z: 300 }, scale: [4, 6, 6] }, expected: 'success' },
  { scenario: 'Setup: the ranch saved', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'COMPILE: the ranch fire, every default, toward the barn door', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: { x: 0, y: 0, z: 0 }, sizeCm: { x: 2400, y: 2400 }, cellCm: 200, fuels: [{ actorName: BARN, fuelModel: 0 }], ignitions: [{ x: -1000, y: 0, z: 0 }], watch: [{ x: -200, y: 0, z: 0 }, { x: 200, y: 0, z: 0 }], windMs: [1, 3], windTowardDeg: [-15, 15], budgetMs: 60000, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'ranchTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.blueprintPath`, equals: `${RANCH_BP}.BP_FireDirector`, label: 'a Blueprint of the ranch\'s own' },
    { path: `${R}.director`, equals: 'FireDirector', label: 'the default director' },
    { path: `${R}.grid.nx`, equals: 13, label: '13 cells across 24 m' },
    { path: `${R}.watch.1.bounded`, equals: true, label: 'the barn door burns' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'Setup: the ranch saved with its fire', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  // the copy's director runs the ranch's Blueprint, which the ranch's saved level places too
  { scenario: 'Setup: the ranch saved as a copy (the editor keeps the ranch open)', toolName: 'manage_level', arguments: { action: 'save_as', savePath: `${DIR}/${RANCH_COPY}` }, expected: 'success' },
  { scenario: 'Setup: the copy opened', toolName: 'manage_level', arguments: { action: 'load', levelPath: `${DIR}/${RANCH_COPY}`, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'COMPILE: in the copy, every default: a Blueprint and a look of the copy\'s own, the copied director replaced', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: { x: 0, y: 0, z: 0 }, sizeCm: { x: 2400, y: 2400 }, cellCm: 200, fuels: [{ actorName: BARN, fuelModel: 0 }], ignitions: [{ x: -1000, y: 0, z: 0 }], watch: [{ x: -200, y: 0, z: 0 }, { x: 200, y: 0, z: 0 }], windMs: [1, 3], windTowardDeg: [-15, 15], budgetMs: 60000, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'copyTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.blueprintPath`, equals: `${COPY_BP}.BP_FireDirector`, label: 'not the ranch\'s Blueprint' },
    { path: `${R}.director`, equals: 'FireDirector', label: 'under the same name' },
    { path: `${R}.cellsActor`, equals: 'FireDirector_Cells', label: 'the copied cells rebuilt' },
    { path: `${R}.clockCollection`, equals: `/Game/Fire/${RANCH_COPY}/MPC_Fire_FireDirector_Cells.MPC_Fire_FireDirector_Cells`, label: 'a fire clock of the copy\'s own, not the ranch\'s' },
    { path: `${R}.material`, equals: `/Game/Fire/${RANCH_COPY}/M_Fire_FireDirector_Cells.M_Fire_FireDirector_Cells`, label: 'and a material reading it' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the replacement is one undo step' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'VERIFY: the copy holds one director and its cells', toolName: 'control_actor', arguments: { action: 'list', tag: FIRE_TAG, summary: true }, expected: 'success', assertions: [
    { path: `${R}.totalCount`, equals: 2, label: 'the copied director replaced, not joined by a second' }] },
  { scenario: 'RUN: the copy\'s kept Play test passes, one director burning its grid', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:copyTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: in the copy again, naming another Blueprint: the director replaced again, its look beside the new Blueprint', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: { x: 0, y: 0, z: 0 }, sizeCm: { x: 2400, y: 2400 }, cellCm: 200, fuels: [{ actorName: BARN, fuelModel: 0 }], ignitions: [{ x: -1000, y: 0, z: 0 }], watch: [{ x: 200, y: 0, z: 0 }], blueprintPath: COPY_FIRE }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.blueprintPath`, equals: `${COPY_FIRE}.BP_CopyFire`, label: 'the Blueprint named' },
    { path: `${R}.director`, equals: 'FireDirector', label: 'under the same name' },
    { path: `${R}.clockCollection`, equals: `${DIR}/MPC_Fire_CopyFire_Cells.MPC_Fire_CopyFire_Cells`, label: 'its look beside it, named after it' }] },
  { scenario: 'VERIFY: still one director and its cells', toolName: 'control_actor', arguments: { action: 'list', tag: FIRE_TAG, summary: true }, expected: 'success', assertions: [
    { path: `${R}.totalCount`, equals: 2, label: 'replaced again, not joined' }] },
  { scenario: 'Cleanup: the copy\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:copyTest}' }, expected: 'success|not found' },
  { scenario: 'Setup: the canyon level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: CANYON, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the canyon\'s 40 m floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: CANYON_FLOOR, location: { x: 0, y: 0, z: -50 }, scale: [40, 10, 1] }, expected: 'success' },
  { scenario: 'Setup: the canyon saved', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'ERROR: the canyon fire naming the ranch\'s Blueprint is refused, nothing written', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: { x: 0, y: 0, z: 0 }, sizeCm: { x: 3600, y: 800 }, cellCm: 200, fuelModel: 2, ignitions: [{ x: -1600, y: 0, z: 0 }], blueprintPath: RANCH_BP }, expected: 'error|BLUEPRINT_IN_USE', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: `${DIR}/${RANCH}`, label: 'the ranch level that places it named' }] },
  { scenario: 'COMPILE: the canyon fire, every default, a grid of its own', toolName: 'animation_physics', arguments: { action: 'compile_fire_spread', center: { x: 0, y: 0, z: 0 }, sizeCm: { x: 3600, y: 800 }, cellCm: 200, fuelModel: 2, ignitions: [{ x: -1600, y: 0, z: 0 }], watch: [{ x: 1600, y: 0, z: 0 }], windMs: 4, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'canyonTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.blueprintPath`, equals: `${CANYON_BP}.BP_FireDirector`, label: 'a Blueprint of the canyon\'s own' },
    { path: `${R}.grid.nx`, equals: 19, label: '19 cells along 36 m' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'Setup: the canyon saved with its fire', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'Setup: back to the ranch', toolName: 'manage_level', arguments: { action: 'load', levelPath: `${DIR}/${RANCH}`, streaming: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'RUN: the ranch still burns its own grid: its kept Play test passes', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:ranchTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },

  // two levels of one name: the second's default Blueprint and look are numbered, never the first's
  { scenario: 'Setup: a level in one folder', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: PLAIN, levelPath: `${DIR}/East`, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: its 20 m floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: `PFloorEast_${ts}`, location: { x: 0, y: 0, z: -50 }, scale: [20, 20, 1] }, expected: 'success' },
  { scenario: 'COMPILE: its fire, every default', toolName: 'animation_physics', arguments: PLAIN_ARGS, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.blueprintPath`, equals: `${PLAIN_FIRE}/BP_FireDirector.BP_FireDirector`, label: 'the first default Blueprint' },
    { path: `${R}.clockCollection`, equals: `${PLAIN_FIRE}/MPC_Fire_FireDirector_Cells.MPC_Fire_FireDirector_Cells`, label: 'its look beside it' }] },
  { scenario: 'Setup: saved with its fire', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'Setup: a level of the same name in another folder', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: PLAIN, levelPath: `${DIR}/West`, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: its 20 m floor too', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: `PFloorWest_${ts}`, location: { x: 0, y: 0, z: -50 }, scale: [20, 20, 1] }, expected: 'success' },
  { scenario: 'COMPILE: its fire, every default: a Blueprint and a look of its own, not the other level\'s', toolName: 'animation_physics', arguments: PLAIN_ARGS, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.blueprintPath`, equals: `${PLAIN_FIRE}/BP_FireDirector_2.BP_FireDirector_2`, label: 'the next default Blueprint' },
    { path: `${R}.clockCollection`, equals: `${PLAIN_FIRE}/MPC_Fire_FireDirector_2_Cells.MPC_Fire_FireDirector_2_Cells`, label: 'a fire clock of its own' },
    { path: `${R}.material`, equals: `${PLAIN_FIRE}/M_Fire_FireDirector_2_Cells.M_Fire_FireDirector_2_Cells`, label: 'and a material of its own' }] },
  { scenario: 'Setup: saved with its fire', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },

  { scenario: 'Cleanup: the ranch test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:ranchTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the canyon test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:canyonTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the ranch\'s fire assets', toolName: 'manage_asset', arguments: { action: 'delete', path: `/Game/Fire/${RANCH}`, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the canyon\'s fire assets', toolName: 'manage_asset', arguments: { action: 'delete', path: `/Game/Fire/${CANYON}`, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the copy\'s fire assets', toolName: 'manage_asset', arguments: { action: 'delete', path: `/Game/Fire/${RANCH_COPY}`, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the same-named levels\' fire assets', toolName: 'manage_asset', arguments: { action: 'delete', path: PLAIN_FIRE, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('fire-spread', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
