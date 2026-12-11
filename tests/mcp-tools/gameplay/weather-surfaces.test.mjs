#!/usr/bin/env node
/**
 * audit_weather_surfaces and compile_weather_surfaces on a level built from EngineWire's own tools: a 20 m floor, a
 * 4 m roof slab 3 m up over it, a 1 m box and a 2 m slab tilted 30 degrees, all of the engine's cube. Snow falling
 * straight (2 mm/h of water for 2 h at 100 kg/m^3 lies 4 cm deep on open level ground): the floor under the roof gets
 * none (exposure 0), the open floor, the roof and the box top get the full 4 cm, the 30 degree slab cos 30 of it, and
 * the box's vertical sides shed theirs (steeper than the 50 degree angle of repose). A wind of 0.5 m/s tilts the fall
 * 27 degrees: the windward part under the roof is reached, the leeward part is not. Rain wets the open floor fully and
 * leaves the covered floor dry; a drizzle below the drying rate leaves everything dry. compile bakes it into a map per
 * mesh over its lightmap UVs, shows it with an overlay material made through the material tools, and keeps a Play test whose probes drop random flakes in the running game: none reach the covered
 * patches, and the exposed patches get their predicted share. Powder (50 kg/m^3, 25 degree repose) lies 8 cm and slides
 * off the 30 degree slab; flakes at 0.5 m/s in a 0.5 m/s wind come in at 45 degrees; a drizzle fills 0.8 of a 0.25 mm
 * film; a draft pass keeps to its site budget; a heavy wet snowfall (24 cm on the roof) is written at a 30 cm scale
 * with probes of its own. A low table (a 5 cm top 60 cm up, closer to the floor than the snow's neighbour reach at a
 * 60 cm site size) keeps its 4 cm, and the floor under it stays bare: snow moves only where no solid lies between.
 * Missing actors and Play are refused, and a probe Blueprint that is no actor is refused before anything is written
 * (no map baked). A compile's level changes (the overlays, the probes) are one undo step.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/WeatherSurfaces_${ts}`;
const FLOOR = `WFloor_${ts}`, ROOF = `WRoof_${ts}`, BOX = `WBox_${ts}`, SLAB = `WSlab_${ts}`, BALL = `WBall_${ts}`, TABLE = `WTable_${ts}`, SHED = `WShed_${ts}`, PORCH = `WPorch_${ts}`;
const ALL = [FLOOR, ROOF, BOX, SLAB];
const Y = 60000;
const R = 'structuredContent.result';
const CUBE = '/Engine/BasicShapes/Cube';
const NOT_ACTOR = `${DIR}/BP_NotActor`;
const SAMPLE = { rays: 96, siteCm: 50 };
const AT = {
  underRoof: { x: 0, y: Y, z: 0 }, open: { x: 0, y: Y + 700, z: 0 }, roof: { x: 0, y: Y, z: 310 }, boxTop: { x: 800, y: Y, z: 100 },
  boxSide: { x: 850, y: Y, z: 50 }, slab: { x: -800, y: Y, z: 160 }, windward: { x: -150, y: Y, z: 0 }, leeward: { x: 150, y: Y, z: 0 }, shade45: { x: 300, y: Y, z: 0 },
};
const SNOW_POINTS = [AT.underRoof, AT.open, AT.roof, AT.boxTop, AT.boxSide, AT.slab];

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `WeatherSurfaces_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a 20 m floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: FLOOR, location: { x: 0, y: Y, z: -50 }, scale: [20, 20, 1] }, expected: 'success' },
  { scenario: 'Setup: a 4 m roof slab, 3 m up', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: ROOF, location: { x: 0, y: Y, z: 300 }, scale: [4, 4, 0.2] }, expected: 'success' },
  { scenario: 'Setup: a 1 m box', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: BOX, location: { x: 800, y: Y, z: 50 } }, expected: 'success' },
  { scenario: 'Setup: a slab tilted 30 degrees', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: SLAB, location: { x: -800, y: Y, z: 150 }, rotation: { pitch: 30, yaw: 0, roll: 0 }, scale: [2, 2, 0.1] }, expected: 'success' },
  { scenario: 'Setup: saved', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },

  { scenario: 'AUDIT: snow falling straight', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, points: SNOW_POINTS }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.surfaces`, length: 4, label: 'four surfaces' },
    { path: `${R}.snow.openDepthCm`, approximately: 4, tolerance: 1e-6, label: '4 mm of water at 100 kg/m^3 is 4 cm' },
    { path: `${R}.coveredUpwardPct`, gte: 0.01, label: 'some upward area is covered' },
    { path: `${R}.points.0.exposure`, equals: 0, label: 'the floor under the roof sees no sky' },
    { path: `${R}.points.0.snowCm`, equals: 0, label: 'and gets no snow' },
    { path: `${R}.points.1.exposure`, equals: 1, label: 'the open floor sees all of it' },
    { path: `${R}.points.1.snowCm`, approximately: 4, tolerance: 0.01, label: 'and gets the open depth' },
    { path: `${R}.points.2.snowCm`, approximately: 4, tolerance: 0.01, label: 'the roof too' },
    { path: `${R}.points.3.snowCm`, approximately: 4, tolerance: 0.01, label: 'the box top too' },
    { path: `${R}.points.4.snowCm`, equals: 0, label: 'the box side sheds its snow (steeper than the angle of repose)' },
    { path: `${R}.points.5.snowCm`, approximately: 3.4641, tolerance: 0.01, label: 'the 30 degree slab catches cos 30 of it' }] },
  { scenario: 'AUDIT: a wind tilts the fall', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', windMs: { x: 0.5, y: 0 }, ...SAMPLE, points: [AT.windward, AT.leeward] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.fallDirection.0`, approximately: 0.4472, tolerance: 1e-4, label: 'the fall tilted by the wind' },
    { path: `${R}.points.0.exposure`, gte: 0.2, label: 'the windward part under the roof is reached' },
    { path: `${R}.points.1.exposure`, equals: 0, label: 'the leeward part is not' }] },
  { scenario: 'AUDIT: rain wets what it reaches', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, ...SAMPLE, points: [AT.underRoof, AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.wetness`, equals: 0, label: 'the covered floor stays dry' },
    { path: `${R}.points.1.wetness`, equals: 1, label: 'the open floor is fully wet' }] },
  { scenario: 'AUDIT: a drizzle below the drying rate', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 0.1, hours: 3, ...SAMPLE, points: [AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.wetness`, equals: 0, label: 'it dries as fast as it falls' }] },
  { scenario: 'Setup: a low table, 60 cm up, off by itself', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: TABLE, location: { x: 500, y: Y - 600, z: 60 }, scale: [1.8, 0.8, 0.05] }, expected: 'success' },
  { scenario: 'AUDIT: the table top keeps its snow and none pours through it onto the floor under it', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [FLOOR, TABLE], precipitation: 'snow', rateMmH: 2, hours: 2, rays: 96, siteCm: 60, points: [{ x: 500, y: Y - 600, z: 65 }, { x: 500, y: Y - 600, z: 0 }] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.snowCm`, approximately: 4, tolerance: 0.2, label: 'the table top holds the open depth' },
    { path: `${R}.points.1.snowCm`, equals: 0, label: 'the floor under the table stays bare' }] },
  // a shed 6 m long, 3 m deep and 2.6 m tall with a flat 3 x 2 m porch roof on its south side, its top flush with the
  // shed's, read at a coarse 1.4 m site size: the walls' snow drops to their own foot, so the floor under the porch
  // stays as bare as the roof keeps it, never fed by snow drifting in sideways from the walls beside it
  { scenario: 'Setup: a shed, 6 x 3 m and 2.6 m tall, off by itself', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: SHED, location: { x: -400, y: Y + 600, z: 130 }, scale: [6, 3, 2.6] }, expected: 'success' },
  { scenario: 'Setup: a flat porch roof on its south side, 2.5 m up', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: PORCH, location: { x: -400, y: Y + 350, z: 255 }, scale: [3, 2, 0.1] }, expected: 'success' },
  { scenario: 'AUDIT: on a calm night the walls\' snow falls to their foot and none drifts in under the porch roof', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [FLOOR, SHED, PORCH], precipitation: 'snow', rateMmH: 2, hours: 2, rays: 96, siteCm: 50, maxSites: 12000, points: [{ x: -400, y: Y + 370, z: 0 }, { x: -400, y: Y - 700, z: 0 }] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.snowCm`, lte: 0.5, label: 'the floor under the porch roof stays bare' },
    { path: `${R}.points.1.snowCm`, approximately: 4, tolerance: 0.2, label: 'open ground the open depth' }] },
  { scenario: 'Setup: a ball, far off', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: BALL, location: { x: 0, y: Y + 4000, z: 50 } }, expected: 'success' },
  { scenario: 'ERROR: a budget of fewer sites than the ball has triangles', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [BALL], precipitation: 'snow', maxSites: 100 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no such actor', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [`Nothing_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'AUDIT: powder (50 kg/m^3, a 25 degree angle of repose) lies twice as deep and slides off the 30 degree slab', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, snowDensity: 50, reposeDeg: 25, ...SAMPLE, points: [AT.open, AT.slab, AT.roof] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.snow.openDepthCm`, approximately: 8, tolerance: 1e-6, label: '4 mm of water at 50 kg/m^3 is 8 cm' },
    { path: `${R}.points.0.snowCm`, approximately: 8, tolerance: 0.02, label: 'the open floor gets the open depth' },
    { path: `${R}.points.1.snowCm`, equals: 0, label: 'the 30 degree slab is steeper than powder\'s repose: it sheds' },
    { path: `${R}.points.2.snowCm`, approximately: 8, tolerance: 0.02, label: 'the flat roof keeps it' }] },
  { scenario: 'AUDIT: flakes falling at 0.5 m/s in a 0.5 m/s wind come in at 45 degrees, within 5 degrees', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'snow', fallSpeedMs: 0.5, windMs: { x: 0.5, y: 0 }, coneDeg: 5, ...SAMPLE, points: [AT.windward, AT.shade45] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.fallDirection.0`, approximately: 0.7071, tolerance: 1e-4, label: 'the fall at 45 degrees' },
    { path: `${R}.points.0.exposure`, gte: 0.99, label: 'the windward part under the roof sees the whole tilted sky' },
    { path: `${R}.points.1.exposure`, equals: 0, label: 'the floor the roof shades from 40 to 50 degrees none of it' }] },
  { scenario: 'AUDIT: sealed paving that holds a 0.25 mm film, a 0.3 mm/h drizzle drying at 0.1 mm/h', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 0.3, hours: 1, filmMm: 0.25, dryingMmH: 0.1, ...SAMPLE, points: [AT.open, AT.underRoof] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.points.0.wetness`, approximately: 0.8, tolerance: 0.01, label: '(0.3 - 0.1) mm over the hour fills 0.8 of the film' },
    { path: `${R}.points.1.wetness`, equals: 0, label: 'the covered paving stays dry' }] },
  { scenario: 'AUDIT: a quick draft pass of at most 600 sites', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, rays: 96, siteCm: 50, maxSites: 600, minSiteCm: 25, refine: 0.5, points: [AT.underRoof, AT.open] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.sites`, lte: 600, label: 'within the budget' },
    { path: `${R}.siteCm`, gte: 100, label: 'the spacing widened to fit it' },
    { path: `${R}.points.0.wetness`, equals: 0, label: 'still dry under the roof' },
    { path: `${R}.points.1.wetness`, equals: 1, label: 'and wet in the open' }] },

  { scenario: 'Setup: an interface that is no actor', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: NOT_ACTOR, blueprintType: 'Interface' }, expected: 'success' },
  { scenario: 'ERROR: a probe Blueprint that is no actor, refused before any write', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', ...SAMPLE, weatherFolder: `${DIR}/Refused`, keepPlayTest: true, probeBlueprintPath: NOT_ACTOR }, expected: 'error|NOT_AN_ACTOR_BLUEPRINT', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.message', includes: 'nothing was written', label: 'says so' }] },
  { scenario: 'VERIFY: the refused compile baked no map', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/Refused/T_Weather_${FLOOR}_StaticMeshComponent0` }, expected: 'success', assertions: [
    { path: `${R}.exists`, equals: false, label: 'no map written' }] },
  { scenario: 'COMPILE: snow written to the meshes, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Weather`, keepPlayTest: true, probeBlueprintPath: `${DIR}/BP_Probe`, probePrefix: `WProbe_${ts}` }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'probeTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written`, length: 4, label: 'every mesh written' },
    { path: `${R}.written.1.maxSnowCm`, approximately: 4, tolerance: 0.05, label: 'the roof carries the open depth' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'the floor shows it' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the overlays and probes are one undo step' },
    { path: `${R}.written.0.uvChannel`, equals: 1, label: 'over the lightmap UVs' },
    { path: `${R}.written.0.material`, includes: 'MI_Weather_', label: 'its own instance' },
    { path: `${R}.depthScaleCm`, equals: 50, label: 'R stands for 50 cm' },
    { path: `${R}.probes`, length: 5, label: 'two covered, two partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'a covered patch' },
    { path: `${R}.probes.0.predictedShare`, equals: 0, label: 'that no flake reaches' },
    { path: `${R}.probes.4.predictedShare`, gte: 0.95, label: 'the open patch gets nearly every flake' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' },
    { path: `${R}.playTest.expect`, length: 5, label: 'one assertion per probe' }] },
  { scenario: 'RUN: in the running game, no flake reaches a covered patch and the exposed ones get their share', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:probeTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: a heavy wet snowfall overnight, written at a 30 cm scale, with one covered and three partly exposed probes', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 6, hours: 12, snowDensity: 300, reposeDeg: 45, fallSpeedMs: 1.5, coneDeg: 10, depthScaleCm: 30, rays: 96, siteCm: 50, maxSites: 20000, minSiteCm: 10, refine: 0.25, weatherFolder: `${DIR}/Weather`, keepPlayTest: true, probeBlueprintPath: `${DIR}/BP_Probe`, probePrefix: `WProbeH_${ts}`, probesCovered: 1, probesPartial: 3, probeFlakes: 200 }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'heavyTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written.1.maxSnowCm`, approximately: 24, tolerance: 0.3, label: '72 mm of water at 300 kg/m^3 lies 24 cm on the roof' },
    { path: `${R}.depthScaleCm`, equals: 30, label: 'R stands for 30 cm' },
    { path: `${R}.probes`, length: 5, label: 'one covered, three partly exposed and one open probe' },
    { path: `${R}.probes.0.covered`, equals: true, label: 'the covered one first' },
    { path: `${R}.probes.1.covered`, equals: false, label: 'then the partly exposed' },
    { path: `${R}.probeFlakesPerTick`, equals: 200, label: '200 flakes a tick each' },
    { path: `${R}.playTest.expect`, length: 5, label: 'one assertion per probe' }] },
  { scenario: 'RUN: the overnight snowfall\'s probes in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:heavyTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: rain into the same maps and materials, on stone holding a 1 mm film and drying at 0.5 mm/h', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, filmMm: 1, dryingMmH: 0.5, ...SAMPLE, weatherFolder: `${DIR}/Weather` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.written`, length: 4, label: 'every mesh rewritten' },
    { path: `${R}.written.0.maxWetness`, equals: 1, label: 'the open floor is wet' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'still shown' },
    { path: `${R}.weatherFolder`, equals: `${DIR}/Weather`, label: 'in the folder named' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:probeTest}' }, expected: 'success|not found' },
  ...[0, 1, 2, 3, 4].map(i => ({ scenario: `Cleanup: probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbe_${ts}_${i}` }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the overnight test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:heavyTest}' }, expected: 'success|not found' },
  ...[0, 1, 2, 3, 4].map(i => ({ scenario: `Cleanup: overnight probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbeH_${ts}_${i}` }, expected: 'success|not found' })),
  ...[...ALL, BALL, TABLE, SHED, PORCH].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('weather-surfaces', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
