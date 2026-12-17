#!/usr/bin/env node
// manage_audio compile_sweeteners, audit_sweeteners and play_sweeteners: four one-shots (chirps and a click of
// different pitch and length), written here as 48 kHz stereo WAV files and imported, played as random sweeteners at
// 40 a minute on a quarter-second tick, picked by weight with a no-repeat order, from three emitters with their own
// seeds. The compile's proof passes (every event heard as replayed, the statistics hold), the audit passes for the
// graph's own spec and fails for another rate and other weights, and the emitters start on a Quartz clock's beat.
// (tests/mcp-tools/core/sweeteners.test.mjs)

import fs from 'node:fs';
import path from 'node:path';
import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const projectPath = process.env.UE_PROJECT_PATH ?? '/data/Game/MCPtest/MCPtest.uproject';
const projectDir = projectPath.toLowerCase().endsWith('.uproject') ? path.dirname(projectPath) : projectPath;
const SOURCE_DIR = path.join(projectDir, 'Saved', 'MCPTest', `Sweeteners_${ts}`);
const FOLDER = `/Game/MCPTest_Sweeteners_${ts}`;
const SOUND = `${FOLDER}/MS_Sweeteners`;
const PREFIX = `Sweet_${ts}`;
const CLOCK = `MCP_SweetClock_${ts}`;
const RATE = 48000;

function writeWav(file, left, right) {
  const n = left.length, data = Buffer.alloc(44 + n * 4);
  data.write('RIFF', 0); data.writeUInt32LE(36 + n * 4, 4); data.write('WAVE', 8); data.write('fmt ', 12);
  data.writeUInt32LE(16, 16); data.writeUInt16LE(1, 20); data.writeUInt16LE(2, 22); data.writeUInt32LE(RATE, 24);
  data.writeUInt32LE(RATE * 4, 28); data.writeUInt16LE(4, 32); data.writeUInt16LE(16, 34); data.write('data', 36); data.writeUInt32LE(n * 4, 40);
  const clip = (v) => Math.max(-32767, Math.min(32767, Math.round(v * 32767)));
  for (let i = 0; i < n; i++) { data.writeInt16LE(clip(left[i]), 44 + i * 4); data.writeInt16LE(clip(right[i]), 46 + i * 4); }
  fs.writeFileSync(file, data);
}

// A chirp from f0 to f1 Hz over its length, with a short attack and an exponential decay; the right channel a little
// quieter, so each one-shot is stereo.
function chirp(name, seconds, f0, f1, decay) {
  const n = Math.round(seconds * RATE), left = new Float64Array(n), right = new Float64Array(n);
  let phase = 0;
  for (let i = 0; i < n; i++) {
    const t = i / RATE, f = f0 + (f1 - f0) * t / seconds;
    phase += 2 * Math.PI * f / RATE;
    const v = 0.5 * Math.min(1, t / 0.003) * Math.exp(-t * decay) * Math.sin(phase);
    left[i] = v; right[i] = 0.8 * v;
  }
  writeWav(path.join(SOURCE_DIR, `${name}.wav`), left, right);
}
function sounds() {
  fs.mkdirSync(SOURCE_DIR, { recursive: true });
  chirp('Chirp_Up', 0.18, 2200, 4200, 12);
  chirp('Chirp_Down', 0.25, 3800, 1800, 10);
  chirp('Warble', 0.4, 900, 1400, 6);
  chirp('Click', 0.06, 6000, 6000, 60);
}

const rel = (name) => path.relative(projectDir, path.join(SOURCE_DIR, name));
const SOUNDS = ['Chirp_Up', 'Chirp_Down', 'Warble', 'Click'].map((n) => `${FOLDER}/${n}`);
const SPEC = { sounds: SOUNDS, weights: [1, 2, 1, 1], noRepeats: 1, ratePerMinute: 40, tickSeconds: 0.25, assetPath: SOUND, prefix: PREFIX };
// The same tick as the music's: eighth notes at 120 BPM are the quarter second.
const { tickSeconds: _tick, ...ON_BEAT } = SPEC;
const LOCATIONS = [{ x: 0, y: 0, z: 300 }, { x: 800, y: 0, z: 300 }, { x: 0, y: 800, z: 300 }];

const testCases = [
  ...['Chirp_Up', 'Chirp_Down', 'Warble', 'Click'].map((n) => ({ scenario: `Setup: import ${n}`, toolName: 'manage_asset', arguments: { action: 'import', sourcePath: rel(`${n}.wav`), destinationPath: FOLDER }, expected: 'success' })),
  { scenario: 'WRITE: the sweeteners as a MetaSound on three emitters, proven', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...SPEC, locations: LOCATIONS, seed: 7, radius: 350, falloff: 2500, volume: 0.5, statsHours: 0.5 }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'sweetAsset', fromField: 'result.assetPath' }, assertions: [
    { path: 'structuredContent.result.assetPath', equals: SOUND, label: 'the package path answered' },
    { path: 'structuredContent.result.emitters.2.actor', equals: `${PREFIX}_03`, label: 'three emitters placed' },
    { path: 'structuredContent.result.proof.graph.0.pass', equals: true, label: 'a looping stereo source' },
    { path: 'structuredContent.result.proof.heard.2.identified', gte: 1, label: 'rendered at each emitter\'s seed' },
    { path: 'structuredContent.result.proof.heard.0.events', gte: 5, label: 'events heard in 30 s' },
    { path: 'structuredContent.result.proof.heard.0.worstOffsetFrames', equals: 0, label: 'every event on its tick, to the frame' },
    { path: 'structuredContent.result.proof.heard.0.residualShare', lte: 0.01, label: 'the replay explains the output' },
    { path: 'structuredContent.result.proof.statistics.0.pass', equals: true, label: 'half an hour of each seed keeps the rate' },
    { path: 'structuredContent.result.proof.statistics.0.detail', includes: 'over 7200 ticks (0.500 hours)', label: 'the horizon read is the one asked' },
    { path: 'structuredContent.result.proof.statistics.1.pass', equals: true, label: 'the gaps are geometric' },
    { path: 'structuredContent.result.proof.statistics.2.pass', equals: true, label: 'the picks follow the weights' },
    { path: 'structuredContent.result.proof.statistics.3.pass', equals: true, label: 'no one-shot twice in a row' },
    { path: 'structuredContent.result.proof.statistics.4.pass', equals: true, label: 'the emitters are independent' },
    { path: 'structuredContent.result.proof.pass', equals: true, label: 'proof pass' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'verdict pass' },
    { path: 'structuredContent.result.proof.inconclusive', equals: 0, label: 'every rule measured' },
  ] },
  { scenario: 'READ: each emitter attenuates from the asked inner radius over the asked falloff', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: `${PREFIX}_02`, componentName: 'AudioComponent0', propertyPath: 'AttenuationOverrides.FalloffDistance' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: 2500, label: 'falloff 2500 cm' },
  ] },
  { scenario: 'READ: and the inner radius as the sphere\'s extent', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: `${PREFIX}_02`, componentName: 'AudioComponent0', propertyPath: 'AttenuationOverrides.AttenuationShapeExtents' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value.0', equals: 350, label: 'radius 350 cm (the extent vector\'s X)' },
  ] },
  { scenario: 'READ: each emitter at the asked volume', toolName: 'control_actor', arguments: { action: 'get_component_property', actorName: `${PREFIX}_01`, componentName: 'AudioComponent0', propertyPath: 'VolumeMultiplier' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.data.value', equals: 0.5, label: 'volume 0.5' },
  ] },
  { scenario: 'READ: the audit passes for the graph\'s own spec, at the path the compile answered', toolName: 'manage_audio', arguments: { action: 'audit_sweeteners', assetPath: '${captured:sweetAsset}', prefix: PREFIX }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.audit.pass', equals: true, label: 'every rule holds' },
  ] },
  { scenario: 'READ: the audit takes the object path too, and the tick as the music\'s beat', toolName: 'manage_audio', arguments: { action: 'audit_sweeteners', assetPath: `${SOUND}.MS_Sweeteners`, prefix: PREFIX, bpm: 120, subdivision: 2, auditSeconds: 5 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.assetPath', equals: SOUND, label: 'the same asset' },
    { path: 'structuredContent.result.audit.graph.2.pass', equals: true, label: 'eighth notes at 120 BPM are the graph\'s quarter-second tick' },
  ] },
  { scenario: 'READ: the audit passes with the spec spelled out', toolName: 'manage_audio', arguments: { action: 'audit_sweeteners', ...SPEC, auditSeconds: 20, statsHours: 2 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.audit.pass', equals: true, label: 'the same spec' },
  ] },
  { scenario: 'READ: the audit fails for another rate', toolName: 'manage_audio', arguments: { action: 'audit_sweeteners', ...SPEC, ratePerMinute: 20, auditSeconds: 5 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.audit.pass', equals: false, label: 'its coin is for 40 a minute' },
    { path: 'structuredContent.result.audit.graph.3.pass', equals: false, label: 'the coin rule names it' },
  ] },
  { scenario: 'READ: the audit fails for other weights', toolName: 'manage_audio', arguments: { action: 'audit_sweeteners', ...SPEC, weights: [1, 1, 1, 1], auditSeconds: 5 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.audit.pass', equals: false, label: 'its picker holds other weights' },
    { path: 'structuredContent.result.audit.graph.4.pass', equals: false, label: 'the picker rule names it' },
  ] },
  { scenario: 'WRITE: play them on a Quartz clock\'s beat', toolName: 'manage_audio', arguments: { action: 'play_sweeteners', assetPath: '${captured:sweetAsset}', prefix: PREFIX, clockName: CLOCK, bpm: 120, subdivision: 2 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.emitters', equals: 3, label: 'three emitters started' },
    { path: 'structuredContent.result.bpm', equals: 120, label: 'the clock at 120 BPM' },
    { path: 'structuredContent.result.quartzDriftMsPerHour', lte: 1, label: 'eighth notes keep with the graph\'s tick' },
  ] },
  { scenario: 'WRITE: a running clock keeps its tempo, so a bpm outside 30 to 300 is not used, not refused', toolName: 'manage_audio', arguments: { action: 'play_sweeteners', assetPath: SOUND, prefix: PREFIX, clockName: CLOCK, bpm: 20, subdivision: 2 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.sharedClock', equals: true, label: 'the clock the first play started' },
    { path: 'structuredContent.result.bpm', equals: 120, label: 'at its own 120 BPM' },
    { path: 'structuredContent.result.message', includes: 'bpm was not used', label: 'the reply says bpm was not used' },
  ] },
  { scenario: 'ERROR: a new clock\'s tempo outside 30 to 300', toolName: 'manage_audio', arguments: { action: 'play_sweeteners', assetPath: SOUND, prefix: PREFIX, clockName: `${CLOCK}_Slow`, bpm: 20 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no sounds', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', locations: LOCATIONS }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'ERROR: a rate the tick cannot carry', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...SPEC, ratePerMinute: 600, locations: LOCATIONS }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: nowhere to place them', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...SPEC, soundscape: { prefix: `None_${ts}`, layer: 'Wind' } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a no-repeat order past int32', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...SPEC, noRepeats: 2147483648, locations: LOCATIONS }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: weights past a float', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...SPEC, weights: [1e40, 1e40, 1, 1], locations: LOCATIONS }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: a horizon past the ticks the statistics read', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...SPEC, tickSeconds: 0.02, ratePerMinute: 6, statsHours: 24, locations: LOCATIONS }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no such MetaSound to audit', toolName: 'manage_audio', arguments: { action: 'audit_sweeteners', assetPath: `${FOLDER}/MS_Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'WRITE: a recompile on two spots, on the music\'s beat, replaces the three emitters, proven before it writes', toolName: 'manage_audio', arguments: { action: 'compile_sweeteners', ...ON_BEAT, bpm: 120, subdivision: 2, locations: LOCATIONS.slice(0, 2), seed: 7, auditSeconds: 10 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.tickSeconds', equals: 0.25, label: 'eighth notes at 120 BPM, the quarter second' },
    { path: 'structuredContent.result.emitters', length: 2, label: 'two emitters placed' },
    { path: 'structuredContent.result.removed', equals: 3, label: 'the three before them removed' },
    { path: 'structuredContent.result.notRemoved', length: 0, label: 'and none of them kept' },
    { path: 'structuredContent.result.proof.emitters.0.detail', includes: '2 Ambient Sounds', label: 'and only the two new ones play the graph' },
    { path: 'structuredContent.result.proof.emitters.1.pass', equals: true, label: 'the placed seeds are the ones the proof rendered' },
    { path: 'structuredContent.result.proof.pass', equals: true, label: 'proof pass' },
  ] },
  { scenario: 'ERROR: the third emitter went with the recompile', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${PREFIX}_03` }, expected: 'error|ACTOR_NOT_FOUND' },
  ...[1, 2].map((i) => ({ scenario: `DELETE: emitter ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `${PREFIX}_0${i}` }, expected: 'success' })),
  { scenario: 'Cleanup: the one-shots and the MetaSound', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

// The parameter audit imports this suite only to read its cases: it writes no files and removes none. A live run
// writes them inside the try, so a write that fails part way is cleaned up too.
const live = !Array.isArray(globalThis.__capturedToolSuites);
try {
  if (live) sounds();
  await runToolTests('sweeteners', testCases, {});
} finally {
  if (live) fs.rmSync(SOURCE_DIR, { recursive: true, force: true });
}
