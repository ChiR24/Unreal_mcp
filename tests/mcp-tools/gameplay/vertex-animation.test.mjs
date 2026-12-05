#!/usr/bin/env node
/**
 * Vertex animation texture integration tests on the engine's skeletal cube: a bend and a slide of its child bone are
 * baked with make_vertex_animation into position and normal textures, a static mesh and a playback material;
 * verify_vertex_animation finds the bakes sound and true to their animations, and finds a texture compared with the
 * wrong animation, sampled at the wrong rate, played by a mesh whose bounds miss its motion, read through the wrong UV
 * channel or block compressed. A root keyed near the +-180 degree yaw seam is baked rising without turning.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/VatTest_${ts}`;
const MESH = '/Engine/EngineMeshes/SkeletalCube';
const SKELETON = '/Engine/EngineMeshes/SkeletalCube_Skeleton';
const BEND = `${DIR}/A_Bend`;
const SLIDE = `${DIR}/A_Slide`;
const LIFT = `${DIR}/A_Lift`;
const R = 'structuredContent.result';

const clip = (path, keys, bone = 'Bone02') => {
  const name = path.split('/').pop();
  return [
    { scenario: `Setup: ${name}`, toolName: 'animation_physics', arguments: { action: 'create_animation_sequence', name, path: DIR, skeletonPath: SKELETON }, expected: 'success' },
    { scenario: `Setup: ${name} lasts 1 s`, toolName: 'animation_physics', arguments: { action: 'set_sequence_length', assetPath: path, length: 1, frameRate: 30 }, expected: 'success' },
    { scenario: `Setup: ${name} gets a track for ${bone}`, toolName: 'animation_physics', arguments: { action: 'add_bone_track', assetPath: path, boneName: bone }, expected: 'success' },
    ...keys.map((key) => ({ scenario: `Setup: ${name} key at frame ${key.frame}`, toolName: 'animation_physics', arguments: { action: 'set_bone_key', assetPath: path, boneName: bone, ...key }, expected: 'success' })),
  ];
};

const testCases = [
  ...clip(BEND, [
    { frame: 0, location: { x: 14.326, y: 0, z: 0 }, rotation: [0, 0, 0] },
    { frame: 30, location: { x: 14.326, y: 0, z: 30 }, rotation: [0, 60, 0] }]),
  ...clip(SLIDE, [
    { frame: 0, location: { x: 14.326, y: 0, z: 0 } },
    { frame: 30, location: { x: 14.326, y: 40, z: 0 } }]),
  // The root's reference rotation sits at the +-180 degree yaw seam, close to gimbal: keyed for its height alone, it must
  // hold that rotation between the keys and not turn a full circle.
  ...clip(LIFT, [
    { frame: 0, location: { x: 0, y: 0, z: 0 } },
    { frame: 30, location: { x: 0, y: 0, z: 50 } }], 'Bone01'),
  { scenario: 'CREATE: make_vertex_animation bakes the bend and places it', toolName: 'manage_effect', arguments: { action: 'make_vertex_animation', meshPath: MESH, animationPath: BEND, outputPath: `${DIR}/VAT_Bend`, frameRate: 30, maxFrames: 64, toleranceCm: 0.5, place: true, location: [0, 0, 100] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'passes its own checks' },
    { path: `${R}.frames`, equals: 31, label: 'a second at 30 fps' },
    { path: `${R}.vertices`, equals: 24, label: 'every vertex' },
    { path: `${R}.lookupChannel`, equals: 1, label: 'the lookups on a channel of their own' },
    { path: `${R}.maxDriftCm`, approximately: 0, tolerance: 0.1, label: 'true to the animation' },
    { path: `${R}.offsetRangeCm.max.1`, gte: 20, label: 'the bend moves the cube' },
    { path: `${R}.actorName`, includes: 'VAT_Bend', label: 'placed' },
    { path: `${R}.saved`, equals: true, label: 'saved' }] },
  { scenario: 'CREATE: make_vertex_animation bakes the slide', toolName: 'manage_effect', arguments: { action: 'make_vertex_animation', meshPath: MESH, animationPath: SLIDE, outputPath: `${DIR}/VAT_Slide` }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.materialPath`, includes: 'VAT_Slide_Material', label: 'a playback material' },
    { path: `${R}.offsetRangeCm.max.0`, approximately: 40, tolerance: 0.5, label: 'the slide moves the cube 40 cm' }] },
  { scenario: 'CREATE: a root keyed for height only rises without turning', toolName: 'manage_effect', arguments: { action: 'make_vertex_animation', meshPath: MESH, animationPath: LIFT, outputPath: `${DIR}/VAT_Lift` }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.offsetRangeCm.max.2`, approximately: 50, tolerance: 0.5, label: 'up 50 cm' },
    { path: `${R}.offsetRangeCm.max.0`, approximately: 0, tolerance: 0.5, label: 'no turn in x' },
    { path: `${R}.offsetRangeCm.max.1`, approximately: 0, tolerance: 0.5, label: 'no turn in y' }] },
  { scenario: 'VERIFY: the bend as made', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, normalTexture: `${DIR}/VAT_Bend_Normal`, meshPath: `${DIR}/VAT_Bend` }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.frames`, equals: 31, label: 'the mesh addresses every frame' }] },
  { scenario: 'VERIFY: the bend against its animation', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, sourceMeshPath: MESH, animationPath: BEND, frameRate: 30, maxFrames: 64, toleranceCm: 0.5 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.maxDriftCm`, approximately: 0, tolerance: 0.1, label: 'no drift' }] },
  { scenario: 'VERIFY: bounds given with a float bake leave its centimetres as stored', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, sourceMeshPath: MESH, animationPath: BEND, boundsMin: { x: -100, y: -100, z: -100 }, boundsMax: { x: 100, y: 100, z: 100 } }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'still ok' },
    { path: `${R}.maxDriftCm`, approximately: 0, tolerance: 0.1, label: 'not remapped, so no drift' }] },
  { scenario: 'VERIFY: the bend against the slide drifts', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, sourceMeshPath: MESH, animationPath: SLIDE }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'baked_drift' }, label: 'baked_drift' }] },
  { scenario: 'VERIFY: the bend sampled at 60 fps is another layout', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, sourceMeshPath: MESH, animationPath: BEND, frameRate: 60 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.problems`, includesObject: { check: 'layout_mismatch' }, label: 'layout_mismatch' }] },
  { scenario: 'VERIFY: the slide played by the bend\'s mesh is culled', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Slide_Position`, meshPath: `${DIR}/VAT_Bend` }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'bounds_too_small' }, label: 'bounds_too_small' }] },
  { scenario: 'VERIFY: read through the mesh\'s own UVs the lookups miss', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, meshPath: `${DIR}/VAT_Bend`, uvChannel: 0 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.lookupChannel`, equals: 0, label: 'the channel asked' }] },
  { scenario: 'Setup: block compress the slide\'s positions', toolName: 'manage_asset', arguments: { action: 'set_compression_settings', assetPath: `${DIR}/VAT_Slide_Position`, compressionSettings: 'TC_Default' }, expected: 'success' },
  { scenario: 'VERIFY: compressed positions move the vertices', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Slide_Position`, meshPath: `${DIR}/VAT_Slide` }, expected: 'success', assertions: [
    { path: `${R}.problems`, includesObject: { check: 'compressed_texture' }, label: 'compressed_texture' }] },
  { scenario: 'ERROR: verify with nothing to check', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: verify a texture that is not there', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/Nope` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: compare without the source mesh', toolName: 'manage_effect', arguments: { action: 'verify_vertex_animation', positionTexture: `${DIR}/VAT_Bend_Position`, animationPath: BEND }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: bake an animation that is not there', toolName: 'manage_effect', arguments: { action: 'make_vertex_animation', meshPath: MESH, animationPath: `${DIR}/Nope`, outputPath: `${DIR}/VAT_None` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: bake into engine content', toolName: 'manage_effect', arguments: { action: 'make_vertex_animation', meshPath: MESH, animationPath: BEND, outputPath: '/Engine/VAT_None' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the placed bake', toolName: 'control_actor', arguments: { action: 'delete', actorName: 'VAT_Bend' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the bakes', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

runToolTests('vertex-animation', testCases);
