#!/usr/bin/env node
// system_control's project-wide checks, in a level of its own holding one cube: allocate_budgets plans the cube's
// textures and mesh into budgets sent with the call (and refuses views it cannot read, per-view budgets and measure
// without views, and variants without measure); texture_residency reads what the level's textures hold and names a
// texture no component draws; audit_ship_readiness judges the platforms asked; check_reload reports and recovers what a
// code reload left stale; an execute_python run is kept with its purpose in list_capability_gaps; and the actions this
// editor cannot carry out whole are refused for their own reasons: edit_cpp_class of a class or module the project has
// not, bundle_pipeline_cache with no recordings or outside the project, launch_build logPso outside the project. An
// editor that builds no texture or mesh data (-nullrhi) refuses the allocation NOT_MEASURED: those cases are counted
// skipped there (absentOn). A second level is refused opening over the unsaved cube, then opened with discardUnsaved.
// (tests/mcp-tools/core/project-readiness.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/ProjectReadiness_${ts}`;
const NOISE = `${DIR}/T_ResNoise`;
const CUBE = `MCP_PRCube_${ts}`;
const PURPOSE = `MCP gap probe ${ts}: print one line`;
const R = 'structuredContent.result';
const BUDGETS = { textureMemoryMB: 1, meshMemoryMB: 1, assetMemoryMB: 2, views: [] };

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `ProjectReadiness_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a cube in it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: CUBE, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'ERROR: create_level that would load over the cube not yet saved', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: 'L_Second', levelPath: DIR.slice(1), bCreateWorldPartition: false, loadAfterCreate: true, discardUnsaved: false }, expected: 'error|DIRTY_PACKAGES' },
  { scenario: 'Setup: a texture no component draws', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', outputPath: NOISE, width: 32, height: 32 }, expected: 'success' },

  // === ALLOCATE BUDGETS === planned only: apply is sent only where a refusal comes before anything is set.
  { scenario: 'ACTION: allocate_budgets plans into the budgets sent, by the density targets', toolName: 'system_control', arguments: { action: 'allocate_budgets', ...BUDGETS, texelsPerMetre: 256, trianglesPerMetre: 10, strategy: 'cap', limit: 5 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.budgetMB`, equals: 1, label: 'the texture budget sent' },
    { path: `${R}.budgetSource`, equals: 'request', label: 'from the call, not the manifest' },
    { path: `${R}.meshBudgetSource`, equals: 'request', label: 'the mesh budget too' },
    { path: `${R}.assetBudgetMB`, equals: 2, label: 'and the one over both' },
    { path: `${R}.texelsPerMetre`, equals: 256, label: 'the density sent' },
    { path: `${R}.trianglesPerMetreSource`, equals: 'request', label: 'the mesh detail sent' },
    { path: `${R}.viewSource`, equals: 'none', label: 'views [] judges by the density targets' },
    { path: `${R}.strategy`, equals: 'cap', label: 'the caps\' plan listed' },
    { path: `${R}.applied`, equals: false, label: 'planned, not applied' },
    { path: `${R}.cap`, exists: true, label: 'the per-asset caps beside the allocation' },
  ] },
  { scenario: 'ERROR: allocate_budgets with a view that is neither an object nor viewport', toolName: 'system_control', arguments: { action: 'allocate_budgets', textureMemoryMB: 1, views: ['nowhere'], apply: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: allocate_budgets variants without measure', toolName: 'system_control', arguments: { action: 'allocate_budgets', ...BUDGETS, variants: true, maxVariants: 2, measure: false }, expected: 'error|NEEDS_MEASURE', timeoutMs: 120000 },
  { scenario: 'ERROR: allocate_budgets measure with no view to render', toolName: 'system_control', arguments: { action: 'allocate_budgets', ...BUDGETS, measure: true, apply: true }, expected: 'error|NO_VIEWS', timeoutMs: 120000 },
  { scenario: 'ERROR: allocate_budgets per-view budgets with no view', toolName: 'system_control', arguments: { action: 'allocate_budgets', views: [], maxTrianglesPerView: 100000, maxDrawCallsPerView: 50 }, expected: 'error|NO_VIEWS', timeoutMs: 120000 },
  { scenario: 'ERROR: allocate_budgets a frame model with no view', toolName: 'system_control', arguments: { action: 'allocate_budgets', views: [], frameModel: { baseMs: 4, msPerMillionTriangles: 2, msPerThousandDraws: 1 }, frameTimeMs: 16 }, expected: 'error|NO_VIEWS', timeoutMs: 120000 },

  // === TEXTURE RESIDENCY ===
  { scenario: 'READ: texture_residency once the streamer settles', toolName: 'system_control', arguments: { action: 'texture_residency', settleSeconds: 2, limit: 3 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.count`, gte: 0, label: 'the textures the level holds counted' },
    { path: `${R}.residentMB`, gte: 0, label: 'what they hold now' },
    { path: `${R}.requestsPending`, gte: 0, label: 'settleSeconds says what is still pending' },
    { path: `${R}.streaming`, exists: true, label: 'whether texture streaming is on' },
  ] },
  { scenario: 'READ: texture_residency of a texture no component draws', toolName: 'system_control', arguments: { action: 'texture_residency', textures: [NOISE] }, expected: 'success', assertions: [
    { path: `${R}.count`, equals: 0, label: 'none of those named is held' },
    { path: `${R}.notHeld`, length: 1, label: 'it is listed apart' },
    { path: `${R}.notHeld.0.texture`, includes: 'T_ResNoise', label: 'by name' },
    { path: `${R}.notHeldResidentMB`, gte: 0, label: 'what it still holds, if loaded' },
  ] },
  { scenario: 'ERROR: texture_residency settles at most 120 seconds', toolName: 'system_control', arguments: { action: 'texture_residency', settleSeconds: 500 }, expected: 'error' },

  // === SHIP READINESS ===
  { scenario: 'READ: audit_ship_readiness for mobile and webgpu', toolName: 'system_control', arguments: { action: 'audit_ship_readiness', platforms: ['mobile', 'webgpu'] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.platforms`, length: 2, label: 'the two asked' },
    { path: `${R}.platforms.0.platform`, equals: 'mobile', label: 'mobile first' },
    { path: `${R}.platforms.1.platform`, equals: 'webgpu', label: 'then webgpu' },
    { path: `${R}.platforms.0.status`, exists: true, label: 'each judged' },
  ] },
  { scenario: 'ERROR: audit_ship_readiness for a platform it does not judge', toolName: 'system_control', arguments: { action: 'audit_ship_readiness', platforms: ['switch'] }, expected: 'error' },

  // === CODE RELOAD ===
  { scenario: 'READ: check_reload', toolName: 'system_control', arguments: { action: 'check_reload' }, expected: 'success', assertions: [
    { path: `${R}.stale`, exists: true, label: 'what is stale now' },
    { path: `${R}.clean`, exists: true, label: 'and whether nothing is' },
    { path: `${R}.reloads`, exists: true, label: 'the reloads seen this session' },
    { path: `${R}.recovered`, exists: false, label: 'no recovery asked' },
  ] },
  { scenario: 'ACTION: check_reload recover', toolName: 'system_control', arguments: { action: 'check_reload', recover: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.recovered`, gte: 0, label: 'what it re-instanced and re-parented' },
    { path: `${R}.notes`, exists: true, label: 'and what it could not' },
  ] },

  // === CAPABILITY GAPS ===
  { scenario: 'ACTION: execute_python with its purpose', toolName: 'system_control', arguments: { action: 'execute_python', code: 'print("mcp gap probe")', purpose: PURPOSE }, expected: 'success' },
  { scenario: 'READ: list_capability_gaps the latest run', toolName: 'system_control', arguments: { action: 'list_capability_gaps', recent: 1 }, expected: 'success', assertions: [
    { path: `${R}.recent`, length: 1, label: 'recent 1' },
    { path: `${R}.recent.0.purpose`, equals: PURPOSE, label: 'the run just made, with its purpose' },
    { path: `${R}.runs`, gte: 1, label: 'every run kept is counted' },
    { path: `${R}.logPath`, includes: 'CapabilityGaps', label: 'read back from its log' },
    { path: `${R}.unclearSearches`, gte: 0, label: 'the searches nothing clearly matched are counted' },
    { path: `${R}.searches`, exists: true, label: 'and listed' },
  ] },
  { scenario: 'READ: list_capability_gaps with no recent runs listed', toolName: 'system_control', arguments: { action: 'list_capability_gaps', recent: 0 }, expected: 'success', assertions: [
    { path: `${R}.recent`, length: 0, label: 'recent 0 lists none' },
    { path: `${R}.runs`, gte: 1, label: 'the totals still count them' },
  ] },

  // === WHAT NEEDS A C++ PROJECT OR A PACKAGED BUILD === refused for their own reasons before anything is written.
  { scenario: 'ERROR: edit_cpp_class of a name that is no C++ class name', toolName: 'system_control', arguments: { action: 'edit_cpp_class', className: 'Not A Class', edits: [{ file: 'header', find: 'GENERATED_BODY()', replace: 'GENERATED_BODY()' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: edit_cpp_class of a class the project has not', toolName: 'system_control', arguments: { action: 'edit_cpp_class', className: `AMcpNoSuch${ts}`, edits: [{ file: 'header', find: 'GENERATED_BODY()', replace: 'GENERATED_BODY()\n\tint32 Value = 1;' }], compile: false }, expected: 'error|CLASS_NOT_FOUND' },
  { scenario: 'ERROR: edit_cpp_class in a module the project has not', toolName: 'system_control', arguments: { action: 'edit_cpp_class', className: `/Script/McpNoModule${ts}.McpThing`, header: '#pragma once\n', compile: false }, expected: 'error|MODULE_NOT_FOUND' },
  { scenario: 'ERROR: bundle_pipeline_cache outside the project', toolName: 'system_control', arguments: { action: 'bundle_pipeline_cache', archiveDirectory: '/etc' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: bundle_pipeline_cache with no recordings to bundle', toolName: 'system_control', arguments: { action: 'bundle_pipeline_cache', platform: 'Linux' }, expected: 'error|NOT_FOUND' },
  { scenario: 'ERROR: launch_build logPso from outside the project', toolName: 'system_control', arguments: { action: 'launch_build', archiveDirectory: '/etc', seconds: 5, logPso: true }, expected: 'error|INVALID_ARGUMENT' },

  // === CLEANUP === a second level opened over this one, its unsaved cube dropped as asked.
  { scenario: 'ACTION: create_level and open it, dropping the unsaved cube', toolName: 'manage_level_structure', arguments: { action: 'create_level', levelName: 'L_Second', levelPath: DIR.slice(1), bCreateWorldPartition: false, loadAfterCreate: true, discardUnsaved: true, save: true }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.levelPath`, includes: 'L_Second', label: 'the second level made' },
  ] },
  { scenario: 'Cleanup: the cube', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [CUBE] }, expected: 'success|not found' },
  { scenario: 'Cleanup: the level and its texture', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('project-readiness', testCases, { absentOn: ['NOT_MEASURED'] });
