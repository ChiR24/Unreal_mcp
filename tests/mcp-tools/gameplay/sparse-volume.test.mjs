#!/usr/bin/env node
/**
 * Sparse volume integration tests: make_sparse_volume writes a rising smoke plume and a still cloud as sparse volume
 * textures, placing a Heterogeneous Volume that plays the plume; verify_sparse_volume finds them sound, finds the
 * player mis-set once its steps, playback and scale are changed, and finds the frames of a volume too thin
 * to hold voxels empty.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/VolumeTest_${ts}`;
const PLUME = `${DIR}/SVT_Plume`;
const ACTOR = 'SVT_Plume';
const R = 'structuredContent.result';
const COMPONENT = 'HeterogeneousVolumeComponent';

const testCases = [
  { scenario: 'CREATE: a rising plume, placed and playing', toolName: 'manage_effect', arguments: { action: 'make_sparse_volume', outputPath: PLUME, resolution: 48, frames: 12, place: true, location: [0, 0, 100], voxelSize: 5, frameRate: 30 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'passes its own checks' },
    { path: `${R}.frames`, equals: 12, label: 'twelve frames' },
    { path: `${R}.formatA`, equals: 'PF_R16F', label: '16-bit density' },
    { path: `${R}.actorName`, equals: ACTOR, label: 'placed' },
    { path: `${R}.notes`, length: 0, label: 'no notes' },
    { path: `${R}.rows.0.min.2`, equals: 0, label: 'the sequence starts at the origin' },
    { path: `${R}.rows.11.pages`, gte: 4, label: 'the last frame holds pages' },
    { path: `${R}.saved`, equals: true, label: 'saved' }] },
  { scenario: 'CREATE: a still cloud', toolName: 'manage_effect', arguments: { action: 'make_sparse_volume', outputPath: `${DIR}/SVT_Cloud`, shape: 'cloud', resolution: 64, seed: 3 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.frames`, equals: 1, label: 'one frame' },
    { path: `${R}.rows.0.pages`, gte: 8, label: 'it holds pages' }] },
  { scenario: 'VERIFY: the plume and the volume playing it', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume', volumePath: PLUME, actorName: ACTOR, dropRatio: 0.4, boundsJump: 0.5, maxStepFactor: 3, maxStretch: 2 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.problems`, length: 0, label: 'no problems' }] },
  { scenario: 'VERIFY: the actor alone names its texture', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume', actorName: ACTOR }, expected: 'success', assertions: [
    { path: `${R}.volumePath`, includes: 'SVT_Plume', label: 'through its material' }] },
  { scenario: 'VERIFY: a pool over a small budget', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume', volumePath: PLUME, budgetMb: 0.1 }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'over_budget', count: 1 }, label: 'over_budget' }] },
  { scenario: 'Setup: coarse steps', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: ACTOR, componentName: COMPONENT, propertyName: 'StepFactor', value: 6 }, expected: 'success' },
  { scenario: 'Setup: stopped', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: ACTOR, componentName: COMPONENT, propertyName: 'bPlaying', value: false }, expected: 'success' },
  { scenario: 'Setup: stretched tall', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: ACTOR, scale: { x: 5, y: 5, z: 20 } }, expected: 'success' },
  { scenario: 'VERIFY: the mis-set player', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume', actorName: ACTOR }, expected: 'success', assertions: [
    { path: `${R}.notes`, includesObject: { check: 'coarse_steps' }, label: 'coarse_steps' },
    { path: `${R}.notes`, includesObject: { check: 'not_playing' }, label: 'not_playing' },
    { path: `${R}.notes`, includesObject: { check: 'stretched_voxels' }, label: 'stretched_voxels' }] },
  { scenario: 'VERIFY: a volume too thin to hold voxels', toolName: 'manage_effect', arguments: { action: 'make_sparse_volume', outputPath: `${DIR}/SVT_Thin`, resolution: 32, frames: 4, density: 0.02 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'empty_frames', count: 4 }, label: 'every frame empty' }] },
  { scenario: 'ERROR: verify on no texture', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume', volumePath: `${DIR}/Nope` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: verify on no actor', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume', actorName: `NoVolume_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: verify with nothing named', toolName: 'manage_effect', arguments: { action: 'verify_sparse_volume' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: make into engine content', toolName: 'manage_effect', arguments: { action: 'make_sparse_volume', outputPath: '/Engine/SVT_No' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the volume actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the volumes', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('sparse-volume', testCases, { absentOn: ['SPARSE_VOLUME_NOT_BUILT'] });
