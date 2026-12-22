#!/usr/bin/env node
// manage_asset audit_import and clean_import: a chair box authored in metres, off its pivot, wound inside out,
// a crate, a normal map and a mask imported as colour and the normal map imported twice are judged; clean_import
// fixes them all (the duplicate replaced by its first copy and deleted) and the audit after passes, every mesh surface
// kept but for the scale. A folder with nothing in it, a missing asset and engine content are refused.
// (tests/mcp-tools/core/import-cleanup.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Import_${ts}`;
const CHAIR = `DM_Chair_${ts}`;
const CRATE = `DM_Crate_${ts}`;

// What an exporter leaves: a chair box authored in metres (0.9 across), off its pivot and wound inside out, a sound
// crate, a normal map and a mask with colour settings, and the normal map twice.
const setup = [
  { scenario: 'Setup: a chair box 0.9 across', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: CHAIR, width: 0.9, height: 0.9, depth: 0.9, location: { x: 0, y: 7000, z: 0 } }, expected: 'success' },
  { scenario: 'Setup: off its pivot', toolName: 'manage_geometry', arguments: { action: 'translate_mesh', actorName: CHAIR, translation: { x: 5, y: 5, z: 0 } }, expected: 'success' },
  { scenario: 'Setup: wound inside out', toolName: 'manage_geometry', arguments: { action: 'optimize_mesh', optimization: 'flip_normals', actorName: CHAIR }, expected: 'success' },
  { scenario: 'Setup: baked as Chair_01', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: CHAIR, outputPath: `${FOLDER}/Chair_01` }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Setup: a sound crate', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: CRATE, width: 100, height: 100, depth: 100, location: { x: 300, y: 7000, z: 0 } }, expected: 'success' },
  { scenario: 'Setup: baked as SM_Crate', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: CRATE, outputPath: `${FOLDER}/SM_Crate` }, expected: 'success', timeoutMs: 30000 },
  ...[['Brick_N', 'Brick'], ['BrickCopy_N', 'Brick'], ['Brick_ORM', 'Checker']].map(([name, patternType]) => ({ scenario: `Setup: texture ${name}`, toolName: 'manage_asset', arguments: { action: 'create_pattern_texture', name, path: FOLDER, patternType, width: 64, height: 64 }, expected: 'success' })),
];

const testCases = [
  ...setup,
  { scenario: 'AUDIT: the import as it came in', toolName: 'manage_asset', arguments: { action: 'audit_import', folder: FOLDER, staticLighting: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.assets', equals: 5, label: 'five assets' },
    { path: 'structuredContent.result.rules.orientation.errors', equals: 1, label: 'the face turned round' },
    { path: 'structuredContent.result.rules.units.errors', equals: 1, label: 'the chair in metres' },
    { path: 'structuredContent.result.rules.pivot.warnings', equals: 1, label: 'the chair off its pivot' },
    { path: 'structuredContent.result.rules.texture_settings.errors', equals: 3, label: 'two normal maps and a mask read as colour' },
    { path: 'structuredContent.result.rules.duplicate.warnings', equals: 1, label: 'the normal map twice' },
    { path: 'structuredContent.result.rules.lightmap.errors', equals: 2, label: 'neither mesh has lightmap UVs of its own' },
    { path: 'structuredContent.result.rules.naming.warnings', gte: 4, label: 'names without their prefix' },
  ] },
  { scenario: 'CLEAN: everything fixed and proved', toolName: 'manage_asset', arguments: { action: 'clean_import', folder: FOLDER, staticLighting: true, fix: ['orientation', 'degenerate', 'units', 'pivot', 'uvs', 'lightmap', 'collision', 'nanite', 'texture_settings', 'texture_size', 'naming', 'duplicate'] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.errors', equals: 0, label: 'no error left' },
    { path: 'structuredContent.result.proof.preserved.failed', equals: 0, label: 'every surface kept' },
    { path: 'structuredContent.result.proof.preserved.checked', equals: 2, label: 'both meshes checked' },
    { path: 'structuredContent.result.removed', length: 1, label: 'the duplicate gone' },
    { path: 'structuredContent.result.renamed', length: 3, label: 'the chair and the two textures renamed' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' },
  ] },
  { scenario: 'AUDIT: the folder now passes', toolName: 'manage_asset', arguments: { action: 'audit_import', folder: FOLDER, staticLighting: true, maxFindings: 10 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.assets', equals: 4, label: 'four assets left' },
  ] },
  { scenario: 'CHECK: the chair is 90 cm, sound, on its pivot', toolName: 'inspect', arguments: { action: 'check_mesh', meshPath: `${FOLDER}/SM_Chair_01` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.size.0', approximately: 90, tolerance: 0.01, label: '90 cm' },
    { path: 'structuredContent.result.closed', equals: true, label: 'closed' },
    { path: 'structuredContent.result.flippedEdges', equals: 0, label: 'wound one way' },
  ] },
  { scenario: 'CLEAN: only what is asked, unsaved, with limits of its own', toolName: 'manage_asset', arguments: { action: 'clean_import', paths: [`${FOLDER}/SM_Crate`], fix: ['units'], save: false, minSizeCm: 200, maxSizeCm: 100000, maxTextureSize: 2048, naniteTriangles: 5, naming: false, maxAssets: 10 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.changed.0.fixed.0', equals: 'units', label: 'units only' },
    { path: 'structuredContent.result.saved', equals: false, label: 'not saved' },
  ] },
  { scenario: 'ERROR: nothing named', toolName: 'manage_asset', arguments: { action: 'audit_import' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a folder with nothing in it', toolName: 'manage_asset', arguments: { action: 'audit_import', folder: `/Game/MCPTest/Empty_${ts}` }, expected: 'error|NO_ASSETS' },
  { scenario: 'ERROR: a missing asset', toolName: 'manage_asset', arguments: { action: 'audit_import', paths: [`${FOLDER}/Nothing`] }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: engine content is not changed', toolName: 'manage_asset', arguments: { action: 'clean_import', paths: ['/Engine/BasicShapes/Cube'] }, expected: 'error|ENGINE_CONTENT' },
  { scenario: 'Cleanup: the dynamic meshes', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [CHAIR, CRATE], force: true }, expected: 'success' },
  { scenario: 'Cleanup: the folder', toolName: 'manage_asset', arguments: { action: 'delete', paths: [FOLDER], force: true }, expected: 'success' },
];

runToolTests('import-cleanup', testCases, {});
