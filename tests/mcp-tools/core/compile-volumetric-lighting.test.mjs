#!/usr/bin/env node
// build_environment compile_volumetric_lighting and audit_volumetric_lighting: a level with a sun shining towards the
// view and six shadowed point lights crowded round a block is given fog (the fog and a volume made, the shadows over
// budget turned off, the shafts solved, proved), then haze with fainter shafts; MegaLights asked for on a renderer
// without hardware ray tracing fails its rule; a medium other than the one kept fails the audit. Bad requests are
// refused. Needs an editor that renders.
// (tests/mcp-tools/core/compile-volumetric-lighting.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Volumetric_${ts}`;
const R = 'structuredContent.result';
const VIEW = { viewLocation: [-900, 0, 300], viewRotation: [-8, 0, 0], fieldOfView: 75 };
const ruleClean = (prefix, rule) => ({ path: `${prefix}.rules.${rule}.failed`, equals: false, label: `${rule} holds` });
const lamp = (i) => ({ scenario: `Setup: lamp ${i}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PointLight', actorName: `VolLamp${i}_${ts}`, location: { x: 150 * Math.cos(i), y: 150 * Math.sin(i), z: 250 } }, expected: 'success' });

const testCases = [
  { scenario: 'Setup: an empty level', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Vol_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  // Shadow scalability Low (this editor's saved setting) sets r.VolumetricFog 0: no fog is drawn and the shafts cannot be measured.
  { scenario: 'Setup: volumetric fog drawn', toolName: 'system_control', arguments: { action: 'set_scalability', category: 'Shadow', level: 2 }, expected: 'success' },
  { scenario: 'Setup: a floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Plane', actorName: `VolFloor_${ts}`, location: { x: 0, y: 0, z: 0 }, scale: [40, 40, 1] }, expected: 'success' },
  { scenario: 'Setup: a block', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `VolBlock_${ts}`, location: { x: 300, y: 0, z: 150 }, scale: [1, 3, 3] }, expected: 'success' },
  { scenario: 'Setup: a sun shining towards the view', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DirectionalLight', actorName: `VolSun_${ts}`, location: { x: 0, y: 0, z: 800 }, rotation: { pitch: -15, yaw: 180, roll: 0 } }, expected: 'success' },
  lamp(0), lamp(1), lamp(2), lamp(3), lamp(4), lamp(5),
  { scenario: 'ERROR: nothing compiled yet', toolName: 'build_environment', arguments: { action: 'audit_volumetric_lighting', ...VIEW }, expected: 'error|NOT_COMPILED' },
  { scenario: 'COMPILE: fog, three shadows a point, no MegaLights', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', medium: 'fog', visibility: 250, shadowBudget: 3, megaLights: 'off', lumen: false, keepLook: true, keepPlayTest: true, playTestHoldSeconds: 2, ...VIEW }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'fogTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.look.name`, equals: 'Volumetric_fog', label: 'the frame kept as the air\'s look' },
    { path: `${R}.look.kept`, equals: true, label: 'kept' },
    { path: `${R}.proof.rules.looks.checked`, equals: false, label: 'the look being kept is not judged' },
    { path: `${R}.playTest.expect.0`, equals: 'inPlay pose looksLike Volumetric_fog', label: 'and kept as a Play test' },
    { path: `${R}.playTest.holdSeconds`, equals: 2, label: 'held 2 s, as playTestHoldSeconds asks' },
    { path: `${R}.made`, length: 2, label: 'the fog and the volume made' },
    { path: `${R}.visibility`, equals: 250, label: 'the visibility asked' },
    { path: `${R}.maxOverlapBefore`, equals: 6, label: 'six lamps over the block' },
    { path: `${R}.shadowsOff`, length: 3, label: 'three shadows off' },
    { path: `${R}.maxOverlap`, equals: 3, label: 'within the budget' },
    { path: `${R}.shaftShare`, gte: 0.2, lte: 0.3, label: 'the shafts at about a quarter' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    ruleClean(`${R}.proof`, 'medium'), ruleClean(`${R}.proof`, 'shafts'), ruleClean(`${R}.proof`, 'shadows'),
    { path: `${R}.proof.rules.lumen.checked`, equals: false, label: 'Lumen not asked' },
  ] },
  { scenario: 'AUDIT: the fog holds', toolName: 'build_environment', arguments: { action: 'audit_volumetric_lighting', keyLight: `VolSun_${ts}`, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.medium`, equals: 'fog', label: 'the kept medium' },
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
    { path: `${R}.lights.maxOverlap`, lte: 3, label: 'within budget' },
    { path: `${R}.looks.judged`, equals: 1, label: 'the fog\'s look judged' },
    ruleClean(R, 'looks'),
  ] },
  { scenario: 'RUN: the running game draws the fog as kept', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:fogTest}'], holdSeconds: 1.5 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'COMPILE: haze with faint shafts, the fog reused', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', medium: 'haze', shaftShare: 0.05, anisotropy: 0.6, halfHeight: 300, shadowBudget: 4, megaLights: 'auto', lumen: false, keyLight: `VolSun_${ts}`, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.made`, length: 0, label: 'nothing new made' },
    { path: `${R}.anisotropy`, equals: 0.6, label: 'the anisotropy asked' },
    { path: `${R}.shadowsOff`, length: 0, label: 'already within four' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'AUDIT: in haze the fog\'s kept look has changed', toolName: 'build_environment', arguments: { action: 'audit_volumetric_lighting', lookNames: ['Volumetric_fog'], ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.rules.looks.failed`, equals: true, label: 'the look changed' },
    { path: `${R}.looks.changed`, equals: 1, label: 'one look changed' },
  ] },
  { scenario: 'RUN: and the kept test fails in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:fogTest}'], holdSeconds: 1.5 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.results.0.message`, includes: 'Volumetric_fog', label: 'on the look' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:fogTest}' }, expected: 'success' },
  { scenario: 'COMPILE: MegaLights on, without hardware ray tracing', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', medium: 'haze', megaLights: 'on', solveShafts: false, ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.megaLights`, equals: true, label: 'turned on as asked' },
    { path: `${R}.proof.rules.megalights.failed`, equals: true, label: 'its rule fails here' },
  ] },
  { scenario: 'COMPILE: MegaLights off again, dust', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', medium: 'dust', albedo: [0.85, 0.7, 0.5], megaLights: 'off', ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.proof.rules.megalights.checked`, equals: false, label: 'MegaLights off' },
    ruleClean(`${R}.proof`, 'medium'), ruleClean(`${R}.proof`, 'shafts'), ruleClean(`${R}.proof`, 'shadows'),
    // This host project generates no mesh distance fields and has no hardware ray tracing: Lumen asked for is named as unmet.
    { path: `${R}.proof.rules.lumen.failed`, equals: true, label: 'Lumen has nothing to trace here' },
    { path: `${R}.notes.0`, includes: 'Generate Mesh Distance Fields', label: 'the fix named' },
  ] },
  { scenario: 'AUDIT: held to fog, the dust fails', toolName: 'build_environment', arguments: { action: 'audit_volumetric_lighting', medium: 'fog', ...VIEW }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.rules.medium.failed`, equals: true, label: 'not the fog asked' },
  ] },
  { scenario: 'ERROR: an unknown medium', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', medium: 'soup' }, expected: 'error' },
  { scenario: 'ERROR: anisotropy past 0.95', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', anisotropy: 0.99 }, expected: 'error' },
  { scenario: 'ERROR: a key that is not there', toolName: 'build_environment', arguments: { action: 'compile_volumetric_lighting', keyLight: 'NoSuchSun', ...VIEW }, expected: 'error|KEY_NOT_FOUND' },
  { scenario: 'Cleanup: the kept look, so later audits of other levels do not meet it', toolName: 'inspect', arguments: { action: 'delete_look', name: 'Volumetric_fog' }, expected: 'success' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: shadows back to Low', toolName: 'system_control', arguments: { action: 'set_scalability', category: 'Shadow', level: 0 }, expected: 'success' },
];

runToolTests('compile-volumetric-lighting', testCases);
