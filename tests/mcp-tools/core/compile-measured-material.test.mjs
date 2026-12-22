#!/usr/bin/env node
// build_environment compile_measured_material and audit_measured_material: a measurement in the MERL database's own
// format (a synthetic Lambertian one, written here, so the test needs no download) is fitted to a Substrate slab and the
// engine's sphere is held to it under lights the fit never saw: the diffuse comes back, the drawn frames match the model
// and the measurement, and the audit of the kept instance passes; trained under three lights with its proof frames
// written it is proved again, and audited on a finer frame at a tighter exposure; a fixed threshold of zero fails it. The
// first compile and audit name no instance: the measurement's file name, - as _, names it for both. Where the MERL
// database is on the editor's machine (MERL_DIR, default /home/user/ue-rootfs/work/merl), measured materials are compiled
// too and the engine is held to the model drawn per pixel. Bad requests are refused, a frames folder outside the project,
// out-of-range numbers, an angle given twice, a held-out frame whose sphere reads a training slice, a light where the
// measurement holds no sample and a name an asset of another kind holds among them. The instances, frames and fixture
// files the suite makes are removed after. Needs an editor that renders, with Substrate on.
// (tests/mcp-tools/core/compile-measured-material.test.mjs)

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const R = 'structuredContent.result';
// The editor reads the measurements here, and may run as another user than the test: the folder and its files are
// readable by every user and writable by the test's alone. Its proof frames go to a folder inside its project.
const dir = path.join(os.tmpdir(), `merl-${ts}`);
const FRAMES = `Saved/MCPTest/LookDevFrames_${ts}`;

// A MERL file: three int32 sizes (90, 90, 180), then every red, green and blue sample as float64, each stored over its
// channel's published scale (1, 1.15, 1.66 over 1500). Lambertian: f = albedo / pi everywhere.
const ALBEDO = [0.6, 0.4, 0.2];
const SCALE = [1 / 1500, 1.15 / 1500, 1.66 / 1500];
const samples = 90 * 90 * 180;
const lambert = path.join(dir, `lambert-${ts}.binary`);
// The same, measured only up to theta_d 40 degrees (the database marks a sample it lacks negative): no sample in a
// frame whose light and view are 80 degrees or more apart.
const narrow = path.join(dir, `narrow_${ts}.binary`);
const truncated = path.join(dir, `short_${ts}.binary`);
// The parameter audit imports this suite only to read its cases; it must not write the fixtures.
const live = !Array.isArray(globalThis.__capturedToolSuites);
if (live) {
  fs.mkdirSync(dir, { recursive: true, mode: 0o755 });
  fs.chmodSync(dir, 0o755);
  const buf = Buffer.alloc(12 + 3 * samples * 8);
  buf.writeInt32LE(90, 0); buf.writeInt32LE(90, 4); buf.writeInt32LE(180, 8);
  for (let c = 0; c < 3; c++) {
    const v = ALBEDO[c] / Math.PI / SCALE[c];
    for (let i = 0; i < samples; i++) buf.writeDoubleLE(v, 12 + (c * samples + i) * 8);
  }
  fs.writeFileSync(lambert, buf, { mode: 0o644 });
  // Sample (theta_h, theta_d, phi_d) at phi_d + 180 (theta_d + 90 theta_h): theta_d is (i / 180) % 90.
  for (let c = 0; c < 3; c++) {
    for (let i = 0; i < samples; i++) if (Math.floor(i / 180) % 90 >= 40) buf.writeDoubleLE(-1, 12 + (c * samples + i) * 8);
  }
  fs.writeFileSync(narrow, buf, { mode: 0o644 });
  fs.writeFileSync(truncated, Buffer.alloc(4096), { mode: 0o644 });
}
const NAME = `lambert_${ts}`; // the file's name, - as _
const LOOKDEV = '/Game/EngineWire/LookDev';
const INSTANCE = `${LOOKDEV}/MI_Measured_${NAME}`;
const TAKEN = `taken_${ts}`; // a name another kind of instance holds
const KEPT = [INSTANCE, `${LOOKDEV}/MI_Measured_${TAKEN}`];

const framesMatch = (prefix, flipModel) => [0, 1, 2, 3].flatMap((i) => [
  { path: `${prefix}.frames.${i}.flipModel`, lte: flipModel, label: `held-out light ${i}: engine drawn as the model` },
  { path: `${prefix}.frames.${i}.radianceRatio`, gte: 0.97, lte: 1.03, label: `held-out light ${i}: engine radiance within 3% of the model` },
]);

const testCases = [
  { scenario: 'LookDev model and fit unit tests', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.LookDev', maxTests: 20, timeoutSeconds: 300 }, expected: 'success', assertions: [
    { path: `${R}.tests`, minLength: 3, label: 'model, fit and request tests ran' },
  ] },
  { scenario: 'ERROR: no such measurement', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: path.join(dir, 'missing.binary') }, expected: 'error|MEASUREMENT_NOT_FOUND' },
  { scenario: 'ERROR: not a MERL file', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: truncated }, expected: 'error|INVALID_MEASUREMENT' },
  { scenario: 'ERROR: a held-out light the fit trains on', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, heldOutLightAngles: [25, 40] }, expected: 'error|INVALID_ARGUMENT' },
  // A proof frame at 15 degrees sees the sphere in perspective: its light and view lie 7.9 to 22.1 degrees apart, which
  // takes in the slice a training light of 9 degrees reads.
  { scenario: 'ERROR: a held-out light whose proof frame reads a training slice', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, trainLightAngles: [9, 45, 85], heldOutLightAngles: [15] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a held-out light given twice', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, heldOutLightAngles: [35, 35] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a held-out light where the measurement holds no sample', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: narrow, name: NAME, trainLightAngles: [5, 25, 45], heldOutLightAngles: [100] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: an exposure tolerance past 4', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, exposureTolerance: 10 }, expected: 'error' },
  { scenario: 'Setup: an instance of another material where a measured material would go', toolName: 'manage_asset', arguments: { action: 'create_material_instance', name: `MI_Measured_${TAKEN}`, parentMaterial: '/Engine/BasicShapes/BasicShapeMaterial', savePath: LOOKDEV }, expected: 'success' },
  { scenario: 'ERROR: the name another material\'s instance holds is not written over', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: TAKEN }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'ERROR: a bad name', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: 'a b' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: nothing compiled yet', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert, material: `${INSTANCE}_none` }, expected: 'error|MATERIAL_NOT_FOUND' },
  { scenario: 'ERROR: no iterations', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, maxIterations: 0 }, expected: 'error' },
  { scenario: 'ERROR: a proof frame below 64 px', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, frameSize: 32 }, expected: 'error' },
  { scenario: 'ERROR: a frames folder outside the project', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, framesDir: dir }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: 'COMPILE: the Lambertian measurement, named by its file', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.instance`, includes: `MI_Measured_${NAME}.`, label: 'instance kept under the file\'s name, - as _' },
    ...[0, 1, 2].map((c) => ({ path: `${R}.slab.diffuseAlbedo.${c}`, gte: ALBEDO[c] - 0.03, lte: ALBEDO[c] + 0.03, label: `diffuse channel ${c} recovered` })),
    { path: `${R}.fit.heldOutError`, lte: 0.05, label: 'held-out residual small' },
    { path: `${R}.fit.heldOutSamples`, gte: 1000, label: 'over every held-out frame\'s samples' },
    { path: `${R}.fit.gbuffer`, exists: true, label: 'the renderer path named' },
    { path: `${R}.proof.heldOutSamples`, gte: 1000, label: 'judged over many light and view pairs' },
    { path: `${R}.proof.failed`, equals: 0, label: 'every held-out frame within its limit' },
    ...framesMatch(`${R}.proof`, 0.05),
    { path: `${R}.undo.undoable`, equals: false, label: 'saved to disk, so not undoable' },
    { path: `${R}.undo.reasonCode`, equals: 'UNDO_UNAVAILABLE_DURABLE_WRITE', label: 'says why' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved under held-out light' },
  ] },
  { scenario: 'AUDIT: the kept instance holds, found by the name compile gave it', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.material`, includes: `MI_Measured_${NAME}.`, label: 'the instance compile kept' },
    { path: `${R}.frames`, length: 4, label: 'four held-out lights' },
    ...framesMatch(R, 0.05),
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'COMPILE: trained under three lights (5, 45, 85 degrees), 30 iterations a start, a 128 px proof whose frames are written', toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: lambert, name: NAME, trainLightAngles: [5, 45, 85], maxIterations: 30, tau: 0.01, frameSize: 128, exposureTolerance: 0.2, framesDir: FRAMES }, expected: 'success', timeoutMs: 900000, assertions: [
    ...[0, 1, 2].map((c) => ({ path: `${R}.slab.diffuseAlbedo.${c}`, gte: ALBEDO[c] - 0.03, lte: ALBEDO[c] + 0.03, label: `diffuse channel ${c} recovered from three lights` })),
    { path: `${R}.fit.tau`, equals: 0.01, label: 'the residual\'s knee as given' },
    { path: `${R}.proof.exposureTolerance`, equals: 0.2, label: 'each frame\'s threshold at a 20% brighter self' },
    { path: `${R}.proof.frames.0.pixels`, lte: 128 * 128, label: 'judged on a 128 px frame' },
    { path: `${R}.proof.frames.0.files`, length: 3, label: 'its engine, measured and model frames written' },
    { path: `${R}.proof.frames.3.files.0`, includes: `lambert-${ts}_3_75_engine.pfm`, label: 'each frame\'s files named by its place and angle' },
    { path: `${R}.verdict`, equals: 'pass', label: 'proved under held-out light' },
  ] },
  { scenario: 'AUDIT: the kept instance on a 512 px proof held to a 5% brighter self, its frames written', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert, material: INSTANCE, frameSize: 512, exposureTolerance: 0.05, tau: 0.01, framesDir: FRAMES }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.frames`, length: 4, label: 'four held-out lights' },
    { path: `${R}.exposureTolerance`, equals: 0.05, label: 'the tolerance given' },
    { path: `${R}.frames.0.pixels`, gte: 128 * 128, label: 'more of the sphere judged than a 128 px frame holds' },
    { path: `${R}.frames.1.files.2`, includes: `lambert-${ts}_1_35_model.pfm`, label: 'the model frame of the second light written' },
  ] },
  { scenario: 'ERROR: the audit under a light where the measurement holds no sample', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: narrow, material: INSTANCE, heldOutLightAngles: [35, 100] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: the audit\'s fixed threshold past 1', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert, material: INSTANCE, flipThreshold: 1.5 }, expected: 'error' },
  { scenario: 'ERROR: the audit\'s frames folder outside the project', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert, material: INSTANCE, framesDir: dir }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: 'ERROR: the audit\'s proof frame above 1024 px', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert, material: INSTANCE, frameSize: 2048 }, expected: 'error' },
  { scenario: 'AUDIT: a threshold of zero fails', toolName: 'build_environment', arguments: { action: 'audit_measured_material', measurement: lambert, material: INSTANCE, heldOutLightAngles: [20], flipThreshold: 0 }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.failed`, equals: 1, label: 'the frame over its limit' },
    { path: `${R}.why`, includes: '20', label: 'names the light' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
  ] },
];

// Measured materials, where the database is on this machine: the engine is held to the model per pixel (the renderer's
// path followed), and the verdict is whatever the measurement makes of the fit.
const merlDir = process.env.MERL_DIR || '/home/user/ue-rootfs/work/merl';
for (const name of ['teflon', 'nickel']) {
  const file = path.join(merlDir, `${name}.binary`);
  if (!fs.existsSync(file)) continue;
  KEPT.push(`${LOOKDEV}/MI_Measured_${name}_${ts}`);
  testCases.push({ scenario: `COMPILE: measured ${name}`, toolName: 'build_environment', arguments: { action: 'compile_measured_material', measurement: file, name: `${name}_${ts}` }, expected: 'success', timeoutMs: 900000, assertions: [
    ...[0, 1, 2, 3].map((i) => ({ path: `${R}.proof.frames.${i}.radianceRatio`, gte: 0.94, lte: 1.06, label: `${name}, held-out light ${i}: engine radiance near the model` })),
    { path: `${R}.verdict`, exists: true, label: 'judged' },
  ] });
}

testCases.push(
  { scenario: 'Cleanup: the instances the suite kept (the shared parent stays)', toolName: 'manage_asset', arguments: { action: 'delete', paths: KEPT, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the proof frames written', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: FRAMES }, expected: 'success' },
);

try {
  await runToolTests('compile-measured-material', testCases);
} finally {
  if (live) fs.rmSync(dir, { recursive: true, force: true });
}
