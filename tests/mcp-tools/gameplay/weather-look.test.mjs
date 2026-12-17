#!/usr/bin/env node
/**
 * compile_weather_surfaces seen in a rendered frame: a 10 m floor with a 3 m roof slab over its middle, in a level of its
 * own lit by a sun, a sky atmosphere and a real-time sky light (outdoors by day, so a wet floor shows the sky in it).
 * Looks are kept of the open floor and of the floor under the roof before any weather; after snow (4 cm on open ground)
 * the open view is changed around the floor and the covered view stays the same, and after rain the open floor shows
 * wet (changed again from the dry look) while the covered floor still looks dry. Wet is judged as a person standing on
 * the floor sees it, at eye height with the sky in frame and mirrored in the film: seen straight down with nothing else
 * in frame, a camera's eye adaptation brightens a floor that went darker all over back towards its dry look, so from
 * there the light off the floor is judged instead, before the tone mapper. A compile into another folder replaces the
 * overlay an earlier one set, and says which (replacedOverlay). The snow compile's reply names the roof as what sets
 * the sky plane and what covers the floor. Needs an editor that renders.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPWeatherLook_${ts}`;
const DIR = `/Game/WeatherLook_${ts}`;
const FLOOR = `WLFloor_${ts}`, ROOF = `WLRoof_${ts}`;
const OPEN = `WLOpenCam_${ts}`, COVERED = `WLCoveredCam_${ts}`, WIDE = `WLWideCam_${ts}`, EYE = `WLEyeCam_${ts}`;
const X = 62000, Y = 62000;
const R = 'structuredContent.result';
const SAMPLE = { rays: 96, siteCm: 50, actorNames: [FLOOR, ROOF], weatherFolder: `${DIR}/Weather` };
const spawn = (actorName, classPath, location, extra = {}) => ({ scenario: `Setup: ${actorName}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath, actorName, location, tags: [TAG], ...extra }, options: { generateTest: false }, expected: 'success' });
const capture = (name, camera, source = 'ldr') => ({ scenario: `CREATE: the ${name} look before any weather`, toolName: 'inspect', arguments: { action: 'capture_look', name: `${name}_${ts}`, camera, width: 256, source }, expected: 'success', timeoutMs: 600000, assertions: [
  { path: `${R}.black`, exists: false, label: 'the frame shows the scene' }] });
const diff = (name, camera, verdict, label) => ({ scenario: `READ: ${label}`, toolName: 'inspect', arguments: { action: 'diff_look', name: `${name}_${ts}`, camera }, expected: 'success', timeoutMs: 600000, assertions: [
  { path: `${R}.verdict`, equals: verdict, label: verdict }] });

const testCases = [
  { scenario: 'Setup: a lit level of its own', toolName: 'build_environment', arguments: { action: 'create_lighting_enabled_level', path: `/Game/MCPTest/WeatherLookLevel_${ts}`, discardUnsaved: true }, options: { generateTest: false }, expected: 'success' },
  spawn(FLOOR, '/Engine/BasicShapes/Cube', { x: X, y: Y, z: -10 }, { scale: [10, 10, 0.2] }),
  spawn(ROOF, '/Engine/BasicShapes/Cube', { x: X, y: Y, z: 250 }, { scale: [3, 3, 0.1] }),
  // the open floor from above one side, away from the roof; the covered floor straight down from low under the roof's
  // middle, so the view stays inside the part no flake reaches (the 15 degree cone reaches 66 cm in under the 3 m roof)
  spawn(OPEN, '/Script/Engine.CameraActor', { x: X + 350, y: Y - 350, z: 260 }, { rotation: { pitch: -70, yaw: 0, roll: 0 } }),
  spawn(COVERED, '/Script/Engine.CameraActor', { x: X, y: Y, z: 40 }, { rotation: { pitch: -89, yaw: 0, roll: 0 } }),
  // the whole scene at an angle, roof and floor, whose frames (the diff's test images) show the snow line at the roof
  spawn(WIDE, '/Script/Engine.CameraActor', { x: X - 650, y: Y - 650, z: 420 }, { rotation: { pitch: -30, yaw: 45, roll: 0 } }),
  // a person at the floor's edge looking along it, the roof off to one side and the sky over the far edge
  spawn(EYE, '/Script/Engine.CameraActor', { x: X + 480, y: Y - 350, z: 170 }, { rotation: { pitch: -12, yaw: 180, roll: 0 } }),
  capture('WeatherOpen', OPEN),
  capture('WeatherOpenLight', OPEN, 'hdr'),
  capture('WeatherEye', EYE),
  capture('WeatherCovered', COVERED),
  capture('WeatherWide', WIDE),
  diff('WeatherWide', WIDE, 'same', 'the whole scene before any weather (its frame kept)'),

  { scenario: 'COMPILE: snow, baked and shown on the floor and the roof', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', precipitation: 'snow', rateMmH: 2, hours: 2, ...SAMPLE }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.written`, length: 2, label: 'both meshes' },
    { path: `${R}.written.0.overlay`, equals: true, label: 'the floor shows it' },
    { path: `${R}.skySetBy`, equals: ROOF, label: 'the roof sets the sky plane (the lights and cameras block nothing)' },
    { path: `${R}.shelter.0.actor`, equals: ROOF, label: 'and is what covers the floor under it' },
    { path: `${R}.shelter`, length: 1, label: 'nothing else covers it' }] },
  diff('WeatherOpen', OPEN, 'changed', 'the open floor looks snowed on'),
  diff('WeatherCovered', COVERED, 'same', 'the floor under the roof looks as it was'),
  diff('WeatherWide', WIDE, 'changed', 'the whole scene snowed on, but under the roof'),

  { scenario: 'COMPILE: rain into the same maps', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', precipitation: 'rain', rateMmH: 5, hours: 1, ...SAMPLE }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.written.0.maxWetness`, equals: 1, label: 'the open floor is wet' },
    { path: `${R}.written.0.replacedOverlay`, exists: false, label: 'the floor\'s own look set again: no other overlay replaced' }] },
  // the snow channel was kept, so snow over the wet film; a fresh map for rain alone comes from a new folder
  { scenario: 'COMPILE: rain alone', toolName: 'animation_physics', arguments: { action: 'compile_weather_surfaces', precipitation: 'rain', rateMmH: 5, hours: 1, ...SAMPLE, weatherFolder: `${DIR}/Rain` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.written.0.material`, includes: `${DIR}/Rain/`, label: 'its own instance' },
    { path: `${R}.written.0.replacedOverlay`, includes: `${DIR}/Weather/`, label: 'says it replaced the overlay the snow compile set' }] },
  diff('WeatherEye', EYE, 'changed', 'the open floor looks wet from eye height'),
  diff('WeatherOpenLight', OPEN, 'changed', 'the light off the open floor changed, seen from above'),
  diff('WeatherCovered', COVERED, 'same', 'the floor under the roof still looks dry'),
  diff('WeatherWide', WIDE, 'changed', 'the whole scene wet, but under the roof'),

  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('weather-look', testCases, {});
