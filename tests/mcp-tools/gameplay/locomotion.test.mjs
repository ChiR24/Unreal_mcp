#!/usr/bin/env node
// animation_physics audit_locomotion and compile_foot_lock on the engine's tutorial walk (an in-place clip). The oracle
// fits the capsule's velocity from the planted feet (190 cm/s forward) and finds the source skating; the tutorial blend
// space places the walk at 125 cm/s, so its feet slide 65 cm/s wherever it plays; a walk and an idle leave seven of the
// walk ring's eight directions open. The foot lock then holds every plant, on flat ground, turning (banked into the
// turn), on a slope and on stairs up and down, solved by the engine's Full Body IK, and the oracle proves each written
// clip: no planted sample skates, every held point within 1 cm of its target and on its ground.
// A clip made for a hill and read on flat ground plants no foot: it fails, told apart from skating, with the reason.
// Each written clip reads back as solved; one keyed at 100 Hz from the 30 fps walk keeps the walk's length instead of
// playing its keys at 30 fps; a second lock over the first replaces its clip and IK Rig; an 80 s clip is past the cap.
// (tests/mcp-tools/gameplay/locomotion.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Locomotion_${ts}`;
const TUTORIAL = '/Engine/Tutorial/SubEditors/TutorialAssets/Character';
const WALK = `${TUTORIAL}/Tutorial_Walk_Fwd`;
const IDLE = `${TUTORIAL}/Tutorial_Idle`;
const HUMAN = `${TUTORIAL}/TutorialTPP`;

const proved = (label) => [
  { path: 'structuredContent.result.verdict', equals: 'pass', label },
  { path: 'structuredContent.result.skateBefore', gte: 1, label: 'the source skates' },
  { path: 'structuredContent.result.skateAfter', equals: 0, label: 'no planted sample skates in the written clip' },
  { path: 'structuredContent.result.rules.reach.pass', equals: true, label: 'every held point within 1 cm of its target' },
  { path: 'structuredContent.result.rules.ground.pass', equals: true, label: 'planted points on their ground' },
  { path: 'structuredContent.result.saved', equals: true, label: 'the sequence and its IK Rig saved' },
  { path: 'structuredContent.result.rules.written.pass', equals: true, label: 'the written clip read back at its keys is the solve' },
];

const testCases = [
  { scenario: 'AUDIT: the tutorial walk skates in place', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPath: WALK }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'refuted' },
    { path: 'structuredContent.result.rules.skate.failed', equals: 1, label: 'its planted feet slide' },
    { path: 'structuredContent.result.feetFrom', equals: 'anatomy', label: 'the feet read from the mesh\'s legs' },
    { path: 'structuredContent.result.feet', length: 2, label: 'two feet, ankle and ball each' },
    { path: 'structuredContent.result.clips.0.motion.from', equals: 'planted feet', label: 'the capsule fitted from the planted feet' },
    { path: 'structuredContent.result.clips.0.motion.speed', gte: 150, label: 'a walk\'s speed' },
  ] },
  { scenario: 'AUDIT: a walk and an idle leave seven directions open', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPaths: [WALK, IDLE] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.coverage.idle', equals: true, label: 'the idle read as idle' },
    { path: 'structuredContent.result.coverage.rings', length: 1, label: 'one gait ring, the walk\'s' },
    { path: 'structuredContent.result.coverage.rings.0.holesDeg', length: 7, label: 'every direction but forward open' },
    { path: 'structuredContent.result.rules.coverage.failed', equals: 7, label: 'seven sector holes' },
  ] },
  { scenario: 'AUDIT: the tutorial blend space places its walk slower than its feet move', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', blendSpacePath: `${TUTORIAL}/NewBlendSpace1D` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.blendSpace.axesRead', equals: true, label: 'its axis read as speed' },
    { path: 'structuredContent.result.rules.blend_space.failed', equals: 1, label: 'the walk sample slides' },
  ] },
  { scenario: 'AUDIT: the walk read at 60 Hz with every trigger setting named and a trace', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPath: WALK, skeletalMeshPath: `${TUTORIAL}/TutorialTPP`, feet: ['foot_l', 'foot_r'], forwardAxis: [0, 1], skateThreshold: 30, contactHeight: 4, releaseHeight: 8, liftSpeed: 15, releaseLiftSpeed: 30, minPlant: 0.05, maxSkateRatio: 0.6, sampleRate: 60, trace: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.feetFrom', equals: 'given', label: 'the feet named' },
    { path: 'structuredContent.result.clips.0.sampleRate', equals: 60, label: 'read at 60 Hz' },
    { path: 'structuredContent.result.clips.0.points.0.trace', minLength: 100, label: 'each sample traced' },
  ] },
  { scenario: 'AUDIT: coverage in four sectors over named speed rings, on stairs', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPaths: [WALK, IDLE], coverage: true, sectors: 4, speedRings: [10, 250, 500], idleSpeed: 5, ground: { rise: 18, run: 28, start: 50, steps: 4, along: [0, 1] } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.coverage.sectors', equals: 4, label: 'four sectors' },
    { path: 'structuredContent.result.coverage.rings', length: 2, label: 'the two rings asked' },
  ] },
  { scenario: 'COMPILE: the walk\'s feet held on flat ground', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Flat` }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...proved('proved on flat ground'),
    { path: 'structuredContent.result.replaced', equals: false, label: 'nothing there to replace' },
  ] },
  { scenario: 'COMPILE AGAIN: the flat walk over its own output replaces its clip and its IK Rig', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Flat` }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...proved('proved again'),
    { path: 'structuredContent.result.replaced', equals: true, label: 'the first clip replaced' },
    { path: 'structuredContent.result.ikRigReplaced', equals: true, label: 'its IK Rig replaced' },
    { path: 'structuredContent.result.ikRigPath', includes: `${DIR}/Walk_Flat_IKRig`, label: 'the rig beside the clip' },
  ] },
  { scenario: 'COMPILE: the 30 fps walk keyed at 100 Hz, neither a multiple nor a factor of its rate, keeps its length', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_100Hz`, keyRate: 100 }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.keyRate', equals: 100, label: 'keyed at 100 Hz' },
    { path: 'structuredContent.result.keys', equals: 184, label: 'the walk\'s 55 frames at 30 fps, 1.833 s, in keys at 100 Hz' },
    { path: 'structuredContent.result.seconds', approximately: 1.833, tolerance: 0.006, label: 'the walk\'s length within half a key, not its keys played at 30 fps' },
    { path: 'structuredContent.result.rules.written.pass', equals: true, label: 'the written clip read back at its keys is the solve' },
  ] },
  { scenario: 'COMPILE: the walk turning right at 60 degrees a second, banked', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Turn`, turnRateDeg: 60 }, expected: 'success', awaitTask: true, timeoutMs: 600000, assertions: [
    ...proved('proved turning'),
    { path: 'structuredContent.result.rules.bank.pass', equals: true, label: 'the trunk leans into the turn as asked' },
    { path: 'structuredContent.result.expectedBankDeg', gte: 10, label: 'atan(v w / g) of 190 cm/s at 60 degrees a second' },
  ] },
  { scenario: 'COMPILE: the walk down a 15 degree slope', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Down`, ground: { slopeDeg: -15 } }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: proved('proved downhill') },
  { scenario: 'COMPILE: the walk up stairs of 18 cm risers on 28 cm treads', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Stairs`, ground: { rise: 18, run: 28 } }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    ...proved('proved on the stairs'),
    { path: 'structuredContent.result.feetPlaced', gte: 1, label: 'a foot that landed over a step\'s edge placed on its tread' },
  ] },
  { scenario: 'COMPILE: the walk down stairs', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_StairsDown`, ground: { rise: -15, run: 30 } }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: proved('proved down the stairs') },
  { scenario: 'COMPILE: the walk turning, unbanked, keyed at 60 Hz with every solve setting named', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Settings`, turnRateDeg: 30, bank: false, maxBankDeg: 20, lockBlend: 0.05, releaseBlend: 0.1, tolerance: 1.5, keyRate: 60, ikIterations: 32 }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.keyRate', equals: 60, label: 'keyed at 60 Hz' },
    { path: 'structuredContent.result.expectedBankDeg', equals: 0, label: 'no bank asked' },
  ] },
  { scenario: 'COMPILE: the walk up a 12 degree hill', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: `${DIR}/Walk_Up`, ground: { slopeDeg: 12 } }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: proved('proved uphill') },
  { scenario: 'AUDIT: the uphill walk read on flat ground plants no foot, and says so', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPath: `${DIR}/Walk_Up` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'nothing proved' },
    { path: 'structuredContent.result.clips.0.plantedSamples', equals: 0, label: 'its feet climb away from their rest height' },
    { path: 'structuredContent.result.clips.0.why', includes: 'read with ground', label: 'told to give the ground' },
    { path: 'structuredContent.message', includes: '0 skating, 1 with no foot planted', label: 'not counted as skating' },
  ] },
  { scenario: 'AUDIT: the uphill walk read on its hill holds where it lands', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPath: `${DIR}/Walk_Up`, ground: { slopeDeg: 12 } }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rules.skate.failed', equals: 0, label: 'held where it lands' },
    { path: 'structuredContent.result.clips.0.plantedSamples', gte: 1, label: 'planted on the hill' },
  ] },
  { scenario: 'AUDIT: the written flat walk no longer skates', toolName: 'animation_physics', arguments: { action: 'audit_locomotion', animationPath: `${DIR}/Walk_Flat`, velocity: [0, 190] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rules.skate.failed', equals: 0, label: 'held where it lands' },
  ] },
  { scenario: 'ERROR: a foot lock of a clip that is not there', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: `${DIR}/Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Setup: an 80 s clip on the walk\'s skeleton', toolName: 'animation_physics', arguments: { action: 'create_animation_sequence', name: 'Long', path: DIR, skeletonPath: `${TUTORIAL}/TutorialTPP_Skeleton`, numFrames: 2400, frameRate: 30 }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'ERROR: a foot lock of 80 s read at 120 Hz is past the key cap, refused before the solve', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: `${DIR}/Long`, skeletalMeshPath: HUMAN }, expected: 'error|TOO_MANY_KEYS', timeoutMs: 120000 },
  { scenario: 'ERROR: a foot lock written outside /Game', toolName: 'animation_physics', arguments: { action: 'compile_foot_lock', animationPath: WALK, outputPath: '/Engine/Walk_Bad' }, expected: 'error|INVALID_PATH' },
  { scenario: 'ERROR: an audit of nothing', toolName: 'animation_physics', arguments: { action: 'audit_locomotion' }, expected: 'error|MISSING_PARAMETER' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success', timeoutMs: 60000 },
];

runToolTests('locomotion', testCases);
