#!/usr/bin/env node
// animation_physics compile_physics_animation. The tutorial human's ragdoll is compiled from its skin (three critically
// damped profiles at nine tenths of the 60 Hz Jury bound), then its idle and walk are played through the engine's
// physical animation component with the pelvis kept to the clip and every body below it driven: hit from the front on
// the chest, and twice on a stiff profile, each bake recovers inside the settling time its drives promise and is written
// back exactly. At a 30 Hz step the stiff profile's drives are past the bound: unclamped the jury rule refutes it, and
// clamped they are pulled to nine tenths of the bound. A bake at 100 Hz from the 30 fps idle is written at 100 Hz over
// the seconds asked, not stretched at the clip's own rate; a bake over its own output replaces it. A hit on the kept
// pelvis, an 80 s clip past the key cap and a looping clip whose root travels are refused before any simulation.
// A kick keyed by hand that turns the left knee, a hinge, 10 degrees off its bend widens the knee's written limits
// until every key of the kick is inside them.
// (tests/mcp-tools/gameplay/physics-animation.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/PhysAnim_${ts}`;
const TUTORIAL = '/Engine/Tutorial/SubEditors/TutorialAssets/Character';
const HUMAN = `${TUTORIAL}/TutorialTPP`;
const WALK = `${TUTORIAL}/Tutorial_Walk_Fwd`;
const IDLE = `${TUTORIAL}/Tutorial_Idle`;
const PA = `${DIR}/PA_Human`;
const SKELETON = `${TUTORIAL}/TutorialTPP_Skeleton`;

const baked = (label) => [
  { path: 'structuredContent.result.verdict', equals: 'pass', label },
  { path: 'structuredContent.result.rules.jury.pass', equals: true, label: 'every drive inside the Jury bound' },
  { path: 'structuredContent.result.rules.stable.pass', equals: true, label: 'no blow-up' },
  { path: 'structuredContent.result.rules.limits.pass', equals: true, label: 'no joint driven past its limits' },
  { path: 'structuredContent.result.rules.recovery.pass', equals: true, label: 'every hit recovered from in time' },
  { path: 'structuredContent.result.rules.written.pass', equals: true, label: 'the baked clip is the simulated pose' },
  { path: 'structuredContent.result.driven', gte: 10, label: 'the bodies below the pelvis driven' },
];

const testCases = [
  { scenario: 'Setup: the human\'s ragdoll from its skin, its limits admitting the idle and the walk', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: HUMAN, outputPath: PA, animationPaths: [IDLE, WALK], clipMargin: 5, prove: false }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.driveScale.angularStiffness', gte: 1, label: 'the engine\'s drive scale read' },
    { path: 'structuredContent.result.clips', equals: 2, label: 'both clips read' },
    { path: 'structuredContent.result.clipLimits', minLength: 1, label: 'the reference-pose ranges widened where the clips leave them' },
  ] },
  { scenario: 'Setup: a kick keyed by hand, the left knee bent 40 degrees and turned 10 off its bend at the strike', toolName: 'animation_physics', arguments: { action: 'create_procedural_anim', name: 'Kick', path: DIR, skeletonPath: SKELETON, boneTracks: [{ boneName: 'calf_l', frames: [{ frame: 0, rotationDelta: { yaw: 0 } }, { frame: 15, rotationDelta: { yaw: 40, pitch: 10 } }, { frame: 30, rotationDelta: { yaw: 0 } }] }], numFrames: 30, frameRate: 30 }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'COMPILE: the knee, a hinge, widened where the kick turns it off its bend, so the ragdoll can follow the kick', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: HUMAN, outputPath: `${PA}_Kick`, animationPaths: [`${DIR}/Kick`], clipMargin: 2, prove: false, save: false }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.clipLimits', includesObject: { bone: 'calf_l', pastAfter: 0 }, label: 'the left knee widened until every key of the kick is inside its written limits' },
  ] },
  { scenario: 'Setup: the same ragdoll from the reference pose alone', toolName: 'animation_physics', arguments: { action: 'compile_ragdoll', skeletalMeshPath: HUMAN, outputPath: `${PA}_RefPose`, prove: false }, expected: 'success', awaitTask: true, timeoutMs: 900000 },
  { scenario: 'REFUTE: on reference-pose limits the idle\'s hands sit past their wrists and the bake cannot follow', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: `${PA}_RefPose`, seconds: 2, maxTracking: 10, outputPath: `${DIR}/Idle_RefPose`, save: false }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'refuted' },
    { path: 'structuredContent.result.rules.tracking.pass', equals: false, label: 'held off the clip by the limits' },
  ] },
  { scenario: 'BAKE: the idle hit on the chest from the front', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, seconds: 2, outputPath: `${DIR}/Idle_Physics` }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...baked('the idle baked with a hit'),
    { path: 'structuredContent.result.keepBone', equals: 'pelvis', label: 'the pelvis kept to the clip' },
    { path: 'structuredContent.result.clamped', equals: 0, label: 'the compiled profile already inside the bound' },
    { path: 'structuredContent.result.hits.0.moved', equals: true, label: 'the hit moved the body' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' },
    { path: 'structuredContent.result.replaced', equals: false, label: 'nothing there to replace' },
    { path: 'structuredContent.result.rules.tracking.pass', equals: true, label: 'the idle followed' },
  ] },
  { scenario: 'BAKE AGAIN: the idle baked again over its own output replaces it', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, seconds: 2, outputPath: `${DIR}/Idle_Physics` }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...baked('the idle baked again'),
    { path: 'structuredContent.result.animationPath', includes: `${DIR}/Idle_Physics`, label: 'written where the first bake was' },
    { path: 'structuredContent.result.replaced', equals: true, label: 'the first bake replaced' },
  ] },
  { scenario: 'BAKE: the 30 fps idle at 100 Hz, neither a multiple nor a factor of its rate, keeps the seconds asked', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, rate: 100, seconds: 1.5, outputPath: `${DIR}/Idle_100Hz`, save: false }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.rate', equals: 100, label: 'stepped at 100 Hz' },
    { path: 'structuredContent.result.keys', equals: 151, label: '1.5 s of keys' },
    { path: 'structuredContent.result.seconds', approximately: 1.5, tolerance: 0.001, label: 'the written clip 1.5 s long, not its keys played at 30 fps' },
    { path: 'structuredContent.result.rules.written.pass', equals: true, label: 'the baked clip is the simulated pose' },
  ] },
  { scenario: 'ERROR: an output path the physics asset holds is refused, and the physics asset kept', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, seconds: 2, outputPath: PA }, expected: 'error|ASSET_EXISTS', awaitTask: true, timeoutMs: 600000 },
  { scenario: 'ERROR: the clip itself as the output path is refused', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: `${DIR}/Idle_Physics`, physicsAssetPath: PA, seconds: 2, outputPath: `${DIR}/Idle_Physics` }, expected: 'error|INVALID_ARGUMENT', awaitTask: true, timeoutMs: 600000 },
  { scenario: 'BAKE: the idle at twice the profile\'s strength', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, seconds: 2, strength: 2, maxTracking: 10, trace: true, outputPath: `${DIR}/Idle_Strong`, save: false }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...baked('the idle baked on stronger drives'),
    { path: 'structuredContent.result.rules.tracking.pass', equals: true, label: 'within 10 degrees RMS of the clip' },
  ] },
  { scenario: 'BAKE: the walk on the stiff profile at 120 Hz, hit twice, with every limit named', toolName: 'animation_physics', arguments: {
    action: 'compile_physics_animation', animationPath: WALK, skeletalMeshPath: HUMAN, physicsAssetPath: PA, profile: 'CombatStiff', keepBone: 'pelvis', rate: 120,
    hits: [{ bone: 'hand_r', from: [1, 0, 0], speed: 400, time: 0.2 }, { bone: 'spine_03', from: [0, -1, 0], speed: 200, time: 0.6 }],
    floor: false, positionIterations: 16, maxEnergyRatio: 5, limitTolerance: 8, recoveryTolerance: 4, recoveryFactor: 4, maxTracking: 30,
    outputPath: `${DIR}/Walk_Stiff`, save: false,
  }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...baked('the walk baked with two hits'),
    { path: 'structuredContent.result.rate', equals: 120, label: 'stepped at 120 Hz' },
    { path: 'structuredContent.result.hits', length: 2, label: 'both hits landed' },
    { path: 'structuredContent.result.rules.tracking.pass', equals: true, label: 'the walk followed within 30 degrees RMS' },
  ] },
  { scenario: 'REFUTE: the stiff profile at a 30 Hz step, unclamped, is past the Jury bound', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, profile: 'CombatStiff', rate: 30, clamp: false, seconds: 1.5, outputPath: `${DIR}/Idle_Unclamped` }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'refuted' },
    { path: 'structuredContent.result.rules.jury.pass', equals: false, label: 'the drives past the bound' },
    { path: 'structuredContent.result.rules.jury.value', gte: 1.01, label: 'wn dt over the bound above one' },
  ] },
  { scenario: 'CLAMP: the same drives pulled inside the bound', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, profile: 'CombatStiff', rate: 30, seconds: 1.5, outputPath: `${DIR}/Idle_Clamped` }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.rules.jury.pass', equals: true, label: 'inside the bound' },
    { path: 'structuredContent.result.clamped', gte: 10, label: 'the drives pulled to nine tenths of it' },
    { path: 'structuredContent.result.drives.0.clamped', equals: true, label: 'a drive marked clamped' },
  ] },
  { scenario: 'ERROR: a profile the physics asset does not have', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, profile: 'NoSuchProfile' }, expected: 'error|PROFILE_NOT_FOUND', timeoutMs: 120000 },
  { scenario: 'ERROR: a hit on the kept pelvis, which follows the clip and would move nothing', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, hits: [{ bone: 'pelvis' }] }, expected: 'error|BODY_NOT_SIMULATED', timeoutMs: 120000 },
  { scenario: 'Setup: an 80 s clip on the human\'s skeleton', toolName: 'animation_physics', arguments: { action: 'create_animation_sequence', name: 'Long', path: DIR, skeletonPath: SKELETON, numFrames: 2400, frameRate: 30 }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'ERROR: 80 s at 60 Hz is past the key cap, refused before the simulation', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: `${DIR}/Long`, skeletalMeshPath: HUMAN, physicsAssetPath: PA }, expected: 'error|TOO_MANY_KEYS', timeoutMs: 120000 },
  { scenario: 'Setup: a one-second clip whose root travels a metre', toolName: 'animation_physics', arguments: { action: 'create_procedural_anim', name: 'Travel', path: DIR, skeletonPath: SKELETON, boneTracks: [{ boneName: 'root', frames: [{ frame: 0, location: { x: 0, y: 0, z: 0 } }, { frame: 30, location: { x: 0, y: 100, z: 0 } }] }], numFrames: 30, frameRate: 30 }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'Setup: it loops', toolName: 'inspect', arguments: { action: 'set_property', objectPath: `${DIR}/Travel.Travel`, propertyName: 'bLoop', value: true }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'ERROR: baked past its end, the looping root would jump back', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: `${DIR}/Travel`, skeletalMeshPath: HUMAN, physicsAssetPath: PA, seconds: 2 }, expected: 'error|ROOT_MOTION_LOOP', timeoutMs: 120000 },
  { scenario: 'ERROR: a hit on a bone with no body', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: IDLE, physicsAssetPath: PA, hits: [{ bone: 'no_such_bone' }] }, expected: 'error|BONE_NOT_FOUND', timeoutMs: 120000 },
  { scenario: 'ERROR: a clip that is not there', toolName: 'animation_physics', arguments: { action: 'compile_physics_animation', animationPath: `${DIR}/Missing` }, expected: 'error|ASSET_NOT_FOUND', timeoutMs: 60000 },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success', timeoutMs: 60000 },
];

runToolTests('physics-animation', testCases);
