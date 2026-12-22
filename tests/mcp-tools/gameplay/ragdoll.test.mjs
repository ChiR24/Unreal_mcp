#!/usr/bin/env node
// animation_physics compile_ragdoll and prove_ragdoll. The engine's dog template (Control Rig Modules content) and its
// tutorial human are compiled from their own skin: capsules fitted to the vertices each bone moves, Dempster masses,
// anatomical joint ranges, three physical animation profiles, then proved in a headless Chaos scene at 60 Hz through
// five scenarios, with the solver iterations that relax a joint error along each body tree's longest chain. Both pass
// every rule. The engine's own generated physics asset for the dog is the negative control: its knees bend past their
// extension. The biped template has no skin to fit and is refused. At 70 kg with no ratio clamped, each thigh, left and
// right, holds Dempster's whole thigh fraction, a tenth of the body, read back from the written physics asset.
// (tests/mcp-tools/gameplay/ragdoll.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Ragdoll_${ts}`;
const DOG = `${DIR}/SKM_Dog`;
const BIPED = `${DIR}/SKM_Biped`;
const HUMAN = '/Engine/Tutorial/SubEditors/TutorialAssets/Character/TutorialTPP';
const MESHES = '/ControlRigModules/Modules/Meshes';

const testCases = [
  { scenario: 'Setup: copy the dog template', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${MESHES}/SKM_Doggee_Template`, destinationPath: DOG }, expected: 'success|already exists', timeoutMs: 60000 },
  { scenario: 'Setup: copy the biped template', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${MESHES}/SKM_Biped_Template`, destinationPath: BIPED }, expected: 'success|already exists', timeoutMs: 60000 },
  { scenario: 'COMPILE: the dog\'s ragdoll from its skin, proved', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: DOG, outputPath: `${DIR}/PA_Dog` }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.quadruped', equals: true, label: 'read as four-legged' },
    { path: 'structuredContent.result.bodies', minLength: 30, label: 'a body for each classed bone, toes included (it stands on them)' },
    { path: 'structuredContent.result.profiles', length: 3, label: 'CombatStiff, HitReactMedium, LimpRagdoll' },
    { path: 'structuredContent.result.getUp.rows', length: 4, label: 'the get-up table' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.interpenetration.failed', equals: 0, label: 'nothing overlaps at rest' },
    { path: 'structuredContent.result.proof.rules.rest_limits.failed', equals: 0, label: 'the reference pose inside every joint\'s limits' },
    { path: 'structuredContent.result.proof.rules.explosion.failed', equals: 0, label: 'no NaN, no energy gained' },
    { path: 'structuredContent.result.proof.rules.detachment.failed', equals: 0, label: 'no joint pulled apart' },
    { path: 'structuredContent.result.proof.rules.inverted_hinges.failed', equals: 0, label: 'no knee or elbow past its extension' },
    { path: 'structuredContent.result.proof.rules.getup.failed', equals: 0, label: 'no get-up trap' },
  ] },
  { scenario: 'COMPILE: the human\'s ragdoll from its skin, proved', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: HUMAN, outputPath: `${DIR}/PA_Human` }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.quadruped', equals: false, label: 'read as a biped' },
    { path: 'structuredContent.result.bodies', length: 20, label: 'pelvis, three spine, neck, head, two clavicles, two arms of three, two legs of three' },
    { path: 'structuredContent.result.totalMass', gte: 60, label: 'its volume at water\'s density' },
    { path: 'structuredContent.result.proof.rules.interpenetration.failed', equals: 0, label: 'nothing overlaps at rest' },
    { path: 'structuredContent.result.proof.rules.rest_limits.failed', equals: 0, label: 'the reference pose inside every joint\'s limits' },
    { path: 'structuredContent.result.proof.rules.explosion.failed', equals: 0, label: 'no NaN, no energy gained' },
    { path: 'structuredContent.result.proof.rules.inverted_hinges.failed', equals: 0, label: 'no knee or elbow past its extension' },
    { path: 'structuredContent.result.proof.rules.accordion.failed', equals: 0, label: 'no chain folded' },
    { path: 'structuredContent.result.proof.rules.getup.failed', equals: 0, label: 'every side lie rolls to the front' },
    { path: 'structuredContent.result.proof.rules.detachment.failed', equals: 0, label: 'no joint pulled apart, the three-metre fall too' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.positionIterations', gte: 8, label: 'the iterations to set on its component' },
  ] },
  { scenario: 'COMPILE: the human at 75 kg with fingers and toes, 0.5 cm apart, not proved', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: HUMAN, outputPath: `${DIR}/PA_Human_Settings`, totalMass: 75, maxMassRatio: 8, fingers: true, toes: true, clearance: 0.5, prove: false, save: false }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.totalMass', approximately: 75, tolerance: 0.01, label: 'the mass asked' },
    { path: 'structuredContent.result.bodies', minLength: 22, label: 'the toes have bodies of their own' },
    { path: 'structuredContent.result.saved', equals: false, label: 'not saved' },
  ] },
  { scenario: 'COMPILE: the human at 70 kg, no parent/child ratio clamped, not proved', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: HUMAN, outputPath: `${DIR}/PA_Human_Dempster`, totalMass: 70, maxMassRatio: 100, prove: false }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.totalMass', approximately: 70, tolerance: 0.01, label: 'the mass asked' },
  ] },
  { scenario: 'READ: each thigh holds a whole Dempster thigh, a tenth of the body, on either side', toolName: 'animation_physics', arguments: { action: 'list_physics_bodies', physicsAssetPath: `${DIR}/PA_Human_Dempster` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.bodyDetails', includesObject: { boneName: 'thigh_l', mass: 7 }, label: 'the left thigh 7 kg' },
    { path: 'structuredContent.result.bodyDetails', includesObject: { boneName: 'thigh_r', mass: 7 }, label: 'the right thigh 7 kg, its mirror' },
  ] },
  { scenario: 'PROVE: the human\'s ragdoll under looser limits, a softer hit and sixteen solver passes', toolName: 'animation_physics', arguments: { action: 'prove_ragdoll', skeletalMeshPath: HUMAN, physicsAssetPath: `${DIR}/PA_Human`, hitSpeed: 200, seconds: 2, maxPenetration: 0.5, maxEnergyRatio: 4, maxDetachment: 3, hingeTolerance: 8, positionIterations: 16 }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.rules.explosion.failed', equals: 0, label: 'no energy gained' },
  ] },
  { scenario: 'Setup: the engine\'s own physics asset for the dog', toolName: 'animation_physics', arguments: { action: 'create_physics_asset', skeletalMeshPath: DOG, path: `${DIR}/Engine`, save: true }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'PROVE: the engine\'s physics asset bends the dog\'s knees past their extension', toolName: 'animation_physics', arguments: { action: 'prove_ragdoll', skeletalMeshPath: DOG, physicsAssetPath: `${DIR}/Engine/SKM_Dog_PhysicsAsset` }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'refuted' },
    { path: 'structuredContent.result.rules.inverted_hinges.failed', gte: 1, label: 'a hinge bent past its extension' },
  ] },
  { scenario: 'ERROR: the biped template has no skin to fit', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: BIPED, outputPath: `${DIR}/PA_Biped` }, expected: 'error|NO_SKIN', awaitTask: true, timeoutMs: 300000 },
  { scenario: 'ERROR: a ragdoll for a mesh that is not there', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: `${DIR}/Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: a proof of a physics asset that is not there', toolName: 'animation_physics', arguments: { action: 'prove_ragdoll', skeletalMeshPath: DOG, physicsAssetPath: `${DIR}/PA_Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success', timeoutMs: 60000 },
];

runToolTests('ragdoll', testCases);
