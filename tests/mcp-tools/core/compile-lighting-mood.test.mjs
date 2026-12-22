#!/usr/bin/env node
// build_environment compile_lighting_mood and audit_lighting_mood: an empty level with a floor and a block is lit as
// golden hour in Paris (the rig made, the exposure and ratio solved from renders, proved), relit as noon and as a night
// by the hour alone (the rig reused), audited again, and knocked off its exposure by hand, which the audit fails.
// Golden hour's frame is kept as a look, judged again with FLIP (it holds), and a block put in the view is caught by
// it. A black sky dome round the view at noon fails the sky rule, and four stops of exposure set by hand clip the
// surfaces, which the audit places on the floor. Bad requests are refused. Needs an editor that renders.
// (tests/mcp-tools/core/compile-lighting-mood.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/LightingMood_${ts}`;
const R = 'structuredContent.result';
const VIEW = { viewLocation: [-900, 0, 350], viewRotation: [-15, 0, 0], fieldOfView: 70 };
const ruleClean = (prefix, rule) => ({ path: `${prefix}.rules.${rule}.failed`, equals: false, label: `${rule} holds` });

const testCases = [
  { scenario: 'Setup: an empty level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Mood_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: `MoodFloor_${ts}`, location: { x: 0, y: 0, z: 0 }, scale: [40, 40, 1] }, expected: 'success' },
  { scenario: 'Setup: a block', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `MoodBlock_${ts}`, location: { x: 0, y: 0, z: 100 }, scale: [2, 2, 2] }, expected: 'success' },
  { scenario: 'ERROR: no mood compiled yet', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', ...VIEW }, expected: 'error|MOOD_NOT_FOUND' },
  { scenario: 'COMPILE: golden hour in Paris', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'golden_hour', latitude: 48.86, longitude: 2.35, utcOffset: 2, date: '2026-09-01', northYaw: 0, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.made`, length: 6, label: 'the whole rig made' },
    { path: `${R}.sun.elevation`, gte: 5.9, lte: 6.1, label: 'the sun 6 degrees up' },
    { path: `${R}.sun.azimuth`, gte: 260, lte: 300, label: 'in the west' },
    { path: `${R}.hour`, gte: 19, lte: 20.5, label: 'in the evening' },
    { path: `${R}.forwardShading`, equals: 'sun', label: 'the sun ranks first for fog and translucency' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    ruleClean(`${R}.proof`, 'exposure'), ruleClean(`${R}.proof`, 'ratio'), ruleClean(`${R}.proof`, 'warmth'), ruleClean(`${R}.proof`, 'rig'),
  ] },
  { scenario: 'AUDIT: the golden hour holds', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.mood`, equals: 'golden_hour', label: 'the kept mood' },
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
    { path: `${R}.measured.stopsFromKey`, gte: -0.34, lte: 0.34, label: 'at the key' },
  ] },
  { scenario: 'COMPILE: golden hour again, its frame kept as a look', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'golden_hour', latitude: 48.86, longitude: 2.35, utcOffset: 2, date: '2026-09-01', keepLook: true, keepPlayTest: true, playTestHoldSeconds: 2, ...VIEW }, expected: 'success', timeoutMs: 600000, captureResult: { key: 'moodTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.look.name`, equals: 'Mood_golden_hour', label: 'kept as the mood\'s look' },
    { path: `${R}.playTest.kept`, equals: true, label: 'and as a Play test' },
    { path: `${R}.playTest.holdSeconds`, equals: 2, label: 'held 2 s, as playTestHoldSeconds asks' },
    { path: `${R}.playTest.expect.0`, equals: 'inPlay pose looksLike Mood_golden_hour', label: 'the running game draws the view as kept' },
    { path: `${R}.look.kept`, equals: true, label: 'kept' },
    { path: `${R}.look.residual`, lte: 0.02, label: 'two captures of the unchanged level agree' },
    { path: `${R}.proof.rules.looks.checked`, equals: false, label: 'the look being kept is not judged' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'AUDIT: the level still renders as its kept look', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.looks.judged`, equals: 1, label: 'the mood\'s look judged' },
    { path: `${R}.looks.looks.0.mean`, lte: 0.05, label: 'within the threshold' },
    ruleClean(R, 'looks'),
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'RUN: the running game draws the mood as kept', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:moodTest}'], holdSeconds: 1.5 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Setup: a block put in the view', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `MoodIntruder_${ts}`, location: { x: -300, y: 0, z: 250 }, scale: [1.5, 1.5, 1.5] }, expected: 'success' },
  // The block keeps the mean under the default threshold, but its area of perceptible difference covers far more of
  // the frame than the default region share allows: the look changed, placed on the block.
  { scenario: 'AUDIT: the kept look catches the block at the default thresholds', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.looks.looks.0.mean`, gte: 0.005, label: 'the frame differs' },
    { path: `${R}.looks.looks.0.actual`, includes: 'of the frame', label: 'by the area it covers' },
    { path: `${R}.rules.looks.failed`, equals: true, label: 'the look changed' },
    { path: `${R}.looks.changed`, equals: 1, label: 'one look changed' },
    { path: `${R}.rules.looks.detail`, includes: 'MoodIntruder', label: 'placed on the block' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'AUDIT: a region share of the whole frame leaves the mean alone to judge', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', lookThreshold: 0.2, lookRegionShare: 1, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.looks.changed`, equals: 0, label: 'no look changed' },
  ] },
  { scenario: 'AUDIT: looks false leaves the look unjudged', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', looks: false, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.rules.looks.checked`, equals: false, label: 'not judged' },
  ] },
  { scenario: 'Setup: the block taken out', toolName: 'control_actor', arguments: { action: 'delete', actorName: `MoodIntruder_${ts}` }, expected: 'success' },
  { scenario: 'COMPILE: golden hour kept again as a 256 px look of the scene\'s light before the tone mapper', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'golden_hour', latitude: 48.86, longitude: 2.35, utcOffset: 2, date: '2026-09-01', keepLook: `MoodHdr_${ts}`, lookSource: 'hdr', lookWidth: 256, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.look.name`, equals: `MoodHdr_${ts}`, label: 'kept under the name given' },
    { path: `${R}.look.kept`, equals: true, label: 'kept' },
    { path: `${R}.look.width`, equals: 256, label: '256 pixels wide' },
  ] },
  { scenario: 'ERROR: a look source that is neither ldr nor hdr', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'golden_hour', keepLook: true, lookSource: 'sdr', ...VIEW }, expected: 'error' },
  { scenario: 'ERROR: a look name with a space', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'golden_hour', keepLook: 'bad name', ...VIEW }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'COMPILE: noon, the rig reused, a harder ratio asked', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'noon', latitude: 48.86, longitude: 2.35, date: '2026-09-01', lightingRatio: 6, exposureKey: 0.2, haze: 0.01, ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.made`, length: 0, label: 'nothing new made' },
    { path: `${R}.sun.elevation`, gte: 48, lte: 50, label: 'the September noon sun' },
    { path: `${R}.proof.targets.lightingRatio`, equals: 6, label: 'the ratio kept' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.proof.rules.sky.checked`, equals: true, label: 'the sky in view is judged' },
    ruleClean(`${R}.proof`, 'sky'),
  ] },
  // A painted dome made for a dim rig: an unlit sky material with nothing on its emissive draws a black sky over the
  // Sky Atmosphere at noon. The audit fails the sky and names the dome.
  { scenario: 'Setup: an unlit material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_MoodDome', path: DIR, shadingModel: 'Unlit' }, expected: 'success' },
  { scenario: 'Setup: drawn as the sky', toolName: 'inspect', arguments: { action: 'set_property', objectPath: `${DIR}/M_MoodDome`, propertyName: 'bIsSky', value: true }, expected: 'success' },
  { scenario: 'Setup: compiled', toolName: 'manage_asset', arguments: { action: 'compile_material', assetPath: `${DIR}/M_MoodDome`, save: true }, expected: 'success' },
  { scenario: 'Setup: a dome round the view', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Sphere', actorName: `MoodDome_${ts}`, location: { x: 0, y: 0, z: 0 }, scale: [600, 600, 600] }, expected: 'success' },
  { scenario: 'Setup: drawn with the sky material', toolName: 'control_actor', arguments: { action: 'set_material', actorName: `MoodDome_${ts}`, materialPath: `${DIR}/M_MoodDome` }, expected: 'success' },
  { scenario: 'AUDIT: the noon sky drawn black by the dome fails', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', looks: false, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.rules.sky.failed`, equals: true, label: 'the sky reads as night' },
    { path: `${R}.rules.sky.detail`, includes: `MoodDome_${ts} (M_MoodDome)`, label: 'drawn by the dome' },
    { path: `${R}.measured.skyStopsFromKey`, lte: -2, label: 'more than two stops under the key' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'Setup: the dome taken out', toolName: 'control_actor', arguments: { action: 'delete', actorName: `MoodDome_${ts}` }, expected: 'success' },
  { scenario: 'RUN: at noon the kept golden hour no longer holds in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:moodTest}'], holdSeconds: 1.5 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.results.0.message`, includes: 'Mood_golden_hour', label: 'on the look' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:moodTest}' }, expected: 'success' },
  { scenario: 'COMPILE: an hour alone is a night', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', hour: 1, latitude: 48.86, longitude: 2.35, utcOffset: 2, date: '2026-09-01', ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.mood`, equals: 'night', label: 'night' },
    { path: `${R}.forwardShading`, equals: 'moon', label: 'at night the moon ranks first' },
    { path: `${R}.sun.elevation`, lte: -18, label: 'the sun well down' },
    { path: `${R}.moon.lit`, gte: 0, lte: 1, label: 'the moon\'s phase' },
    { path: `${R}.sun.lux`, equals: 0, label: 'no sunlight past astronomical twilight' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved, lit by the moon' },
  ] },
  { scenario: 'COMPILE: blue hour, exposure kept by hand', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'blue_hour', latitude: 48.86, longitude: 2.35, date: '2026-09-01', solveExposure: false, solveRatio: false, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.sun.elevation`, gte: -5.1, lte: -4.9, label: 'the sun 5 below' },
    { path: `${R}.renders`, equals: 0, label: 'nothing solved' },
  ] },
  { scenario: 'COMPILE: dawn', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'dawn', latitude: 48.86, longitude: 2.35, date: '2026-09-01', ...VIEW }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.hour`, gte: 5, lte: 8, label: 'in the morning' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'Setup: the exposure set by hand', toolName: 'build_environment', arguments: { action: 'configure_post_process', setting: 'set_exposure_compensation', actorName: 'MoodExposure', compensationValue: 4 }, expected: 'success' },
  { scenario: 'AUDIT: the hand-set exposure fails', toolName: 'build_environment', arguments: { action: 'audit_lighting_mood', mood: 'dawn', ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.rules.exposure.failed`, equals: true, label: 'off its key' },
    { path: `${R}.rules.clipping.detail`, includes: 'a colour channel at its top', label: 'clipping is told as a channel at its top' },
    { path: `${R}.rules.clipping.failed`, equals: true, label: 'four stops over, the surfaces clip' },
    { path: `${R}.rules.clipping.detail`, includes: `most on MoodFloor_${ts} (`, label: 'most of them on the floor, its material named' },
  ] },
  { scenario: 'ERROR: no golden hour at the pole in June', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'golden_hour', latitude: 89.9, date: '2026-06-21' }, expected: 'error|MOOD_UNREACHABLE' },
  { scenario: 'ERROR: an unknown mood', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'teatime' }, expected: 'error' },
  { scenario: 'ERROR: half a view', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'dawn', viewLocation: [0, 0, 100] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a day that is not', toolName: 'build_environment', arguments: { action: 'compile_lighting_mood', mood: 'dawn', date: '2026-02-30' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the kept look, so later audits of other levels do not meet it', toolName: 'inspect', arguments: { action: 'delete_look', name: 'Mood_golden_hour' }, expected: 'success' },
  { scenario: 'Cleanup: the HDR look', toolName: 'inspect', arguments: { action: 'delete_look', name: `MoodHdr_${ts}` }, expected: 'success' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success|not found' },
];

runToolTests('compile-lighting-mood', testCases);
