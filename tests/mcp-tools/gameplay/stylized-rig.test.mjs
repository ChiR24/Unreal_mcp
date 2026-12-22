#!/usr/bin/env node
// Stylized rigging on a copy of the tutorial human: free-form deformation lattices written as basis morph targets
// and proved against the Bernstein sum on what the mesh's build made (the engine's morph threshold explains the rest,
// and a finer one closes it); volume-preserving squash and stretch baked into the walk, holding each chain's skinned
// volume where the naive stretch does not (on a smooth skin too, its cross-section solved on the skin); co-articulated
// speech with layers and blinks baked onto the rig's own morph targets, every bilabial closing; and the whole rig swept
// through its range for faces pushed through each other.
// (tests/mcp-tools/gameplay/stylized-rig.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Stylized_${ts}`;
const TUTORIAL = '/Engine/Tutorial/SubEditors/TutorialAssets/Character';
const HERO = `${DIR}/Hero`;
const WALK = `${TUTORIAL}/Tutorial_Walk_Fwd`;
const R = 'structuredContent.result';
const SPEECH = [
  { phoneme: 'HH', start: 0.1, end: 0.16 }, { phoneme: 'EH1', start: 0.16, end: 0.3 }, { phoneme: 'L', start: 0.3, end: 0.37 }, { phoneme: 'OW1', start: 0.37, end: 0.6 },
  { phoneme: 'sil', start: 0.6, end: 0.8 }, { phoneme: 'S', start: 0.8, end: 0.9 }, { phoneme: 'UW1', start: 0.9, end: 1.05 }, { phoneme: 'P', start: 1.05, end: 1.12 },
];
const PAPA = [{ phoneme: 'AA', start: 0.1, end: 0.14 }, { phoneme: 'P', start: 0.14, end: 0.18 }, { phoneme: 'AA1', start: 0.18, end: 0.22 }, { phoneme: 'P', start: 0.22, end: 0.26 }, { phoneme: 'AA', start: 0.26, end: 0.3 }];

const testCases = [
  { scenario: 'Setup: a copy of the tutorial human', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${TUTORIAL}/TutorialTPP`, destinationPath: HERO }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: an ARKit jawOpen morph target on it', toolName: 'animation_physics', arguments: { action: 'create_morph_target', skeletalMeshPath: HERO, morphTargetName: 'jawOpen', deltas: [{ vertexIndex: 0, positionDelta: [0, 0, -0.5] }] }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'unit: the lattice, stretch and co-articulation solvers', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Character.Stylized', maxTests: 5, timeoutSeconds: 60 }, expected: 'success', timeoutMs: 100000, assertions: [{ path: `${R}.allPassed`, equals: true, label: 'every check passed' }] },
  { scenario: 'unit: facial acting', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Character.FacialActing', maxTests: 5, timeoutSeconds: 60 }, expected: 'success', timeoutMs: 100000, assertions: [{ path: `${R}.allPassed`, equals: true, label: 'every check passed' }] },

  { scenario: 'COMPILE: a belly lattice (C0 shell), a head lattice (C1) and one round the whole body, proved on the built morphs', toolName: 'animation_physics', arguments: { action: 'compile_stylized_rig', skeletalMeshPath: HERO, lattices: [{ name: 'Belly', bones: ['spine_01'], withChildren: false, padding: 0.1 }, { name: 'Head', bones: ['head'], points: 5, continuity: 1 }], proofPoses: 4, proofReach: 0.5, tolerance: 0.05 }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every lattice exact' },
    { path: `${R}.morphs`, equals: 27, label: '24 + 3 basis morphs' },
    { path: `${R}.lattices.0.frozenLayers`, equals: 1, label: 'a part lattice keeps its shell still' },
    { path: `${R}.lattices.1.frozenLayers`, equals: 2, label: 'C1 keeps two layers' },
    { path: `${R}.lattices.0.proof.pipelineError`, lte: 0.001, label: 'the build kept every delta over its threshold' },
    { path: `${R}.lattices.0.proof.outsideMove`, equals: 0, label: 'nothing outside the box moves' },
    { path: `${R}.lattices.1.proof.seamMove`, lte: 0.01, label: 'the C1 head lattice barely moves at its faces' },
  ] },
  { scenario: 'Setup: a second copy', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${TUTORIAL}/TutorialTPP`, destinationPath: `${HERO}2` }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'COMPILE: one lattice round the whole body moves every control point', toolName: 'animation_physics', arguments: { action: 'compile_stylized_rig', skeletalMeshPath: `${HERO}2`, lattices: [{ name: 'Body', points: 3 }] }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'exact' },
    { path: `${R}.lattices.0.frozenLayers`, equals: 0, label: 'no still shell' },
    { path: `${R}.morphs`, equals: 81, label: '27 control points x 3 axes' },
  ] },
  { scenario: 'COMPILE: the belly again under a finer morph threshold is exact to the Bernstein sum', toolName: 'animation_physics', arguments: { action: 'compile_stylized_rig', skeletalMeshPath: HERO, morphThreshold: 0.0001, dropRenderOnlyMorphs: false, save: true, tolerance: 0.001, lattices: [{ name: 'Belly', bones: ['spine_01'], withChildren: false, padding: 0.1 }] }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'exact' },
    { path: `${R}.lattices.0.proof.maxError`, lte: 0.001, label: 'within 0.001 cm' },
    { path: `${R}.lattices.0.proof.buildThreshold`, lte: 0.0002, label: 'the finer threshold set' },
    { path: `${R}.saved`, equals: true, label: 'saved' },
  ] },
  { scenario: 'ERROR: the belly again on another grid would leave its old morphs behind', toolName: 'animation_physics', arguments: { action: 'compile_stylized_rig', skeletalMeshPath: HERO, lattices: [{ name: 'Belly', bones: ['spine_01'], points: 3 }] }, expected: 'error|LATTICE_EXISTS' },
  { scenario: 'ERROR: a lattice on a bone the mesh lacks', toolName: 'animation_physics', arguments: { action: 'compile_stylized_rig', skeletalMeshPath: HERO, lattices: [{ name: 'Tail', bones: ['tail_01'] }] }, expected: 'error|BONE_NOT_FOUND' },
  { scenario: 'ERROR: a lattice on engine content', toolName: 'animation_physics', arguments: { action: 'compile_stylized_rig', skeletalMeshPath: `${TUTORIAL}/TutorialTPP`, lattices: [{ name: 'Belly', bones: ['spine_01'] }] }, expected: 'error|ENGINE_CONTENT' },

  { scenario: 'STRETCH: the walk\'s spine keyed to 1.4 and 0.7, its arm stretched by its speed, volumes held', toolName: 'animation_physics', arguments: { action: 'compile_squash_stretch', animationPath: WALK, skeletalMeshPath: HERO, outputPath: `${DIR}/Walk_Squash`, rate: 30, maxVolumeChange: 0.03, save: true, chains: [{ name: 'spine', start: 'spine_01', end: 'head', stretch: [[0, 1], [0.3, 1.4], [0.6, 0.7], [0.9, 1]] }, { start: 'upperarm_l', end: 'hand_l', velocity: { gain: 0.5, min: 1, max: 1.5 } }] }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'volume kept and written exactly' },
    { path: `${R}.chains.0.peakStretch`, equals: 1.4, label: 'the spine reached its key' },
    { path: `${R}.chains.0.volumeChange`, lte: 0.03, label: 'its region keeps its volume' },
    { path: `${R}.chains.0.naiveVolumeChange`, gte: 0.3, label: 'the naive stretch would have grown it by a third or more' },
    { path: `${R}.chains.1.axis`, equals: 'motion', label: 'the arm stretched along its motion' },
    { path: `${R}.writeError`, lte: 0.05, label: 'read back where the stretch put it' },
  ] },
  { scenario: 'STRETCH: a leg squashed to 0.6 along its chord', toolName: 'animation_physics', arguments: { action: 'compile_squash_stretch', animationPath: WALK, chains: [{ start: 'thigh_r', end: 'foot_r', stretch: 0.6, axis: 'chord' }], outputPath: `${DIR}/Walk_Leg`, save: false }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'kept' },
    { path: `${R}.chains.0.reachedStretch`, lte: 0.61, label: 'the leg is six tenths as long' },
  ] },
  { scenario: 'Setup: a third copy, its skin re-solved by bounded biharmonic weights (smooth, shared across the spine)', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${TUTORIAL}/TutorialTPP`, destinationPath: `${HERO}3` }, expected: 'success', timeoutMs: 60000 },
  { scenario: 'Setup: the smooth skin', toolName: 'animation_physics', arguments: { action: 'solve_skin_weights', skeletalMeshPath: `${HERO}3`, save: true }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.written`, equals: true, label: 'written' },
  ] },
  { scenario: 'STRETCH: the spine to 1.15 on the smooth skin: the cross-section solved on the skin holds the volume the rigid 1/sqrt(s) misses', toolName: 'animation_physics', arguments: { action: 'compile_squash_stretch', animationPath: WALK, skeletalMeshPath: `${HERO}3`, outputPath: `${DIR}/Walk_Smooth`, save: false, chains: [{ name: 'spine', start: 'spine_01', end: 'head', stretch: [[0, 1], [0.3, 1.15], [0.6, 0.9], [0.9, 1]] }] }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'volume kept' },
    { path: `${R}.chains.0.volumeChange`, lte: 0.03, label: 'the region keeps its volume' },
    { path: `${R}.chains.0.rigidVolumeChange`, gte: 0.01, label: 'the rigid 1/sqrt(s) leaves the region shared with bones off the chain more than 1% off' },
    { path: `${R}.chains.0.volumeChange`, lte: 0.002, label: 'the solved cross-section holds it' },
  ] },
  { scenario: 'ERROR: a chain whose end is not below its start', toolName: 'animation_physics', arguments: { action: 'compile_squash_stretch', animationPath: WALK, chains: [{ start: 'hand_l', end: 'head', stretch: 1.2 }] }, expected: 'error|BONE_NOT_FOUND' },

  { scenario: 'ACT: hello, soup, with a smile and blinks, on the skeleton', toolName: 'animation_physics', arguments: { action: 'bake_facial_layers', skeletonPath: `${TUTORIAL}/TutorialTPP_Skeleton`, outputPath: `${DIR}/Acting`, phonemes: SPEECH, frameRate: 30, weakDominance: 0.05, blinksPerMinute: 30, seed: 3, save: true, layers: [{ curves: { mouthSmileLeft: 0.4, mouthSmileRight: 0.4, browInnerUp: 0.3 }, start: 0, end: 5, blendIn: 0.2, blendOut: 0.3, weight: 1 }] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'checks pass and the /p/ closes' },
    { path: `${R}.closed`, equals: 1, label: 'the bilabial closed' },
    { path: `${R}.anticipation`, gte: 0.2, label: 'the /s/ already rounds for the /u/' },
    { path: `${R}.blinks`, gte: 1, label: 'blinked' },
  ] },
  { scenario: 'ACT: the same onto a rig with only jawOpen: the curves it cannot play are caught', toolName: 'animation_physics', arguments: { action: 'bake_facial_layers', meshPath: HERO, outputPath: `${DIR}/Acting_Rig`, phonemes: SPEECH, blinksPerMinute: 0 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'refuted' },
    { path: `${R}.rules.take.failed`, equals: 1, label: 'the take drives curves the rig has no morph for' },
    { path: `${R}.rules.closure.failed`, equals: 0, label: 'the speech itself still closes' },
    { path: `${R}.unmatchedCurves`, minLength: 1, label: 'named' },
  ] },
  { scenario: 'ACT: papa said fast without the closure rule undershoots', toolName: 'animation_physics', arguments: { action: 'bake_facial_layers', skeletonPath: `${TUTORIAL}/TutorialTPP_Skeleton`, outputPath: `${DIR}/Papa`, phonemes: PAPA, enforceClosure: false, blinksPerMinute: 0 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'refuted' },
    { path: `${R}.rules.closure.failed`, gte: 1, label: 'a /p/ never closed' },
  ] },
  { scenario: 'ACT: and with it closes', toolName: 'animation_physics', arguments: { action: 'bake_facial_layers', skeletonPath: `${TUTORIAL}/TutorialTPP_Skeleton`, outputPath: `${DIR}/Papa`, phonemes: PAPA, enforceClosure: true, blinksPerMinute: 0, soundPath: '/Engine/Tutorial/Audio/InterestingStuff' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.closed`, equals: 2, label: 'both closed' },
    { path: `${R}.closureBoosts`, gte: 1, label: 'by raising their dominance' },
    { path: `${R}.checks.lipSync`, exists: true, label: 'checked against the voice line' },
  ] },
  { scenario: 'ERROR: a phoneme that is neither ARPAbet nor a viseme', toolName: 'animation_physics', arguments: { action: 'bake_facial_layers', skeletonPath: `${TUTORIAL}/TutorialTPP_Skeleton`, phonemes: [{ phoneme: 'QX', start: 0, end: 0.1 }] }, expected: 'error|INVALID_ARGUMENT' },

  { scenario: 'ROM: the rig through its range (bones, jawOpen, both lattices at a spacing, combined poses)', toolName: 'animation_physics', arguments: { action: 'verify_stylized_rom', skeletalMeshPath: HERO, latticeReach: 1, latticePoses: 6, combinedPoses: 8, seed: 28, sweepBones: ['spine_01', 'head'], range: 'anatomical' }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.lattices`, equals: 2, label: 'both lattices posed' },
    { path: `${R}.morphs`, equals: 1, label: 'the jawOpen morph posed' },
    { path: `${R}.rules.rom_shapes.failed`, equals: 0, label: 'no lattice or morph pose pushes the surface through itself' },
    { path: `${R}.restOverlapTriangles`, gte: 1, label: 'the model\'s own overlaps left out' },
  ] },
  { scenario: 'ROM: the lattices pushed to four spacings, uniform bends', toolName: 'animation_physics', arguments: { action: 'verify_stylized_rom', skeletalMeshPath: HERO, latticeReach: 4, latticePoses: 20, combinedPoses: 0, range: 'uniform', bendDeg: 30, twistDeg: 20, sweepBones: ['head'], maxNewIntersections: 0 }, expected: 'success', awaitTask: true, timeoutMs: 900000, assertions: [
    { path: `${R}.rules.rom_shapes.failed`, gte: 1, label: 'a far lattice pose pushes the surface through itself' },
    { path: `${R}.verdict`, equals: 'fail', label: 'refuted' },
  ] },

  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success', timeoutMs: 60000 },
];

runToolTests('stylized-rig', testCases);
