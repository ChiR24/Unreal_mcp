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
 * patches, and the exposed patches get their predicted share. Missing actors and Play are refused.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/WeatherSurfaces_${ts}`;
const FLOOR = `WFloor_${ts}`, ROOF = `WRoof_${ts}`, BOX = `WBox_${ts}`, SLAB = `WSlab_${ts}`;
const ALL = [FLOOR, ROOF, BOX, SLAB];
const Y = 60000;
const R = 'structuredContent.result';
const CUBE = '/Engine/BasicShapes/Cube';
const SAMPLE = { rays: 96, siteCm: 50 };
const AT = {
  underRoof: { x: 0, y: Y, z: 0 }, open: { x: 0, y: Y + 700, z: 0 }, roof: { x: 0, y: Y, z: 310 }, boxTop: { x: 800, y: Y, z: 100 },
  boxSide: { x: 850, y: Y, z: 50 }, slab: { x: -800, y: Y, z: 160 }, windward: { x: -150, y: Y, z: 0 }, leeward: { x: 150, y: Y, z: 0 },
};
const SNOW_POINTS = [AT.underRoof, AT.open, AT.roof, AT.boxTop, AT.boxSide, AT.slab];

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `WeatherSurfaces_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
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
  { scenario: 'ERROR: no such actor', toolName: 'animation_physics', arguments: { action: 'audit_weather_surfaces', actorNames: [`Nothing_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },

  { scenario: 'COMPILE: snow written to the meshes, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE, weatherFolder: `${DIR}/Weather`, keepPlayTest: true, probeBlueprintPath: `${DIR}/BP_Probe`, probePrefix: `WProbe_${ts}` }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'probeTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.written`, length: 4, label: 'every mesh written' },
    { path: `${R}.written.1.maxSnowCm`, approximately: 4, tolerance: 0.05, label: 'the roof carries the open depth' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'the floor shows it' },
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
  { scenario: 'COMPILE: rain into the same maps and materials', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL, precipitation: 'rain', rateMmH: 5, hours: 1, ...SAMPLE, weatherFolder: `${DIR}/Weather` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.written`, length: 4, label: 'every mesh rewritten' },
    { path: `${R}.written.0.maxWetness`, equals: 1, label: 'the open floor is wet' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'still shown' },
    { path: `${R}.weatherFolder`, equals: `${DIR}/Weather`, label: 'in the folder named' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', actorNames: ALL }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:probeTest}' }, expected: 'success|not found' },
  ...[0, 1, 2, 3, 4].map(i => ({ scenario: `Cleanup: probe ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `WProbe_${ts}_${i}` }, expected: 'success|not found' })),
  ...ALL.map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('weather-surfaces', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
