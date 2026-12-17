#!/usr/bin/env node
// manage_audio compile_soundscape and audit_soundscape: two 6 x 5 x 3 m rooms of engine cubes joined by a doorway,
// standing on open ground high above the level, with a machine in the west room. compile_acoustics gives the rooms
// their Audio Volumes; then wind is placed to be heard outside and kept quiet in the rooms, and a hum to be heard near
// the machine, under a voice budget. The proof hears the placed actors as the engine will; the audit passes on them
// and fails once the hum's emitters are gone. A second soundscape gives every optional layer parameter.
// (tests/mcp-tools/core/soundscape.test.mjs)

import fs from 'node:fs';
import path from 'node:path';
import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const projectPath = process.env.UE_PROJECT_PATH ?? '/data/Game/MCPtest/MCPtest.uproject';
const projectDir = projectPath.toLowerCase().endsWith('.uproject') ? path.dirname(projectPath) : projectPath;
const SOURCE_DIR = path.join(projectDir, 'Saved', 'MCPTest', `Soundscape_${ts}`);
const TAG = `MCPSoundscapeScene_${ts}`;
const PREFIX = `MCPScape${ts}`;
const FOLDER = `/Game/MCPTest_Soundscape_${ts}`;
const ACOUSTICS = `MCPScapeRooms${ts}`;
const MACHINE = `MCP_SoundscapeMachine_${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
const RATE = 48000;

function writeWav(file, samples) {
  const n = samples.length, data = Buffer.alloc(44 + n * 2);
  data.write('RIFF', 0); data.writeUInt32LE(36 + n * 2, 4); data.write('WAVE', 8); data.write('fmt ', 12);
  data.writeUInt32LE(16, 16); data.writeUInt16LE(1, 20); data.writeUInt16LE(1, 22); data.writeUInt32LE(RATE, 24);
  data.writeUInt32LE(RATE * 2, 28); data.writeUInt16LE(2, 32); data.writeUInt16LE(16, 34); data.write('data', 36); data.writeUInt32LE(n * 2, 40);
  for (let i = 0; i < n; i++) data.writeInt16LE(Math.max(-32767, Math.min(32767, Math.round(samples[i] * 32767))), 44 + i * 2);
  fs.writeFileSync(file, data);
}
function sounds() {
  fs.mkdirSync(SOURCE_DIR, { recursive: true });
  let seed = 99, low = 0;
  const wind = new Float64Array(4 * RATE), hum = new Float64Array(4 * RATE);
  for (let i = 0; i < wind.length; i++) {
    seed = (seed * 1103515245 + 12345) >>> 0;
    low += 0.02 * ((seed / 2147483648 - 1) - low);
    wind[i] = 2.5 * low * (0.8 + 0.2 * Math.sin(2 * Math.PI * 0.5 * i / RATE));
    const t = i / RATE;
    hum[i] = 0.2 * Math.sin(2 * Math.PI * 100 * t) + 0.1 * Math.sin(2 * Math.PI * 200 * t) + 0.05 * Math.sin(2 * Math.PI * 300 * t);
  }
  writeWav(path.join(SOURCE_DIR, 'Wind.wav'), wind);
  writeWav(path.join(SOURCE_DIR, 'Hum.wav'), hum);
}
const rel = (name) => path.relative(projectDir, path.join(SOURCE_DIR, name));

const piece = (name, x0, x1, y0, y1, z0, z1) => ({
  actorName: `MCP_Scape${name}_${ts}`,
  location: [(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2],
  scale: [(x1 - x0) / 100, (y1 - y0) / 100, (z1 - z0) / 100],
});
// Room A's inside runs x 90000-90600, room B's x 90620-91220, both y 90000-90500, z 5000-5300; ground all round.
const SCENE = [
  piece('Ground', 89000, 92200, 89200, 91300, 4960, 4980),
  piece('Floor', 89980, 91240, 89980, 90520, 4980, 5000),
  piece('Ceiling', 89980, 91240, 89980, 90520, 5300, 5320),
  piece('West', 89980, 90000, 90000, 90500, 5000, 5300),
  piece('East', 91220, 91240, 90000, 90500, 5000, 5300),
  piece('South', 89980, 91240, 89980, 90000, 5000, 5300),
  piece('North', 89980, 91240, 90500, 90520, 5000, 5300),
  piece('MiddleSouth', 90600, 90620, 90000, 90200, 5000, 5300),
  piece('MiddleNorth', 90600, 90620, 90300, 90500, 5000, 5300),
  piece('Lintel', 90600, 90620, 90200, 90300, 5200, 5300),
];
const MACHINE_PIECE = { actorName: MACHINE, location: [90200, 90400, 5050], scale: [1, 1, 1] };
const ROOMS = { center: { x: 90610, y: 90250, z: 5150 }, size: { x: 1600, y: 900, z: 700 }, yaw: 0, cellSize: 20, prefix: ACOUSTICS };
const REGION = { center: { x: 90600, y: 90250, z: 5175 }, size: { x: 3400, y: 2300, z: 550 }, yaw: 0, cellSize: 25, prefix: PREFIX, voiceBudget: 6, candidateSpacing: 300, seconds: 30 };
const WIND = { name: 'Wind', sound: `${FOLDER}/Wind`, zone: 'outside', heard: { minDb: -24, maxDb: -6 }, quietDb: -28, radius: 500, falloff: 4000 };
// The hum's layer is named for this run, so taking its emitters away below (by the layer's tag) takes no other's.
const HUM = { name: `Hum_${ts}`, sound: `${FOLDER}/Hum`, anchors: MACHINE, zone: 'near', near: 300, heard: { minDb: -12, maxDb: 0 }, quietDb: -24, radius: 150, falloff: 1500 };
const SCAPE = { ...REGION, layers: [WIND, HUM] };
// Every optional layer parameter given: the volumes an emitter may take, the occlusion trace and what it takes away,
// whether the Audio Volumes apply, and the share of the zone to hold. Breeze and drone keep the Audio Volumes, which the
// imported waves' own sound class (the engine's Master) leaves off, so each gets a sound class; the bed, heard everywhere
// from far off, keeps neither the Audio Volumes nor the occlusion trace, so it gets none.
const OPT = `MCPScapeOpt${ts}`;
const EXPLICIT = { occlusion: true, occlusionVolume: 0.3, occlusionLpf: 1500, ambientZones: true, share: 0.9 };
const BREEZE = { ...WIND, ...EXPLICIT, name: 'Breeze', volumes: [1, 0.84, 0.71, 0.5, 0.35, 0.25] };
const DRONE = { ...HUM, ...EXPLICIT, name: 'Drone', volumes: [1, 0.71, 0.5, 0.35] };
const BED = { name: 'Bed', sound: `${FOLDER}/Wind`, zone: 'all', heard: { minDb: -36, maxDb: 2 }, quietDb: -40, radius: 1000, falloff: 20000, volumes: [1, 0.5], occlusion: false, ambientZones: false, share: 0.9 };
const SCAPE_OPT = { ...REGION, prefix: OPT, voiceBudget: 7, seconds: 120, layers: [BREEZE, DRONE, BED] };
const ASSET = (name) => `${FOLDER}/${OPT}/${name}.${name}`;

const testCases = [
  { scenario: 'Setup: import the wind', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: rel('Wind.wav'), destinationPath: FOLDER }, expected: 'success' },
  { scenario: 'Setup: import the hum', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: rel('Hum.wav'), destinationPath: FOLDER }, expected: 'success' },
  { scenario: 'Setup: two rooms on open ground', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG, 'mcp.placement.ok'] }, actors: [...SCENE, MACHINE_PIECE] }, expected: 'success' },
  { scenario: 'Setup: the rooms\' Audio Volumes', toolName: 'manage_audio', arguments: { action: 'compile_acoustics', ...ROOMS, folder: `${FOLDER}/Acoustics` }, expected: 'success' },
  { scenario: 'WRITE: wind outside and a hum at the machine, placed and heard', toolName: 'manage_audio', arguments: { action: 'compile_soundscape', ...SCAPE, folder: FOLDER }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.listeners', gte: 150, label: 'listeners on the ground and in both rooms' },
    { path: 'structuredContent.result.rooms', gte: 2, label: 'the doorway parts two rooms' },
    { path: 'structuredContent.result.solver.status', equals: 'optimal', label: 'CP-SAT proves the placement optimal' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'every layer in its band in its zone, quiet elsewhere, within the voice budget, as predicted' },
    { path: 'structuredContent.result.proof.maxVoices', lte: 6, label: 'no listener within reach of more than six emitters' },
    { path: 'structuredContent.result.emitters', minLength: 2, label: 'emitters of both layers' },
    { path: 'structuredContent.result.undo.assetsKept', minLength: 2, label: 'the layer assets saved before the undo step are named as kept by undo' },
  ] },
  { scenario: 'WRITE: a recompile replaces them', toolName: 'manage_audio', arguments: { action: 'compile_soundscape', ...SCAPE, folder: FOLDER }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.removed', gte: 2, label: 'the first compile\'s emitters removed' },
    { path: 'structuredContent.result.notRemoved', length: 0, label: 'and none of them kept' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'and the proof holds' },
  ] },
  { scenario: 'READ: the audit passes on what was placed, listeners and spots stood as the compile stood them', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...SCAPE, listenerHeight: 170, listenerSpacing: 200, emitterHeight: 250, mergeRatio: 0.6, minRoomVolume: 4 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'every rule holds' },
  ] },
  { scenario: 'ERROR: anchors that only the soundscape\'s own emitters match (their labels and layer tags hold the hum\'s name) are none', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...SCAPE, layers: [WIND, { ...HUM, anchors: `Hum_${ts}` }] }, expected: 'error|NO_ANCHORS' },
  { scenario: 'WRITE: every optional layer parameter given, the Audio Volumes kept by a sound class where the wave\'s own leaves them off', toolName: 'manage_audio', arguments: { action: 'compile_soundscape', ...SCAPE_OPT, folder: FOLDER }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.solver.status', equals: 'optimal', label: 'CP-SAT proves the three-layer placement optimal in the time given' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'each layer in its band for its share of its zone, quiet elsewhere, within the voice budget, as predicted' },
    { path: 'structuredContent.result.assets', includes: ASSET('SC_Breeze'), label: 'the breeze keeps the Audio Volumes through a sound class made for it' },
    { path: 'structuredContent.result.assets', includes: ASSET('SC_Drone'), label: 'and the drone' },
    { path: 'structuredContent.result.assets', includes: ASSET('ATT_Bed'), label: 'the bed\'s attenuation' },
    { path: 'structuredContent.result.assets', notIncludes: ASSET('SC_Bed'), label: 'and no sound class: the Audio Volumes stay off for it, as its wave\'s own class has them' },
    { path: 'structuredContent.result.emitters', includesObject: { layer: 'Bed' }, label: 'the bed placed' },
  ] },
  { scenario: 'READ: the audit passes on them, given the same layers', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...SCAPE_OPT }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'every rule holds' },
    { path: 'structuredContent.result.audit.layers', length: 3, label: 'three layers heard' },
  ] },
  { scenario: 'Cleanup: the second soundscape\'s emitters', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireSoundscape:${OPT}` }, expected: 'success' },
  { scenario: 'Setup: the hum\'s emitters taken away', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireSoundscapeLayer:Hum_${ts}` }, expected: 'success' },
  { scenario: 'READ: the audit finds the hum missing', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...SCAPE }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'a rule missed' },
    { path: 'structuredContent.result.audit.layers.1.covered', equals: 0, label: 'nobody hears the hum' },
  ] },
  { scenario: 'ERROR: no layers', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...REGION }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'ERROR: two layers whose names differ only in case (one tag)', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...REGION, layers: [WIND, { ...WIND, name: 'wind' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a sound that is not there', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...REGION, layers: [{ ...WIND, sound: `${FOLDER}/Nothing` }] }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: a band past what the program holds', toolName: 'manage_audio', arguments: { action: 'audit_soundscape', ...REGION, layers: [{ ...WIND, heard: { minDb: -12, maxDb: 200 } }] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a volume past 4 among those given', toolName: 'manage_audio', arguments: { action: 'compile_soundscape', ...REGION, layers: [{ ...WIND, volumes: [0.5, 5] }] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: anchors that match nothing', toolName: 'manage_audio', arguments: { action: 'compile_soundscape', ...REGION, layers: [{ ...HUM, anchors: `NoSuchActor_${ts}` }] }, expected: 'error|NO_ANCHORS' },
  { scenario: 'Cleanup: the emitters', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireSoundscape:${PREFIX}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Audio Volumes', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireAcoustics:${ACOUSTICS}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

// The parameter audit imports this suite only to read its cases: it writes no files and removes none. A live run
// writes them inside the try, so a write that fails part way is cleaned up too.
const live = !Array.isArray(globalThis.__capturedToolSuites);
try {
  if (live) sounds();
  await runToolTests('soundscape', testCases, {});
} finally {
  if (live) fs.rmSync(SOURCE_DIR, { recursive: true, force: true });
}
