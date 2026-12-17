#!/usr/bin/env node
// manage_audio analyze_music, compile_adaptive_music, audit_adaptive_music, play_adaptive_music and set_music_state:
// three stems of an eight-bar piece at 112 BPM (pad chords, drums, bass), written here as 48 kHz stereo WAV files and
// imported. The beat tracker finds the tempo and the downbeat at the start, each stem loops whole; the score compiles
// to a MetaSound whose model check and render pass, the audit passes for the same score and fails for other states and
// for another quantum, a louder score compiles with its headroom only advised, and it plays on a Quartz clock at its
// tempo, from the state asked or its initial one, in one undo step.
// (tests/mcp-tools/core/adaptive-music.test.mjs)

import fs from 'node:fs';
import path from 'node:path';
import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const projectPath = process.env.UE_PROJECT_PATH ?? '/data/Game/MCPtest/MCPtest.uproject';
const projectDir = projectPath.toLowerCase().endsWith('.uproject') ? path.dirname(projectPath) : projectPath;
const SOURCE_DIR = path.join(projectDir, 'Saved', 'MCPTest', `Music_${ts}`);
const FOLDER = `/Game/MCPTest_Music_${ts}`;
const SOUND = `${FOLDER}/MS_Score`;
const ACTOR = `MCP_Music_${ts}`;
const CLOCK = `MCP_MusicClock_${ts}`;

// The piece: 112 BPM, 4/4, eight bars, a four-bar progression twice.
const RATE = 48000, BPM = 112, BARS = 8;
const BEAT = 60 / BPM, FRAMES = Math.round(BARS * 4 * BEAT * RATE);
const ROOTS = [55, 43.65, 49, 41.2];
const CHORDS = [[220, 277.2, 329.6], [174.6, 220, 261.6], [196, 246.9, 293.7], [164.8, 207.7, 246.9]];
let seed = 12345;
const noise = () => { seed = (seed * 1103515245 + 12345) >>> 0; return seed / 2147483648 - 1; };

function writeWav(file, left, right) {
  const n = left.length, data = Buffer.alloc(44 + n * 4);
  data.write('RIFF', 0); data.writeUInt32LE(36 + n * 4, 4); data.write('WAVE', 8); data.write('fmt ', 12);
  data.writeUInt32LE(16, 16); data.writeUInt16LE(1, 20); data.writeUInt16LE(2, 22); data.writeUInt32LE(RATE, 24);
  data.writeUInt32LE(RATE * 4, 28); data.writeUInt16LE(4, 32); data.writeUInt16LE(16, 34); data.write('data', 36); data.writeUInt32LE(n * 4, 40);
  const clip = (v) => Math.max(-32767, Math.min(32767, Math.round(v * 32767)));
  for (let i = 0; i < n; i++) { data.writeInt16LE(clip(left[i]), 44 + i * 4); data.writeInt16LE(clip(right[i]), 46 + i * 4); }
  fs.writeFileSync(file, data);
}

function stems() {
  const pad = [new Float64Array(FRAMES), new Float64Array(FRAMES)];
  const drums = [new Float64Array(FRAMES), new Float64Array(FRAMES)];
  const bass = [new Float64Array(FRAMES), new Float64Array(FRAMES)];
  for (let n = 0; n < FRAMES; n++) {
    const t = n / RATE, bar = Math.floor(t / (4 * BEAT)), inBar = t - bar * 4 * BEAT;
    const swell = Math.min(1, inBar / 0.02) * (0.7 + 0.3 * Math.exp(-inBar * 2));
    const c = CHORDS[bar % 4];
    pad[0][n] = 0.06 * swell * (Math.sin(2 * Math.PI * c[0] * t) + Math.sin(2 * Math.PI * c[1] * t) + 0.8 * Math.sin(2 * Math.PI * c[2] * t));
    pad[1][n] = 0.06 * swell * (0.8 * Math.sin(2 * Math.PI * c[0] * t) + Math.sin(2 * Math.PI * c[1] * t) + Math.sin(2 * Math.PI * c[2] * t));
  }
  for (let k = 0; k < BARS * 4; k++) {
    const beat = k % 4, bar = Math.floor(k / 4), s0 = Math.round(k * BEAT * RATE);
    for (let m = 0; m < 0.3 * RATE && s0 + m < FRAMES; m++) {
      const t = m / RATE;
      if (beat === 0 || beat === 2) {
        const v = 0.5 * Math.exp(-t * 12) * Math.sin(2 * Math.PI * (50 * t + 70 * (1 - Math.exp(-t * 30)) / 30));
        drums[0][s0 + m] += v; drums[1][s0 + m] += v;
      } else if (t < 0.25) {
        const v = 0.25 * Math.exp(-t * 25) * (0.7 * noise() + 0.3 * Math.sin(2 * Math.PI * 190 * t));
        drums[0][s0 + m] += v; drums[1][s0 + m] += 0.9 * v;
      }
      const b = 0.25 * Math.exp(-t * 5) * Math.min(1, t / 0.005) * Math.sin(2 * Math.PI * ROOTS[bar % 4] * t);
      bass[0][s0 + m] += b; bass[1][s0 + m] += b;
    }
    for (let h = 0; h < 2; h++) {
      const sh = Math.round((k * BEAT + h * BEAT / 2) * RATE);
      let prev = 0;
      for (let m = 0; m < 0.05 * RATE && sh + m < FRAMES; m++) {
        const w = noise(), v = 0.06 * Math.exp(-m / RATE * 80) * (w - prev); prev = w;
        drums[0][sh + m] += 0.8 * v; drums[1][sh + m] += v;
      }
    }
  }
  fs.mkdirSync(SOURCE_DIR, { recursive: true });
  for (const s of [pad, drums, bass]) for (const ch of s) for (let i = 0; i < ch.length; i++) ch[i] *= 0.7;
  writeWav(path.join(SOURCE_DIR, 'Pad.wav'), ...pad);
  writeWav(path.join(SOURCE_DIR, 'Drums.wav'), ...drums);
  writeWav(path.join(SOURCE_DIR, 'Bass.wav'), ...bass);
}

const rel = (name) => path.relative(projectDir, path.join(SOURCE_DIR, name));
const STEMS = [`${FOLDER}/Pad`, `${FOLDER}/Drums`, `${FOLDER}/Bass`];
const STATES = [{ name: 'Explore', gains: [1, 0, 0.6] }, { name: 'Tension', gains: [1, 0.5, 1] }, { name: 'Combat', gains: [0.7, 1, 1] }];
const SCORE = { stems: STEMS, states: STATES, assetPath: SOUND };

const testCases = [
  { scenario: 'Setup: import the pad', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: rel('Pad.wav'), destinationPath: FOLDER }, expected: 'success' },
  { scenario: 'Setup: import the drums', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: rel('Drums.wav'), destinationPath: FOLDER }, expected: 'success' },
  { scenario: 'Setup: import the bass', toolName: 'manage_asset', arguments: { action: 'import', sourcePath: rel('Bass.wav'), destinationPath: FOLDER }, expected: 'success' },
  { scenario: 'READ: the tempo, the downbeat and the loops', toolName: 'manage_audio', arguments: { action: 'analyze_music', stems: STEMS }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tempo.bpm', gte: 111.99, label: 'the piece is at 112 BPM' },
    { path: 'structuredContent.result.tempo.bpm', lte: 112.01, label: 'to a hundredth' },
    { path: 'structuredContent.result.tempo.firstDownbeatS', lte: 0.002, label: 'its first downbeat opens it' },
    { path: 'structuredContent.result.stems.0.loopBars', equals: 8, label: 'eight bars' },
    { path: 'structuredContent.result.stems.0.wholeFile', equals: true, label: 'each stem is whole bars and loops whole' },
  ] },
  { scenario: 'READ: the tempo given and the bar spelled out', toolName: 'manage_audio', arguments: { action: 'analyze_music', stems: STEMS, bpm: BPM, beatsPerBar: 4 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tempo.bpm', gte: 111.99, label: 'the bar the loops keep at the given tempo' },
    { path: 'structuredContent.result.tempo.bpm', lte: 112.01, label: 'to a hundredth' },
  ] },
  { scenario: 'WRITE: the score as a MetaSound, model checked and played', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', ...SCORE }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.proof.modelCheck.verdict', equals: 'pass', label: 'every state reachable, every request lands at the next bar, the loops keep the clock' },
    { path: 'structuredContent.result.proof.render.verdict', equals: 'pass', label: 'played: each change on its bar, gains as modelled, the stems explain the output' },
    { path: 'structuredContent.result.proof.render.worstLandingMs', lte: 11, label: 'within one block of the bar' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'proof pass' },
  ] },
  { scenario: 'READ: the audit passes for the same score', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'every rule holds' },
  ] },
  { scenario: 'READ: the audit passes with its defaults spelled out', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE, initialState: 'Explore', crossfadeBeats: 1, beatsPerBar: 4, quantum: 'bar' }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'the same score' },
  ] },
  { scenario: 'READ: the audit by the object path compile returns, starting state by index', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE, assetPath: `${SOUND}.MS_Score`, initialState: 0 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'the same score, Explore by its index' },
  ] },
  { scenario: 'READ: the audit fails for two-bar phrases', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE, quantum: 'phrase', phraseBars: 2 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'its clock ticks on every bar' },
  ] },
  { scenario: 'READ: the audit fails for other states', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE, states: [STATES[0], STATES[1], { name: 'Combat', gains: [0, 1, 1] }] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.audit.modelCheck.verdict', equals: 'fail', label: 'Combat is not the mix it plays' },
  ] },
  { scenario: 'READ: the audit fails for beat quanta', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE, quantum: 'beat' }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'its clock ticks on bars' },
  ] },
  { scenario: 'WRITE: a score four times as loud compiles, its headroom only advised', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', stems: STEMS, states: [STATES[0], { name: 'Loud', gains: [4, 4, 4] }], assetPath: `${FOLDER}/MS_Loud` }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'no rule that proves the score is missed' },
    { path: 'structuredContent.result.proof.advisoriesMissed', gte: 1, label: 'every stem\'s peak at once runs past -1 dBFS: advised, not refused' },
  ] },
  { scenario: 'ERROR: a starting state the score has not', toolName: 'manage_audio', arguments: { action: 'play_adaptive_music', assetPath: SOUND, actorName: ACTOR, clockName: CLOCK, state: 3 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'WRITE: play it on a Quartz clock', toolName: 'manage_audio', arguments: { action: 'play_adaptive_music', assetPath: SOUND, actorName: ACTOR, clockName: CLOCK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.bpm', gte: 111.99, label: 'the clock at the score\'s tempo' },
    { path: 'structuredContent.result.bpm', lte: 112.01, label: 'to a hundredth' },
    { path: 'structuredContent.result.quartzDriftMsPerHour', lte: 1, label: 'Quartz and the score keep together' },
    { path: 'structuredContent.result.state', equals: 0, label: 'it starts in Explore' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step takes back the actor made' },
  ] },
  { scenario: 'WRITE: play it again from Tension, by the object path compile returns', toolName: 'manage_audio', arguments: { action: 'play_adaptive_music', assetPath: `${SOUND}.MS_Score`, actorName: ACTOR, clockName: CLOCK, state: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.state', equals: 1, label: 'it starts in Tension' },
  ] },
  { scenario: 'WRITE: a replay with no state starts in the initial one', toolName: 'manage_audio', arguments: { action: 'play_adaptive_music', assetPath: SOUND, actorName: ACTOR, clockName: CLOCK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.state', equals: 0, label: 'Explore again, not the Tension the last start set' },
  ] },
  { scenario: 'ERROR: no stems', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', states: STATES }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'ERROR: a state with too few gains', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', stems: STEMS, states: [{ name: 'Short', gains: [1, 1] }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: one stem named twice', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', stems: [STEMS[0], STEMS[0]], states: [{ name: 'Both', gains: [1, 1] }], assetPath: `${FOLDER}/MS_Twice` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a crossfade as long as the quantum', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', ...SCORE, crossfadeBeats: 4 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: a MetaSound made by hand', toolName: 'manage_audio', arguments: { action: 'create_metasound', assetPath: `${FOLDER}/MS_Hand`, oneShot: false, save: true }, expected: 'success' },
  { scenario: 'ERROR: a compile refuses a MetaSound it did not make', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', ...SCORE, assetPath: `${FOLDER}/MS_Hand` }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'ERROR: a compile refuses the MetaSound it made for a score that starts with another stem', toolName: 'manage_audio', arguments: { action: 'compile_adaptive_music', stems: [STEMS[1], STEMS[0], STEMS[2]], states: STATES, assetPath: SOUND }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'ERROR: a phrase of two and a half bars', toolName: 'manage_audio', arguments: { action: 'analyze_music', stems: STEMS, quantum: 'phrase', phraseBars: 2.5 }, expected: 'error|INVALID_PARAMETER_TYPE' },
  { scenario: 'ERROR: no such MetaSound to audit', toolName: 'manage_audio', arguments: { action: 'audit_adaptive_music', ...SCORE, assetPath: `${FOLDER}/MS_Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: no music actor to change', toolName: 'manage_audio', arguments: { action: 'set_music_state', state: 1, actorName: `${ACTOR}_None` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a state past the score\'s three', toolName: 'manage_audio', arguments: { action: 'set_music_state', state: 3, actorName: ACTOR, clockName: CLOCK }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a state between two', toolName: 'manage_audio', arguments: { action: 'set_music_state', state: 1.5, actorName: ACTOR, clockName: CLOCK }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'WRITE: to combat', toolName: 'manage_audio', arguments: { action: 'set_music_state', state: 2, actorName: ACTOR, clockName: CLOCK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.state', equals: 2, label: 'combat requested' },
    { path: 'structuredContent.result.clockRunning', equals: true, label: 'the clock runs' },
    { path: 'structuredContent.result.clockBpm', gte: 111.99, label: 'at the score\'s tempo' },
    { path: 'structuredContent.result.clockBpm', lte: 112.01, label: 'to a hundredth' },
  ] },
  { scenario: 'DELETE: the playing actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success' },
  { scenario: 'Cleanup: the stems and the score', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

// The parameter audit imports this suite only to read its cases: it writes no files and removes none. A live run
// writes them inside the try, so a write that fails part way is cleaned up too.
const live = !Array.isArray(globalThis.__capturedToolSuites);
try {
  if (live) stems();
  await runToolTests('adaptive-music', testCases, {});
} finally {
  if (live) fs.rmSync(SOURCE_DIR, { recursive: true, force: true });
}
