#!/usr/bin/env node
// system_control get_budgets, set_budgets and audit_budgets: the project's budget manifest (enginewire.manifest.json).
// The suite writes only a platform of its own and removes it at the end, so a project's base budgets are left alone
// (and a manifest the suite created is removed again, since it then sets nothing). Its platform's caps are set so the
// scene breaks each one: a cube is 12 triangles over a cap of 1, the default material's textures exceed 1 px, a movable
// light casts dynamic shadows past a cap of 0, and a target of 1 texel a metre is far below any slot.
// (tests/mcp-tools/core/budgets.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPBudgetTag_${ts}`;
const PLATFORM = `EngineWireTest_${ts}`;
const CUBE = `MCP_BudgetCube_${ts}`;
const LIGHT = `MCP_BudgetLight_${ts}`;
const GRID = '/Engine/EngineMaterials/DefaultMaterial';
const CAMERA = { location: { x: 90000, y: 90000, z: 300 }, rotation: { pitch: -30, yaw: 45, roll: 0 } };

const testCases = [
  { scenario: 'Setup: a cube in the default material', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: CUBE, location: [90300, 90300, 60], materialPath: GRID },
  ] }, expected: 'success' },
  { scenario: 'Setup: a movable light casting shadows', toolName: 'build_environment', arguments: { action: 'create_light', lightType: 'Point', name: LIGHT, location: { x: 90300, y: 90300, z: 400 }, properties: { castShadows: true, mobility: 'Movable' } }, expected: 'success' },

  { scenario: 'READ: get_budgets without the suite\'s platform', toolName: 'system_control', arguments: { action: 'get_budgets' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.valid', equals: true, label: 'the manifest reads (or there is none)' },
    { path: 'structuredContent.result.budgets.frameTimeMs.value', exists: true, label: 'a frame time always applies' },
  ] },
  { scenario: 'ERROR: get_budgets for a platform the manifest does not list', toolName: 'system_control', arguments: { action: 'get_budgets', platform: PLATFORM }, expected: 'error|PLATFORM_NOT_IN_MANIFEST' },
  { scenario: 'ERROR: set_budgets refuses a misspelt budget and writes nothing', toolName: 'system_control', arguments: { action: 'set_budgets', platform: PLATFORM, budgets: { frameTime: 16 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: set_budgets refuses a budget out of range', toolName: 'system_control', arguments: { action: 'set_budgets', platform: PLATFORM, budgets: { maxTextureSize: 32768 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: set_budgets with nothing to change', toolName: 'system_control', arguments: { action: 'set_budgets' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ACTION: set_budgets adds the suite\'s platform', toolName: 'system_control', arguments: { action: 'set_budgets', platform: PLATFORM, budgets: {
    frameTimeMs: 100, maxTextureSize: 1, maxTrianglesPerMesh: 1, maxShadowCastingLights: 0, texelsPerMetre: 1, texelTolerance: 1.1, allowNanite: false, textureMemoryMB: 1048576,
  } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.written', equals: true, label: 'written' },
    { path: 'structuredContent.result.platforms', includes: PLATFORM, label: 'the platform is listed' },
    { path: 'structuredContent.result.budgets.maxTextureSize.source', equals: 'platform', label: 'its own cap applies' },
  ] },
  { scenario: 'ACTION: set_budgets removes one budget with null', toolName: 'system_control', arguments: { action: 'set_budgets', platform: PLATFORM, budgets: { textureMemoryMB: null } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.changed', includes: 'textureMemoryMB', label: 'named as changed' },
    { path: 'structuredContent.result.manifest.platforms', exists: true, label: 'the platform stays' },
  ] },
  { scenario: 'READ: get_budgets for the suite\'s platform', toolName: 'system_control', arguments: { action: 'get_budgets', platform: PLATFORM }, expected: 'success', assertions: [
    { path: 'structuredContent.result.platform', equals: PLATFORM, label: 'resolved for the platform' },
    { path: 'structuredContent.result.budgets.frameTimeMs.value', equals: 100, label: 'the platform\'s frame time' },
    { path: 'structuredContent.result.budgets.allowNanite.value', equals: false, label: 'a bool reads as a bool' },
  ] },

  // All 15 rows in one reply: with a renderer the texture rows list their textures and run past the default page.
  { scenario: 'READ: audit_budgets judges the level against the platform', toolName: 'system_control', arguments: { action: 'audit_budgets', platform: PLATFORM }, options: { maxReplyChars: 30000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.platform', equals: PLATFORM, label: 'judged for the platform' },
    { path: 'structuredContent.result.checks.0.check', equals: 'frame_time', label: 'frame time first' },
    { path: 'structuredContent.result.checks', includesObject: { check: 'frame_time', limit: 100, source: 'platform' }, label: 'against the platform\'s frame time' },
    { path: 'structuredContent.result.checks', includesObject: { check: 'texture_size', status: 'over', source: 'platform' }, label: 'textures over 1 px' },
    { path: 'structuredContent.result.checks', includesObject: { check: 'triangles', status: 'over' }, label: 'the cube over 1 triangle' },
    { path: 'structuredContent.result.checks', includesObject: { check: 'shadow_lights', status: 'over' }, label: 'the light over a cap of 0' },
    { path: 'structuredContent.result.checks', includesObject: { check: 'texel_density', status: 'over' }, label: 'every slot far above 1 texel a metre' },
    { path: 'structuredContent.result.checks', includesObject: { check: 'texture_memory', source: 'default' }, label: 'the removed budget falls back to the engine default' },
  ] },
  { scenario: 'READ: audit_budgets runs only the checks asked', toolName: 'system_control', arguments: { action: 'audit_budgets', platform: PLATFORM, checks: ['triangles', 'nanite'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.checks', length: 2, label: 'two rows' },
    { path: 'structuredContent.result.checks.0.check', equals: 'triangles', label: 'triangles first' },
    { path: 'structuredContent.result.checks.1.check', equals: 'nanite', label: 'then nanite' },
  ] },
  { scenario: 'ERROR: audit_budgets refuses an unknown check', toolName: 'system_control', arguments: { action: 'audit_budgets', checks: ['beauty'] }, expected: 'error' },
  { scenario: 'ERROR: audit_budgets refuses a platform the manifest does not list', toolName: 'system_control', arguments: { action: 'audit_budgets', platform: `${PLATFORM}_missing` }, expected: 'error|PLATFORM_NOT_IN_MANIFEST' },
  { scenario: 'READ: audit_materials judges texel density against the platform\'s target', toolName: 'inspect', arguments: { action: 'audit_materials', checks: ['texel_density'], platform: PLATFORM, ...CAMERA }, expected: 'success', assertions: [
    { path: 'structuredContent.result.texelDensity.reference', equals: 'target', label: 'against the target, not the median' },
    { path: 'structuredContent.result.texelDensity.targetTexelsPerMetre', equals: 1, label: 'the platform\'s target' },
  ] },
  // The light is a knob only where shadows are drawn: an editor at Shadow quality Low (as system-control leaves it, or
  // as a first start on a software renderer picks) draws none and refuses NOTHING_TO_TRY.
  { scenario: 'Setup: shadows drawn for fit_frame_budget', toolName: 'system_control', arguments: { action: 'set_scalability', category: 'Shadow', level: 2 }, expected: 'success' },
  { scenario: 'OPTIONAL: fit_frame_budget takes the platform\'s frame time when budgetMs is left out', toolName: 'system_control', arguments: { action: 'fit_frame_budget', platform: PLATFORM, dryRun: true, ...CAMERA }, expected: 'success', timeoutMs: 30000, assertions: [
    { path: 'structuredContent.result.budgetMs', equals: 100, label: 'the platform\'s 100 ms' },
    { path: 'structuredContent.result.budgetSource', equals: 'platform', label: 'from the platform' },
  ] },
  { scenario: 'Cleanup: shadows back to Low', toolName: 'system_control', arguments: { action: 'set_scalability', category: 'Shadow', level: 0 }, expected: 'success' },

  { scenario: 'ACTION: set_budgets defaultPlatform', toolName: 'system_control', arguments: { action: 'set_budgets', defaultPlatform: PLATFORM }, expected: 'success', assertions: [
    { path: 'structuredContent.result.defaultPlatform', equals: PLATFORM, label: 'set' },
  ] },
  { scenario: 'READ: get_budgets with no platform uses the default one', toolName: 'system_control', arguments: { action: 'get_budgets' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.platform', equals: PLATFORM, label: 'the default platform' },
  ] },
  { scenario: 'Cleanup: set_budgets removePlatform (and the default naming it)', toolName: 'system_control', arguments: { action: 'set_budgets', platform: PLATFORM, removePlatform: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.changed', includes: 'defaultPlatform', label: 'the default cleared with it' },
  ] },
  { scenario: 'ERROR: set_budgets removePlatform of a platform already gone', toolName: 'system_control', arguments: { action: 'set_budgets', platform: PLATFORM, removePlatform: true }, expected: 'error|PLATFORM_NOT_IN_MANIFEST' },
  { scenario: 'ERROR: set_budgets replace with a bad budget writes nothing', toolName: 'system_control', arguments: { action: 'set_budgets', replace: true, budgets: { allowNanite: 1 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
  { scenario: 'Cleanup: delete the light', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [LIGHT] }, expected: 'success|not found' },
];

// An editor started with -nullrhi draws no frame: audit_materials and fit_frame_budget refuse there (NO_RENDERER) and are
// skipped, and its texture rows are not measured (no texture is built for display), so the suite runs in an editor that
// renders (RENDER_SUITES).
runToolTests('budgets', testCases, { absentOn: ['NO_RENDERER'] });
