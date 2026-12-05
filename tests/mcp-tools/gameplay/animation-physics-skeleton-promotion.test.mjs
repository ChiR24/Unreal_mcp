#!/usr/bin/env node
/**
 * animation_physics skeleton-promotion suite.
 *
 * Covers the eleven skeleton routes promoted from the hidden native dispatch
 * map (Private/Domains/Skeleton/McpSkeletonHandlers.cpp) onto
 * the canonical animation_physics surface.
 *
 * Every optional parameter each promoted record declares is referenced by at
 * least one case here: the parameter audit runs with --optional-strict, so a
 * declared optional that no case passes fails the gate. Where a handler accepts
 * either of two asset paths, both arms are exercised rather than one.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/SkeletonPromotion';
const ts = Date.now();
const SKELETON_PATH = `${TEST_FOLDER}/SK_Promo_${ts}`;
const PHYSICS_ASSET_PATH = `${TEST_FOLDER}/PA_Promo_${ts}`;
const MESH_PATH = '/Engine/EngineMeshes/SkeletalCube.SkeletalCube';
const SOCKET_NAME = 'PromoSocket';
const ROOT_BONE = 'Root';
// SkeletalCube's two bones; the physics asset gets a body on each (bodyForAll: Bone02 is shorter than minBoneSize).
const MESH_BONE = 'Bone01';
const MESH_CHILD_BONE = 'Bone02';
const MORPH_ACTOR = `PromoMorphActor_${ts}`;

const skel = (action, extra = {}) => ({ action, skeletonPath: SKELETON_PATH, ...extra });
const phys = (action, extra = {}) => ({ action, physicsAssetPath: PHYSICS_ASSET_PATH, ...extra });

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: create test folder', toolName: 'manage_asset', arguments: { action: 'create_folder', path: TEST_FOLDER }, expected: 'success|already exists' },
  { scenario: 'Setup: create test skeleton', toolName: 'animation_physics', arguments: { action: 'create_skeleton', path: SKELETON_PATH, rootBoneName: ROOT_BONE, save: true }, expected: 'success|already exists' },
  { scenario: 'Setup: create physics asset', toolName: 'animation_physics', arguments: { action: 'create_physics_asset', outputPath: PHYSICS_ASSET_PATH, skeletalMeshPath: MESH_PATH, bodyForAll: true, save: true }, expected: 'success|already exists|not found' },
  // set_morph_target_value below names this actor; without spawning it the case
  // could only ever answer not-found, never reaching the live-actor path it claims.
  { scenario: 'Setup: spawn morph target actor', toolName: 'control_actor', arguments: { action: 'spawn_actor', classPath: '/Script/Engine.SkeletalMeshActor', meshPath: MESH_PATH, actorName: MORPH_ACTOR, location: { x: 0, y: 0, z: 100 } }, expected: 'success|already exists' },

  // === SOCKETS (alias spellings of create_socket / configure_socket) ===
  { scenario: 'SOCKET: add_socket with full transform', toolName: 'animation_physics', arguments: skel('add_socket', { socketName: SOCKET_NAME, attachBoneName: ROOT_BONE, relativeLocation: [1, 2, 3], relativeRotation: [0, 0, 0], relativeScale: [1, 1, 1], save: true }), expected: 'success|already exists', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'SOCKET: add_socket with required fields only', toolName: 'animation_physics', arguments: skel('add_socket', { socketName: `${SOCKET_NAME}_Min`, attachBoneName: ROOT_BONE }), expected: 'success|already exists' },
  { scenario: 'SOCKET: modify_socket retargets the offset', toolName: 'animation_physics', arguments: skel('modify_socket', { socketName: SOCKET_NAME, attachBoneName: ROOT_BONE, relativeLocation: [4, 5, 6], relativeRotation: [0, 90, 0], relativeScale: [2, 2, 2], save: true }), expected: 'success|not found', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  // A call naming nothing to change saved the skeleton and answered "configured".
  { scenario: 'ERROR: modify_socket with nothing to change', toolName: 'animation_physics', arguments: skel('modify_socket', { socketName: SOCKET_NAME, save: false }), expected: 'error|INVALID_ARGUMENT' },

  // === PHYSICS ASSET ===
  { scenario: 'PHYSICS: set_physics_asset via skeletalMeshPath', toolName: 'animation_physics', arguments: phys('set_physics_asset', { skeletalMeshPath: MESH_PATH, save: true }), expected: 'success|not found' },
  { scenario: 'PHYSICS: set_physics_asset via meshPath alias', toolName: 'animation_physics', arguments: phys('set_physics_asset', { meshPath: MESH_PATH }), expected: 'success|not found' },
  { scenario: 'PHYSICS: modify_physics_body sets mass and damping', toolName: 'animation_physics', arguments: phys('modify_physics_body', { boneName: MESH_BONE, mass: 5, linearDamping: 0.25, angularDamping: 0.1, collisionEnabled: true, simulatePhysics: false, save: true }), expected: 'success|not found', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'PHYSICS: set_physics_constraint joints two bodies', toolName: 'animation_physics', arguments: phys('set_physics_constraint', { bodyA: MESH_BONE, bodyB: MESH_CHILD_BONE, constraintName: 'PromoSpine', limits: { twistLimitAngle: 20, twistMotion: 'Limited' }, save: true }), expected: 'success|not found', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'PHYSICS: list_physics_bodies via skeletalMeshPath', toolName: 'animation_physics', arguments: { action: 'list_physics_bodies', skeletalMeshPath: MESH_PATH }, expected: 'success|not found' },
  { scenario: 'PHYSICS: remove_physics_body drops one body', toolName: 'animation_physics', arguments: phys('remove_physics_body', { boneName: MESH_CHILD_BONE, save: true }), expected: 'success|not found', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'PHYSICS: get_physics_asset_info by asset path', toolName: 'animation_physics', arguments: phys('get_physics_asset_info'), expected: 'success|not found' },
  { scenario: 'PHYSICS: get_physics_asset_info by mesh path', toolName: 'animation_physics', arguments: { action: 'get_physics_asset_info', skeletalMeshPath: MESH_PATH }, expected: 'success|not found' },

  // === MORPH TARGETS ===
  { scenario: 'MORPH: list_morph_targets via skeletalMeshPath', toolName: 'animation_physics', arguments: { action: 'list_morph_targets', skeletalMeshPath: MESH_PATH }, expected: 'success|not found' },
  { scenario: 'MORPH: list_morph_targets via meshPath alias', toolName: 'animation_physics', arguments: { action: 'list_morph_targets', meshPath: MESH_PATH }, expected: 'success|not found' },
  { scenario: 'MORPH: set_morph_target_value on a live actor', toolName: 'animation_physics', arguments: { action: 'set_morph_target_value', actorName: MORPH_ACTOR, morphTargetName: 'Smile', value: 0.5 }, expected: 'success|not found' },

  // === BONES ===
  { scenario: 'BONE: get_bone_transform via skeletonPath', toolName: 'animation_physics', arguments: skel('get_bone_transform', { boneName: ROOT_BONE }), expected: 'success|not found' },
  { scenario: 'BONE: get_bone_transform via skeletalMeshPath', toolName: 'animation_physics', arguments: { action: 'get_bone_transform', skeletalMeshPath: MESH_PATH, boneName: MESH_BONE }, expected: 'success|not found' },
  { scenario: 'BONE: list_bones via skeletalMeshPath', toolName: 'animation_physics', arguments: { action: 'list_bones', skeletalMeshPath: MESH_PATH }, expected: 'success|not found' },
  { scenario: 'BONE: list_virtual_bones via skeletonPath', toolName: 'animation_physics', arguments: skel('list_virtual_bones'), expected: 'success|not found' },
  { scenario: 'BONE: list_virtual_bones via skeletalMeshPath', toolName: 'animation_physics', arguments: { action: 'list_virtual_bones', skeletalMeshPath: MESH_PATH }, expected: 'success|not found' },

  // === SOCKET REMOVAL (last: it consumes the socket the cases above rely on) ===
  { scenario: 'SOCKET: remove_socket via skeletonPath', toolName: 'animation_physics', arguments: skel('remove_socket', { socketName: SOCKET_NAME }), expected: 'success|not found', assertions: [{ path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' }] },
  { scenario: 'SOCKET: remove_socket via skeletalMeshPath', toolName: 'animation_physics', arguments: { action: 'remove_socket', skeletalMeshPath: MESH_PATH, socketName: SOCKET_NAME }, expected: 'success|not found' },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete morph target actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: MORPH_ACTOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete test folder', toolName: 'manage_asset', arguments: { action: 'delete', path: TEST_FOLDER, force: true }, expected: 'success|not found', timeoutMs: 30000 },
];

runToolTests('animation-physics-skeleton-promotion', testCases);
