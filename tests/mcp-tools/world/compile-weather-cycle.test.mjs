#!/usr/bin/env node
// build_environment compile_weather_cycle and audit_weather_cycle: a sky rig, a height fog and a rain emitter are keyed
// into a looping day at 45 degrees north at midsummer, with a weather schedule; the proof finds the sun on its solar
// path, dark at night, every channel smooth and seamless at the loop, and the rain shown only in rain and storm. The
// same day audited for the southern hemisphere fails sun_path, a day drawn from the weather chain passes too, and a
// missing sun, an unknown state and a missing sequence are refused. A winter day of 4 h segments keyed hourly from a
// chain over clear, overcast and snow is played nowhere, and audited at 49 samples; a missing snow emitter is refused.
// A day entered at 07:30 starts its player's loop there, and played in game the sun stands where 07:30 puts it.
// (tests/mcp-tools/world/compile-weather-cycle.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const RIG = `WC_${ts}`;
const FOG = `WCFog_${ts}`;
const RAIN = `WCRain_${ts}`;
const SNOW = `WCSnow_${ts}`;
const SEQ = `/Game/MCPTest/LS_Day_${ts}`;
const SEQ2 = `/Game/MCPTest/LS_Winter_${ts}`;
const schedule = ['clear', 'overcast', 'rain', 'storm', 'rain', 'overcast', 'clear', 'fog'];
const cycle = {
  action: 'compile_weather_cycle', sequencePath: SEQ, latitude: 45, dayOfYear: 172, dayLengthSeconds: 240, schedule,
  // The rig reuses a sky light the level already has (a world draws one), so the cycle keys the one it reports.
  sunActor: `${RIG}_Sun`, skyLightActor: '${captured:rigSkyLight}', fogActor: FOG, rainActor: RAIN,
};

const testCases = [
  { scenario: 'Setup: a sky rig (sun, sky light, atmosphere)', toolName: 'build_environment', arguments: { action: 'create_atmosphere_actor', kind: 'sky_sphere', name: RIG, lightMobility: 'stationary' }, expected: 'success', captureResult: [{ key: 'rigSkyLight', fromField: 'result.skyLightActor' }, { key: 'rigCreated', fromField: 'result.createdActors' }], assertions: [
    { path: 'structuredContent.result.sunMobility', includes: 'Stationary', label: 'the sun as asked' },
    { path: 'structuredContent.result.skyLightMobility', includes: 'Stationary', label: 'the sky light as asked' },
  ] },
  { scenario: 'Setup: a height fog', toolName: 'build_environment', arguments: { action: 'create_atmosphere_actor', kind: 'fog_volume', name: FOG }, expected: 'success' },
  { scenario: 'Setup: a rain emitter stand-in', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: RAIN, location: { x: 0, y: 0, z: 3000 } }, expected: 'success' },
  { scenario: 'COMPILE: the day keyed and proved', toolName: 'build_environment', arguments: cycle, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.sun_path.failed', equals: 0, label: 'the sun on its solar path' },
    { path: 'structuredContent.result.proof.rules.sun_path.checked', gte: 97, label: 'the whole day sampled' },
    { path: 'structuredContent.result.proof.rules.night.failed', equals: 0, label: 'dark while the sun is down' },
    { path: 'structuredContent.result.proof.rules.continuous.failed', equals: 0, label: 'no jumps' },
    { path: 'structuredContent.result.proof.rules.loop.failed', equals: 0, label: 'no seam at the loop' },
    { path: 'structuredContent.result.proof.rules.precipitation.checked', equals: 8, label: 'every segment judged' },
    { path: 'structuredContent.result.proof.rules.precipitation.failed', equals: 0, label: 'rain only in rain and storm' },
    { path: 'structuredContent.result.proof.rules.resolves.failed', equals: 0, label: 'every binding resolves' },
    { path: 'structuredContent.result.segments', length: 8, label: 'eight 3 h segments' },
    { path: 'structuredContent.result.sunriseHour', approximately: 4.3, tolerance: 0.3, label: 'midsummer sunrise at 45 N' },
    { path: 'structuredContent.result.player', equals: `LS_Day_${ts}_Player`, label: 'played in game' },
    { path: 'structuredContent.result.startHour', equals: 0, label: 'play enters the day at midnight unless asked' },
  ] },
  // A level whose crowd schedule starts at 07:30 wants its day to start there too: the player enters its loop at the
  // hour asked (a 240 s day: 07:30 is 75 s in).
  { scenario: 'COMPILE: the day entered at 07:30 when play starts', toolName: 'build_environment', arguments: { ...cycle, startHour: 7.5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.startHour', equals: 7.5, label: 'the hour play starts at' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the day itself unchanged and proved' },
  ] },
  { scenario: 'INFO: the player starts its loop 75 s in', toolName: 'inspect', arguments: { action: 'get_property', name: `LS_Day_${ts}_Player`, propertyPath: 'PlaybackSettings.StartTime' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.value', equals: 75, label: '07:30 of a 240 s day' },
  ] },
  // The light and fog values are their components' properties, keyed on each component's own binding: on the actor as
  // RootComponent.Intensity, play wrote the float over the sun's RootComponent pointer and the editor crashed at Play.
  { scenario: "INFO: the sun's intensity is keyed on its light component's binding, none on the actor's", toolName: 'manage_sequence', arguments: { action: 'list_tracks', path: SEQ }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tracks', includesObject: { displayName: 'Intensity', bindingName: `${RIG}_Sun/LightComponent0` }, label: 'on the component binding' },
    { path: 'structuredContent.result.tracks', includesObject: { displayName: 'Transform', bindingName: `${RIG}_Sun` }, label: 'the turn on the actor' },
    { path: 'structuredContent.result.tracks', notIncludesObject: { displayName: 'Intensity', bindingName: `${RIG}_Sun` }, label: 'no float track on the actor' },
    { path: 'structuredContent.result.trackCount', equals: 6, label: 'compiled twice, one track each: the turn, intensity, temperature, sky, fog, rain' },
  ] },
  { scenario: 'PLAY: the day plays in game', toolName: 'control_editor', arguments: { action: 'play', control: 'play' }, expected: 'success', timeoutMs: 30000 },
  // 07:30 local solar time at 45 N at midsummer: the sun 32 degrees up (a few seconds of the 240 s day add a degree each).
  { scenario: 'PLAY: the played sun stands where 07:30 puts it', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${RIG}_Sun` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.rotation.0', approximately: -34, tolerance: 6, label: 'pitch is minus the solar elevation' },
  ] },
  { scenario: 'PLAY: stop', toolName: 'control_editor', arguments: { action: 'play', control: 'stop' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'AUDIT: the day as it stands passes', toolName: 'build_environment', arguments: { action: 'audit_weather_cycle', sequencePath: SEQ, latitude: 45, dayOfYear: 172 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.states.2', equals: 'rain', label: 'the states marked' },
  ] },
  { scenario: 'AUDIT: judged for 45 S the sun is off its path', toolName: 'build_environment', arguments: { action: 'audit_weather_cycle', sequencePath: SEQ, latitude: -45, dayOfYear: 172 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.sun_path.failed', gte: 10, label: 'on sun_path' },
  ] },
  { scenario: 'COMPILE: a day drawn from the weather chain', toolName: 'build_environment', arguments: { ...cycle, schedule: undefined, seed: 3, persistence: 0.3 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.keys', gte: 49, label: 'keyed every half hour and more' },
  ] },
  { scenario: 'Setup: a snow emitter stand-in', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: SNOW, location: { x: 0, y: 0, z: 3200 } }, expected: 'success' },
  { scenario: 'COMPILE: a winter day of 4 h segments blended over 2 h, keyed hourly, its chain over clear, overcast and snow, not played in game', toolName: 'build_environment', arguments: { ...cycle, sequencePath: SEQ2, schedule: undefined, states: ['clear', 'overcast', 'snow'], segmentHours: 4, blendHours: 2, keyMinutes: 60, snowActor: SNOW, sunLux: 8, skyIntensity: 1.5, playInGame: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.segments', length: 6, label: 'six 4 h segments' },
    { path: 'structuredContent.result.segments.1.fromHour', equals: 4, label: 'the second from 4 h' },
    { path: 'structuredContent.result.keys', gte: 25, label: 'every hour keyed' },
    { path: 'structuredContent.result.keys', lte: 29, label: 'hourly, not every half hour' },
    { path: 'structuredContent.result.player', exists: false, label: 'no player spawned' },
    { path: 'structuredContent.result.proof.rules.precipitation.failed', equals: 0, label: 'snow shown only in snow' },
  ] },
  { scenario: 'AUDIT: the winter day sampled 49 times', toolName: 'build_environment', arguments: { action: 'audit_weather_cycle', sequencePath: SEQ2, latitude: 45, dayOfYear: 172, samples: 49 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.samples', equals: 49, label: 'sampled as asked' },
    { path: 'structuredContent.result.states', length: 6, label: 'the six segments marked' },
  ] },
  { scenario: 'ERROR: a snow emitter that is not there', toolName: 'build_environment', arguments: { ...cycle, sequencePath: SEQ2, snowActor: `NoSnow_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a sun that is not there', toolName: 'build_environment', arguments: { ...cycle, sunActor: `NoSun_${ts}` }, expected: 'error|SUN_NOT_FOUND' },
  { scenario: 'ERROR: an unknown state', toolName: 'build_environment', arguments: { ...cycle, schedule: ['hail'] }, expected: 'error' },
  { scenario: 'ERROR: a sequence that is not there', toolName: 'build_environment', arguments: { action: 'audit_weather_cycle', sequencePath: `/Game/MCPTest/NoDay_${ts}` }, expected: 'error|INVALID_SEQUENCE' },
  // Only the rig actors setup made: the level's own sky light and atmosphere, when the rig reused them, stay.
  { scenario: 'Cleanup: the rig actors setup created', toolName: 'control_actor', arguments: { action: 'delete', actorNames: '${captured:rigCreated}' }, expected: 'success' },
  { scenario: 'Cleanup: the fog, rain, snow and player', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [FOG, RAIN, SNOW, `LS_Day_${ts}_Player`] }, expected: 'success' },
  { scenario: 'Cleanup: the sequence', toolName: 'manage_asset', arguments: { action: 'delete', paths: [SEQ, SEQ2], force: true }, expected: 'success' },
];

runToolTests('compile-weather-cycle', testCases, {});
