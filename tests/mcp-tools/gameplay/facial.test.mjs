#!/usr/bin/env node
/**
 * Facial animation integration tests on the engine's tutorial voice line: make_lipsync makes a mouth for it that
 * verify_facial_animation finds in sync; a copy slid 200 ms late is caught and clean_facial_animation moves it back;
 * a spiked, overdriven key is caught and cleaned; retarget_facial_animation moves the curves onto rig control names.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/FacialTest_${ts}`;
const VOICE = '/Engine/Tutorial/Audio/InterestingStuff';
const CUBE = '/Engine/EngineMeshes/SkeletalCube';
const SKELETON = '/Engine/EngineMeshes/SkeletalCube_Skeleton';
const LIPS = `${DIR}/A_Lips`;
const R = 'structuredContent.result';
const CTRL = ['CTRL_expressions_jawOpen', 'CTRL_expressions_mouthFunnel', 'CTRL_expressions_browRaiseIn'];

const testCases = [
  { scenario: 'CREATE: make_lipsync makes a mouth for the voice line', toolName: 'animation_physics', arguments: { action: 'make_lipsync', soundPath: VOICE, meshPath: CUBE, outputPath: LIPS }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'passes its own checks' },
    { path: `${R}.curves`, equals: 2, label: 'a jaw and a funnel' },
    { path: `${R}.lipSync.lagMs`, approximately: 0, tolerance: 40, label: 'on the voice' },
    { path: `${R}.lipSync.correlation`, gte: 0.7, label: 'following it' },
    { path: `${R}.notes`, length: 0, label: 'no notes: no buzzing' },
    { path: `${R}.saved`, equals: true, label: 'saved' }] },
  { scenario: 'CREATE: make_lipsync on a skeleton at 60 fps, a lead and one control curve', toolName: 'animation_physics', arguments: { action: 'make_lipsync', soundPath: VOICE, skeletonPath: SKELETON, outputPath: `${DIR}/A_Lead`, frameRate: 60, jawCurve: 'CTRL_expressions_jawOpen', funnelCurve: '', gain: 1.5, gate: 0.1, attackMs: 20, releaseMs: 120, leadMs: 100, maxLagMs: 150 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.curves`, equals: 1, label: 'the jaw only' },
    { path: `${R}.frameRate`, equals: 60, label: '60 fps' },
    { path: `${R}.lipSync.lagMs`, approximately: -100, tolerance: 20, label: '100 ms ahead of the voice' },
    { path: `${R}.verdict`, equals: 'ok', label: 'within the 150 ms allowed' }] },
  { scenario: 'VERIFY: the lip-sync against its voice', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: LIPS, soundPath: VOICE }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.rows`, includesObject: { curve: 'jawOpen', spikes: 0 }, label: 'the jaw row' }] },
  { scenario: 'VERIFY: a rig with no morph targets drives none of the curves', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: LIPS, meshPath: CUBE }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'unmapped_curves', count: 2 }, label: 'both unmapped' }] },
  { scenario: 'VERIFY: a rig that answers to jawOpen only', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: LIPS, targetCurves: ['jawOpen'] }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'unmapped_curves', count: 1 }, label: 'the funnel unmapped' }] },
  { scenario: 'CREATE: a copy slid 200 ms late', toolName: 'animation_physics', arguments: { action: 'clean_facial_animation', animationPath: LIPS, outputPath: `${DIR}/A_Late`, shiftMs: 200, smooth: false }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.fixed.shiftedMs`, equals: 200, label: 'moved later (positive, as shiftMs)' },
    { path: `${R}.animationPath`, equals: `${DIR}/A_Late.A_Late`, label: 'at the asked path' }] },
  { scenario: 'VERIFY: the late copy is out of sync', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: `${DIR}/A_Late`, soundPath: VOICE }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'lipsync_offset' }, label: 'lipsync_offset' },
    { path: `${R}.lipSync.lagMs`, approximately: 200, tolerance: 40, label: 'about 200 ms late' },
    { path: `${R}.rows.0.curve`, equals: 'jawOpen', label: 'curve names kept through the copy' }] },
  { scenario: 'VERIFY: clean_facial_animation moves the late copy back onto its voice', toolName: 'animation_physics', arguments: { action: 'clean_facial_animation', animationPath: `${DIR}/A_Late`, soundPath: VOICE }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.before.problems`, includesObject: { check: 'lipsync_offset' }, label: 'out of sync before' },
    { path: `${R}.fixed.shiftedMs`, approximately: -200, tolerance: 40, label: 'moved about 200 ms earlier' },
    { path: `${R}.verdict`, equals: 'ok', label: 'in sync after' },
    { path: `${R}.animationPath`, includes: 'A_Late_Clean', label: 'beside the source' }] },
  { scenario: 'VERIFY: without alignment the clean leaves it late', toolName: 'animation_physics', arguments: { action: 'clean_facial_animation', animationPath: `${DIR}/A_Late`, soundPath: VOICE, alignToSound: false, despike: false, fillDropouts: false, clamp: false, minCutoffHz: 6, beta: 1 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'lipsync_offset' }, label: 'still late' },
    { path: `${R}.animationPath`, includes: 'A_Late_Clean1', label: 'a second unique copy' }] },
  { scenario: 'Setup: an untouched copy to fault', toolName: 'animation_physics', arguments: { action: 'clean_facial_animation', animationPath: LIPS, outputPath: `${DIR}/A_Faulty`, despike: false, fillDropouts: false, clamp: false, smooth: false }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: a spiked, overdriven key on the jaw', toolName: 'animation_physics', arguments: { action: 'set_curve_key', assetPath: `${DIR}/A_Faulty`, curveName: 'jawOpen', frame: 40, value: -0.8 }, expected: 'success' },
  { scenario: 'VERIFY: the faulty take shows the spike and the range', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: `${DIR}/A_Faulty`, spikeJump: 0.3, dropoutFrames: 3, minWeight: 0, maxWeight: 1, mouthCurves: ['jawOpen'] }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'spikes', count: 1 }, label: 'one spike' },
    { path: `${R}.problems`, includesObject: { check: 'out_of_range', count: 1 }, label: 'the jaw out of range' }] },
  { scenario: 'VERIFY: clean_facial_animation takes the spike out', toolName: 'animation_physics', arguments: { action: 'clean_facial_animation', animationPath: `${DIR}/A_Faulty` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.before.problems`, includesObject: { check: 'spikes' }, label: 'spiked before' },
    { path: `${R}.fixed.spikes`, equals: 1, label: 'one spike taken out' },
    { path: `${R}.verdict`, equals: 'ok', label: 'clean after' }] },
  { scenario: 'CREATE: retarget onto rig control names', toolName: 'animation_physics', arguments: { action: 'retarget_facial_animation', animationPath: LIPS, targetCurves: CTRL }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.mapped`, includesObject: { from: 'jawOpen', to: 'CTRL_expressions_jawOpen' }, label: 'the jaw by name' },
    { path: `${R}.undrivenTargets`, includes: 'CTRL_expressions_browRaiseIn', label: 'the brow undriven' },
    { path: `${R}.verdict`, equals: 'ok', label: 'every curve on a target' },
    { path: `${R}.animationPath`, includes: 'A_Lips_Retarget', label: 'beside the source' }] },
  { scenario: 'CREATE: retarget with an asked pair and scale onto a skeleton', toolName: 'animation_physics', arguments: { action: 'retarget_facial_animation', animationPath: LIPS, skeletonPath: SKELETON, targetCurves: CTRL, mapping: [{ from: 'mouthFunnel', to: 'CTRL_expressions_browRaiseIn', scale: 0.5 }], outputPath: `${DIR}/A_Mapped` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.mapped`, includesObject: { from: 'mouthFunnel', to: 'CTRL_expressions_browRaiseIn', scale: 0.5 }, label: 'the asked pair' },
    { path: `${R}.undrivenTargets`, includes: 'CTRL_expressions_mouthFunnel', label: 'its name match left undriven' }] },
  { scenario: 'CREATE: retarget onto a mesh with no morph targets keeps the names', toolName: 'animation_physics', arguments: { action: 'retarget_facial_animation', animationPath: LIPS, meshPath: CUBE, outputPath: `${DIR}/A_Cube` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.mapped`, includesObject: { from: 'jawOpen', to: 'jawOpen' }, label: 'names kept' }] },
  { scenario: 'ERROR: retarget where nothing maps', toolName: 'animation_physics', arguments: { action: 'retarget_facial_animation', animationPath: LIPS, targetCurves: ['Unrelated'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: verify on no sequence', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: `${DIR}/Nope` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: verify against no sound', toolName: 'animation_physics', arguments: { action: 'verify_facial_animation', animationPath: LIPS, soundPath: `${DIR}/NoSound` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_lipsync from no sound', toolName: 'animation_physics', arguments: { action: 'make_lipsync', soundPath: `${DIR}/NoSound`, meshPath: CUBE, outputPath: `${DIR}/A_None` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_lipsync with no skeleton', toolName: 'animation_physics', arguments: { action: 'make_lipsync', soundPath: VOICE, outputPath: `${DIR}/A_None` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: make_lipsync into engine content', toolName: 'animation_physics', arguments: { action: 'make_lipsync', soundPath: VOICE, meshPath: CUBE }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the takes', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('facial', testCases);
