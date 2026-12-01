#!/usr/bin/env node
/**
 * Upscaler integration tests: verify_upscaler reads the editor's anti-aliasing method, screen percentage and the
 * resolution it renders at; configure_upscaler sets TSR at a quality mode and the checks find a stretched FXAA frame,
 * MSAA on the deferred renderer, TSR below its range and a World Position Offset material writing no velocity, which
 * configure_upscaler then turns on. Vendor upscalers absent from the project are refused.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/UpscaleTest_${ts}`;
const SWAY = `${DIR}/M_Sway`;
const ACTOR = `UpscaleSway_${ts}`;
const R = 'structuredContent.result';
const K4 = [3840, 2160];
const cvar = (command) => ({ scenario: `Setup: ${command}`, toolName: 'control_editor', arguments: { action: 'console_command', command }, expected: 'success' });

const testCases = [
  { scenario: 'VERIFY: the editor\'s setup at 4K', toolName: 'build_environment', arguments: { action: 'verify_upscaler', outputResolution: K4 }, expected: 'success', assertions: [
    { path: `${R}.outputResolution.0`, equals: 3840, label: 'judged at 4K' },
    { path: `${R}.vendors`, length: 3, label: 'DLSS, FSR and XeSS looked for' },
    { path: `${R}.vendors`, includesObject: { name: 'DLSS', present: false }, label: 'no DLSS here' }] },
  { scenario: 'CREATE: TSR at quality', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'tsr', mode: 'quality', outputResolution: K4 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.method`, equals: 'tsr', label: 'TSR' },
    { path: `${R}.screenPercentage`, approximately: 66.7, tolerance: 0.1, label: '1.5x' },
    { path: `${R}.inputResolution.1`, approximately: 1441, tolerance: 1, label: 'about 1440p in' },
    { path: `${R}.changed`, includesObject: { variable: 'r.ScreenPercentage' }, label: 'the screen percentage set' }] },
  { scenario: 'CREATE: screenPercentage takes over the mode', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'tsr', mode: 'quality', screenPercentage: 58.8 }, expected: 'success', assertions: [
    { path: `${R}.screenPercentage`, approximately: 58.8, tolerance: 0.1, label: 'screenPercentage over mode' }] },
  { scenario: 'VERIFY: FXAA at half resolution only stretches', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'fxaa', screenPercentage: 50 }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'spatial_upscale' }, label: 'spatial_upscale' }] },
  { scenario: 'VERIFY: MSAA on the deferred renderer', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'msaa', mode: 'native' }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'msaa_deferred' }, label: 'msaa_deferred' },
    { path: `${R}.screenPercentage`, equals: 100, label: 'native' }] },
  { scenario: 'VERIFY: TSR at 40% is below its range', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'tsr', screenPercentage: 40 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'still sound' },
    { path: `${R}.notes`, includesObject: { check: 'below_tsr_range' }, label: 'below_tsr_range' }] },
  { scenario: 'Setup: a swaying material', toolName: 'manage_asset', arguments: { action: 'create_material', name: 'M_Sway', path: DIR }, expected: 'success' },
  { scenario: 'Setup: its vertices move with World Position Offset', toolName: 'manage_asset', arguments: { action: 'build_material_graph', materialPath: SWAY, operations: [{ edit: 'add_material_node', id: 'push', nodeType: 'Constant3Vector' }, { edit: 'connect_nodes', from: '$push', to: 'Main.WorldPositionOffset' }] }, expected: 'success' },
  { scenario: 'Setup: a cube drawn with it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: the cube sways', toolName: 'control_actor', arguments: { action: 'set_material', actorName: ACTOR, materialPath: SWAY }, expected: 'success' },
  cvar('r.Velocity.EnableVertexDeformation 0'),
  { scenario: 'VERIFY: World Position Offset with no velocity smears under TSR', toolName: 'build_environment', arguments: { action: 'verify_upscaler' }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'wpo_without_velocity' }, label: 'wpo_without_velocity' },
    { path: `${R}.vertexVelocity`, equals: false, label: 'velocity off' },
    { path: `${R}.wpoPrimitives`, gte: 1, label: 'the cube counted' }] },
  { scenario: 'VERIFY: configure_upscaler turns velocity on for it', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'tsr', mode: 'performance' }, expected: 'success', assertions: [
    { path: `${R}.changed`, includesObject: { variable: 'r.Velocity.EnableVertexDeformation', to: '1' }, label: 'velocity on' },
    { path: `${R}.vertexVelocity`, equals: true, label: 'read back on' },
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' }] },
  cvar('r.Velocity.EnableVertexDeformation 0'),
  { scenario: 'VERIFY: with fixVelocity off the smear stays', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'tsr', fixVelocity: false }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'wpo_without_velocity' }, label: 'still smears' }] },
  { scenario: 'CREATE: the project default kept as TSR', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'tsr', persist: true }, expected: 'success', assertions: [
    { path: `${R}.persisted`, includes: 'DefaultFeatureAntiAliasing', label: 'the default method written' },
    { path: `${R}.saved`, equals: true, label: 'DefaultEngine.ini written' }] },
  { scenario: 'ERROR: DLSS is not installed', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'dlss', mode: 'quality' }, expected: 'error|UPSCALER_NOT_INSTALLED' },
  { scenario: 'ERROR: FSR is not installed', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'fsr' }, expected: 'error|UPSCALER_NOT_INSTALLED' },
  { scenario: 'ERROR: XeSS is not installed', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'xess' }, expected: 'error|UPSCALER_NOT_INSTALLED' },
  { scenario: 'ERROR: an unknown upscaler', toolName: 'build_environment', arguments: { action: 'configure_upscaler', upscaler: 'sharpen' }, expected: 'error' },
  { scenario: 'Cleanup: velocity back to Auto', ...cvar('r.Velocity.EnableVertexDeformation 2') },
  { scenario: 'Cleanup: the screen percentage back to the default', ...cvar('r.ScreenPercentage 0') },
  { scenario: 'Cleanup: the cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the material', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('upscaler', testCases);
