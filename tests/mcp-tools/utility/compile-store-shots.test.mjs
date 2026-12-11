#!/usr/bin/env node
// inspect compile_store_shots and audit_store_shots: a lit yard with four props, a wall hiding one of them from the
// west, under a sky. Five storefront shots chosen by the lazy greedy over the submodular objective, with the bound that
// certifies them, drawn at 1920x1080 and held to the store spec; then the spec broken on purpose (a resolution the shots
// do not have, the same file given twice, square images, bright punchy frames); a looser spec still passes, and a set
// with one prop weighted three times, cameras a metre clear and no diversity term is chosen and certified. Needs a
// renderer: under -nullrhi compile_store_shots is refused.
// (tests/mcp-tools/utility/compile-store-shots.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const R = 'structuredContent.result';
const TAG = `MCPStoreTag_${ts}`;
const SUBJECT = `MCPStoreSubject_${ts}`;
const NAME = `Store_${ts}`;
const DIR = `Saved/MCPTest/StoreShots_${ts}`;
const X = 120000, Y = 120000;
const at = (dx, dy, z) => ({ x: X + dx, y: Y + dy, z });
const PROPS = ['Cone', 'Pillar', 'Ball', 'Crate'].map((n) => `MCP_Store${n}_${ts}`);
// looser than the default store spec on every count, so a set that meets the default meets it too
const LOOSE = { aspect: 16 / 9, aspectTolerance: 0.05, formats: ['png', 'jpg'], maxBytes: 50 * 1024 * 1024, maxCount: 10, minLuma: 0.01, maxLuma: 0.99, minContrast: 0.01, maxClipped: 0.9, duplicateFlip: 0.01 };

const testCases = [
  { scenario: 'Store shots unit test', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Inspect.StoreShots', maxTests: 5, timeoutSeconds: 120 }, expected: 'success', assertions: [
    { path: `${R}.tests`, minLength: 1, label: 'ran' },
    { path: `${R}.allPassed`, equals: true, label: 'passed' },
  ] },
  { scenario: 'Setup: a yard, four props and a wall', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_StoreFloor_${ts}`, location: at(0, 0, -10), scale: [120, 120, 0.2] },
    { actorName: `MCP_StoreCone_${ts}`, classPath: '/Engine/BasicShapes/Cone', location: at(-500, -400, 100), scale: [2, 2, 2], tags: [TAG, SUBJECT] },
    { actorName: `MCP_StorePillar_${ts}`, classPath: '/Engine/BasicShapes/Cylinder', location: at(500, -400, 150), scale: [1.2, 1.2, 3], tags: [TAG, SUBJECT] },
    { actorName: `MCP_StoreBall_${ts}`, classPath: '/Engine/BasicShapes/Sphere', location: at(-500, 500, 100), scale: [2, 2, 2], tags: [TAG, SUBJECT] },
    { actorName: `MCP_StoreCrate_${ts}`, location: at(500, 500, 75), scale: [1.5, 1.5, 1.5], tags: [TAG, SUBJECT] },
    { actorName: `MCP_StoreWall_${ts}`, location: at(-850, -400, 200), scale: [0.3, 6, 4] },
  ] }, expected: 'success' },
  { scenario: 'Setup: a sun', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.DirectionalLight', actorName: `MCP_StoreSun_${ts}`, location: at(0, 0, 1500), rotation: { pitch: -45, yaw: 130, roll: 0 }, tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: a sky', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.SkyAtmosphere', actorName: `MCP_StoreSky_${ts}`, location: at(0, 0, 0), tags: [TAG] }, expected: 'success' },
  { scenario: 'Setup: sky light', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.SkyLight', actorName: `MCP_StoreSkyLight_${ts}`, location: at(0, 0, 500), tags: [TAG] }, expected: 'success' },
  { scenario: 'ERROR: nothing to show', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a subject not in the level', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, subjects: [`MCP_NoSuch_${ts}`], dryRun: true }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a height that is not a multiple of 8', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, width: 1920, height: 1081, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: dryRun chooses five views with a certified bound', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, count: 5, dryRun: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.dryRun`, equals: true, label: 'nothing drawn' },
    { path: `${R}.shots`, length: 5, label: 'five shots' },
    { path: `${R}.subjects`, length: 4, label: 'the four tagged props' },
    { path: `${R}.solver.certifiedRatio`, gte: 0.632, label: 'at least 1 - 1/e of the best five, on this level' },
    { path: `${R}.solver.candidates`, gte: 100, label: 'many views weighed' },
    { path: `${R}.subjects.0.covered`, gte: 0.5, label: 'every prop shown' },
    { path: `${R}.subjects.1.covered`, gte: 0.5, label: 'every prop shown' },
    { path: `${R}.subjects.2.covered`, gte: 0.5, label: 'every prop shown' },
    { path: `${R}.subjects.3.covered`, gte: 0.5, label: 'every prop shown' },
  ] },
  { scenario: 'READ: the ball weighted three times, cameras kept a metre clear, on coverage and grade alone, graded on 256 px previews', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, subjects: PROPS, weights: [1, 1, 3, 1], clearanceCm: 100, diversity: 0, quality: 0.3, previewWidth: 256, count: 5, dryRun: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.shots`, length: 5, label: 'five shots' },
    { path: `${R}.subjects.2.subject`, equals: PROPS[2], label: 'the ball' },
    { path: `${R}.subjects.2.weight`, equals: 3, label: 'weighted three times' },
    { path: `${R}.subjects.2.covered`, gte: 0.5, label: 'and shown' },
    { path: `${R}.solver.diversity`, equals: 0, label: 'no diversity term' },
    { path: `${R}.solver.quality`, equals: 0.3, label: 'the grade weighed at 0.3' },
    { path: `${R}.solver.graded`, gte: 5, label: 'every pick graded on a preview' },
    { path: `${R}.solver.certifiedRatio`, gte: 0.632, label: 'still certified' },
  ] },
  { scenario: 'READ: two views through a 45 degree lens', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, count: 2, fov: 45, previewWidth: 0, dryRun: true }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.shots`, length: 2, label: 'two shots' },
    { path: `${R}.shots.0.fov`, equals: 45, label: 'drawn through the lens asked for' },
    { path: `${R}.shots.1.fov`, equals: 45, label: 'each of them' },
  ] },
  { scenario: 'ERROR: a fractional count of shots', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, count: 2.5, dryRun: true }, expected: 'error' },
  { scenario: 'COMPILE: five storefront shots drawn at 1920x1080 and held to the spec', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, count: 5, outputDir: DIR, ...LOOSE }, expected: 'success', timeoutMs: 1500000, captureResult: { key: 'shot1', fromField: 'result.files.0' }, assertions: [
    { path: `${R}.files`, length: 5, label: 'five files' },
    { path: `${R}.audit.verdict`, equals: 'pass', label: 'the store spec met' },
    { path: `${R}.audit.duplicates`, length: 0, label: 'no two the same shot' },
    { path: `${R}.solver.certifiedRatio`, gte: 0.632, label: 'certified' },
    { path: `${R}.manifest`, includes: `${NAME}.json`, label: 'the poses kept' },
  ] },
  { scenario: 'ERROR: the set is not drawn over without replace', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, outputDir: DIR }, expected: 'error|NAME_TAKEN' },
  { scenario: 'AUDIT: the folder meets the spec', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
    { path: `${R}.count`, equals: 5, label: 'five images' },
    { path: `${R}.closestPairFlip`, gte: 0.1, label: 'the closest two are still different shots' },
  ] },
  { scenario: 'AUDIT: a store that wants 2560 wide', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR, minWidth: 2560, minHeight: 1440 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.findings.0.kind`, equals: 'resolution', label: 'the resolution named' },
  ] },
  { scenario: 'AUDIT: the same shot given twice', toolName: 'inspect', arguments: { action: 'audit_store_shots', files: ['${captured:shot1}', '${captured:shot1}'], minCount: 2 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.duplicates`, length: 1, label: 'the pair found' },
    { path: `${R}.duplicates.0.flip`, lte: 0.001, label: 'identical' },
  ] },
  { scenario: 'AUDIT: a looser store spec on every count still passes', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR, ...LOOSE }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: a store that wants square images, at most three', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR, aspect: 1, aspectTolerance: 0.01, maxCount: 3 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.findings`, includesObject: { kind: 'aspect' }, label: '16:9 is not square' },
    { path: `${R}.findings`, includesObject: { kind: 'count' }, label: 'five is more than three' },
  ] },
  { scenario: 'AUDIT: a store that wants bright, punchy frames', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR, minLuma: 0.95, minContrast: 0.9 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'fail' },
    { path: `${R}.findings`, includesObject: { kind: 'too_dark' }, label: 'darker than the bar' },
    { path: `${R}.findings`, includesObject: { kind: 'flat' }, label: 'flatter than the bar' },
  ] },
  { scenario: 'ERROR: a store that wants three and a half images at most', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR, maxCount: 3.5 }, expected: 'error' },
  { scenario: 'ERROR: a folder with no images', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: `Saved/MCPTest/NoSuch_${ts}` }, expected: 'error|FILES_NOT_FOUND' },
  // Drawn again with replace, the new set takes the earlier one's place whole: its two shots alone are left in the folder.
  { scenario: 'COMPILE: the set drawn again over the earlier one (replace), two small shots', toolName: 'inspect', arguments: { action: 'compile_store_shots', name: NAME, tag: SUBJECT, count: 2, width: 640, height: 360, replace: true, outputDir: DIR, ...LOOSE }, expected: 'success', timeoutMs: 1500000, assertions: [
    { path: `${R}.files`, length: 2, label: 'two files' },
    { path: `${R}.manifest`, includes: `${NAME}.json`, label: 'the poses kept' },
  ] },
  { scenario: 'AUDIT: the folder holds the new set alone', toolName: 'inspect', arguments: { action: 'audit_store_shots', folder: DIR, ...LOOSE }, expected: 'success', assertions: [
    { path: `${R}.count`, equals: 2, label: 'the earlier five gone, nothing staged left beside them' },
  ] },
  { scenario: 'DELETE: the yard by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: the shots and their manifest', toolName: 'system_control', arguments: { action: 'remove_build_output', directory: DIR }, expected: 'success', assertions: [
    { path: `${R}.removed`, equals: true, label: 'the folder gone' },
  ] },
];

runToolTests('compile-store-shots', testCases, {});
