#!/usr/bin/env node
// animation_physics fit_skeleton, solve_skin_weights, audit_skin_weights and assemble_modular_rig on the engine's own
// template characters (Control Rig Modules content): a dog and a biped. The dog's joints are fitted to the medial axis
// of its solid and its skin solved by bounded biharmonic weights (both dry runs), then audited with the
// range-of-motion sweep. Both get a Modular Control Rig built from their own skeletons: the biped's arms whole with
// their fingers on the hand, the dog's legs read as legs from the clavicle and thigh, every connector resolved, every
// module driving its own bones, and the untouched rig holding the reference pose (the biped exactly; the dog to the
// residual of the engine's AnimalSpine spline). Bad inputs and taken output paths are refused with nothing made. Then
// the writes: a fit that would change the engine's skeleton is refused, a fit of the mesh alone is undone in one step,
// and a solve is written.
// (tests/mcp-tools/gameplay/auto-rig.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/AutoRig_${ts}`;
const DOG = `${DIR}/SKM_Dog`;
const BIPED = `${DIR}/SKM_Biped`;
const MESHES = '/ControlRigModules/Modules/Meshes';
// The squared distance of the dog's left calf from where it was read before the writes.
const CALF_MOVED = `(let b (animation_physics.get_skeleton_info :info "bone_transform" :skeletalMeshPath "${DOG}" :boneName "calf_l"))
(let dx (- b.location.x \${captured:calfX}))
(let dy (- b.location.y \${captured:calfY}))
(let dz (- b.location.z \${captured:calfZ}))
(return (+ (* dx dx) (+ (* dy dy) (* dz dz))))`;

const testCases = [
  { scenario: 'Setup: copy the dog template', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${MESHES}/SKM_Doggee_Template`, destinationPath: DOG }, expected: 'success|already exists', timeoutMs: 60000 },
  { scenario: 'Setup: copy the biped template', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${MESHES}/SKM_Biped_Template`, destinationPath: BIPED }, expected: 'success|already exists', timeoutMs: 60000 },
  { scenario: 'FIT: the dog\'s joints onto the medial axis of its solid (dry run)', toolName: 'animation_physics', arguments: { action: 'fit_skeleton', skeletalMeshPath: DOG, dryRun: true }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.fitted', gte: 40, label: 'the joints inside the solid fitted' },
    { path: 'structuredContent.result.written', equals: false, label: 'nothing written' },
    { path: 'structuredContent.result.cells', gte: 1000, label: 'the solid voxelized' },
  ] },
  { scenario: 'SOLVE: bounded biharmonic weights for the dog (dry run)', toolName: 'animation_physics', arguments: { action: 'solve_skin_weights', skeletalMeshPath: DOG, dryRun: true }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.written', equals: false, label: 'nothing written' },
    { path: 'structuredContent.result.unreachedVertices', equals: 0, label: 'every vertex reached through the solid' },
    { path: 'structuredContent.result.admmResidual', lte: 1e-3, label: 'the ADMM solve converged' },
    { path: 'structuredContent.result.mirrorMatched', gte: 1, label: 'the mirror sides matched' },
    { path: 'structuredContent.result.proof.rules.partition.failed', equals: 0, label: 'weights sum to one' },
    { path: 'structuredContent.result.proof.rules.bounds.failed', equals: 0, label: 'weights within 0 and 1' },
    { path: 'structuredContent.result.proof.rules.unweighted.failed', equals: 0, label: 'no vertex left unweighted' },
    { path: 'structuredContent.result.proof.rules.rom_volume.checked', gte: 10, label: 'the range-of-motion sweep ran' },
  ] },
  { scenario: 'AUDIT: the dog\'s shipped skin, with the range-of-motion sweep', toolName: 'animation_physics', arguments: { action: 'audit_skin_weights', skeletalMeshPath: DOG }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.rules.partition.failed', equals: 0, label: 'weights sum to one' },
    { path: 'structuredContent.result.rules.influences.checked', gte: 1000, label: 'influences counted (the template ships up to twelve a vertex)' },
    { path: 'structuredContent.result.rules.rom_folds.checked', gte: 10, label: 'poses swept' },
  ] },
  { scenario: 'ASSEMBLE: a Modular Control Rig for the biped', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: BIPED, outputPath: `${DIR}/CR_Biped` }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.modules.failed', equals: 0, label: 'the root and every chain\'s module built' },
    { path: 'structuredContent.result.proof.rules.connectors.failed', equals: 0, label: 'every required connector resolved' },
    { path: 'structuredContent.result.proof.rules.rest_pose.failed', equals: 0, label: 'the reference pose held exactly' },
    { path: 'structuredContent.result.proof.rules.drive.failed', equals: 0, label: 'every module drives its own bones' },
    { path: 'structuredContent.result.proof.rules.drive.checked', gte: 20, label: 'spine, legs, shoulders, arms, fingers, neck and helpers' },
    { path: 'structuredContent.result.modules', includesObject: { module: 'arm_upperarm_l', kind: 'arm', bones: { length: 3 } }, label: 'the left arm whole (upper arm, forearm, hand), its twist helpers apart' },
    { path: 'structuredContent.result.modules', includesObject: { module: 'finger_index_metacarpal_l', kind: 'finger' }, label: 'a finger of its own' },
  ] },
  { scenario: 'ASSEMBLE: a Modular Control Rig for the dog', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: DOG, outputPath: `${DIR}/CR_Dog` }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.proof.rules.modules.failed', equals: 0, label: 'the root and every chain\'s module built (tail, neck and ears included)' },
    { path: 'structuredContent.result.proof.rules.modules.checked', equals: 10, label: 'nine chains and the root' },
    { path: 'structuredContent.result.proof.rules.connectors.failed', equals: 0, label: 'every required connector resolved' },
    { path: 'structuredContent.result.proof.rules.drive.failed', equals: 0, label: 'every module drives its own bones' },
    { path: 'structuredContent.result.proof.restError', lte: 0.2, label: 'the reference pose held to the spine spline\'s residual' },
    { path: 'structuredContent.result.modules', includesObject: { module: 'hindleg_clavicle_l', kind: 'hindleg' }, label: 'a front leg from the clavicle' },
    { path: 'structuredContent.result.modules', includesObject: { module: 'hindleg_thigh_r', kind: 'hindleg' }, label: 'a hind leg from the thigh' },
  ] },
  { scenario: 'FIT: four leg joints only, held to 3 cm, mirror sides free (dry run)', toolName: 'animation_physics', arguments: { action: 'fit_skeleton', skeletalMeshPath: DOG, dryRun: true, resolution: 64, bones: ['thigh_l', 'thigh_r', 'calf_l', 'calf_r'], maxMove: 3, maxSectionRatio: 4, symmetric: false, updateSkeleton: false }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.fitted', lte: 4, label: 'only the joints named' },
    { path: 'structuredContent.result.maxMoved', lte: 3, label: 'no joint moved past maxMove' },
    { path: 'structuredContent.result.written', equals: false, label: 'nothing written' },
  ] },
  { scenario: 'SOLVE: four influences, the ear tips excluded, mirror off, judged against the shipped skin (dry run)', toolName: 'animation_physics', arguments: { action: 'solve_skin_weights', skeletalMeshPath: DOG, dryRun: true, resolution: 48, maxInfluences: 4, maxIterations: 800, symmetric: false, excludeBones: ['ear_04_l', 'ear_04_r'], againstPrevious: true, audit: true }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.handles', notIncludes: 'ear_04_l', label: 'an excluded bone gets no weight function' },
    { path: 'structuredContent.result.written', equals: false, label: 'nothing written' },
    { path: 'structuredContent.result.proof.rules.partition.failed', equals: 0, label: 'weights sum to one' },
    { path: 'structuredContent.result.proof.rules.influences.failed', equals: 0, label: 'at most four influences a vertex' },
  ] },
  { scenario: 'AUDIT: uniform bends of four limb bones, every limit given', toolName: 'animation_physics', arguments: { action: 'audit_skin_weights', skeletalMeshPath: DOG, maxInfluences: 12, sweep: true, range: 'uniform', bendDeg: 60, twistDeg: 30, maxVolumeChange: 0.6, maxFoldShare: 0.05, maxStretch: 3, maxTornShare: 0.05, maxNewIntersections: 200, selfIntersections: false, sweepBones: ['calf_l', 'calf_r', 'lowerarm_l', 'lowerarm_r'], maxLeakShare: 0.05, symmetryTolerance: 0.05 }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.range', equals: 'uniform', label: 'bent uniformly' },
    { path: 'structuredContent.result.rules.influences.failed', equals: 0, label: 'the template ships at most twelve influences' },
    { path: 'structuredContent.result.rules.rom_folds.checked', lte: 4, label: 'only the bones named swept' },
    { path: 'structuredContent.result.rules.rom_folds.checked', gte: 1, label: 'and they were' },
  ] },
  { scenario: 'ERROR: an audit of a skin weight profile the mesh does not have', toolName: 'animation_physics', arguments: { action: 'audit_skin_weights', skeletalMeshPath: DOG, profile: 'NoSuchProfile' }, expected: 'error|PROFILE_NOT_FOUND', awaitTask: true, timeoutMs: 300000 },
  { scenario: 'ASSEMBLE: the dog with its left axis given and a spine setting from the request', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: DOG, outputPath: `${DIR}/CR_Dog_Settings`, leftAxis: [1, 0, 0], moduleSettings: { animalspine: { Debug: false } }, save: false }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.modules.0.leftAxisSet', equals: true, label: 'the root took the left axis given' },
    { path: 'structuredContent.result.modules.1.settingsApplied.0.set', equals: true, label: 'the spine took the setting asked' },
    { path: 'structuredContent.result.proof.rules.connectors.failed', equals: 0, label: 'every required connector resolved' },
    { path: 'structuredContent.result.saved', equals: false, label: 'not saved' },
  ] },
  { scenario: 'READ: the biped\'s rig was made at outputPath itself, nothing beside the mesh', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/SKM_Biped_CtrlRig` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'no rig at the engine\'s default place for a mesh\'s rig' },
  ] },
  { scenario: 'ERROR: a rig over the biped\'s saved one', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: BIPED, outputPath: `${DIR}/CR_Biped` }, expected: 'error|ASSET_ALREADY_EXISTS' },
  { scenario: 'ERROR: a rig over the dog\'s unsaved one', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: DOG, outputPath: `${DIR}/CR_Dog_Settings` }, expected: 'error|ASSET_ALREADY_EXISTS' },
  { scenario: 'ERROR: a rig outside /Game', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: BIPED, outputPath: `/Engine/MCPTest_${ts}/CR_Biped` }, expected: 'error|INVALID_PATH' },
  { scenario: 'READ: nothing was made outside /Game', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `/Engine/MCPTest_${ts}/CR_Biped` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.exists', equals: false, label: 'nothing created' },
  ] },
  { scenario: 'ERROR: a rig for a mesh that is not there', toolName: 'animation_physics', arguments: { action: 'assemble_modular_rig', skeletalMeshPath: `${DIR}/Missing`, outputPath: `${DIR}/CR_Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: weights for a mesh that is not there', toolName: 'animation_physics', arguments: { action: 'solve_skin_weights', skeletalMeshPath: `${DIR}/Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  // Writes. The dog copy keeps the template's skeleton, which is engine content: a fit that would update it is refused
  // before anything changes, and a fit of the mesh alone is one undo step that puts every joint back.
  { scenario: 'READ: where the dog\'s left calf sits before any write', toolName: 'animation_physics', arguments: { action: 'get_skeleton_info', info: 'bone_transform', skeletalMeshPath: DOG, boneName: 'calf_l' }, expected: 'success', captureResult: [
    { key: 'calfX', fromField: 'result.location.x' }, { key: 'calfY', fromField: 'result.location.y' }, { key: 'calfZ', fromField: 'result.location.z' },
  ] },
  { scenario: 'ERROR: a fit that would update the engine\'s skeleton', toolName: 'animation_physics', arguments: { action: 'fit_skeleton', skeletalMeshPath: DOG, resolution: 64, save: false }, expected: 'error|ENGINE_CONTENT', awaitTask: true, timeoutMs: 300000 },
  { scenario: 'FIT: the left leg of the mesh alone, written in one undo step', toolName: 'animation_physics', arguments: { action: 'fit_skeleton', skeletalMeshPath: DOG, resolution: 64, bones: ['thigh_l', 'calf_l'], maxMove: 3, maxSectionRatio: 4, symmetric: false, updateSkeleton: false, save: false }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.written', equals: true, label: 'the reference pose rewritten' },
    { path: 'structuredContent.result.maxMoved', lte: 3, label: 'no joint moved past maxMove' },
    { path: 'structuredContent.result.skeletonUpdated', equals: false, label: 'the skeleton left alone' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
    { path: 'structuredContent.result.saved', equals: false, label: 'not saved' },
  ] },
  { scenario: 'UNDO: undo takes the fit back', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [{ path: 'structuredContent.result.transaction', equals: 'Fit Skeleton', label: 'the fit\'s step' }] },
  { scenario: 'READ: the left calf is back where it was, after the refusal and the undo', toolName: 'system_control', arguments: { action: 'run_script', script: CALF_MOVED }, expected: 'success', assertions: [
    { path: 'structuredContent.result.returned', lte: 1e-6, label: 'the squared distance from where it was' },
  ] },
  { scenario: 'SOLVE: written, render-only morph targets allowed to go', toolName: 'animation_physics', arguments: { action: 'solve_skin_weights', skeletalMeshPath: DOG, resolution: 32, dropRenderOnlyMorphs: true, audit: false, save: false }, expected: 'success', awaitTask: true, timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.written', equals: true, label: 'the weights written' },
    { path: 'structuredContent.result.morphTargetsDropped', exists: true, label: 'the morph targets the rebuild removed are named' },
    { path: 'structuredContent.result.saved', equals: false, label: 'not saved' },
  ] },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success', timeoutMs: 60000 },
];

runToolTests('auto-rig', testCases);
