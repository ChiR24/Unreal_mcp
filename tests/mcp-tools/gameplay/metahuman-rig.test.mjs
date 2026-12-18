#!/usr/bin/env node
// MetaHuman rig performance on the MetaHuman archetype face DNA the engine ships: its joint behaviour pruned
// per LOD under the L_inf chain bound (ancestor closure, nested LOD rows), written as a DNA asset and file and proved
// by evaluating both rigs through RigLogic; a skeletal mesh built one to one from the pruned DNA with its LOD pyramid
// synced bone for bone; and the rig's checks: expression saturation and antagonist conflicts, eyelid-eyeball and
// lip-teeth contact, the crowd's face budget through RigLogic's anim node, LiveLink Face through Live Link's remap
// asset, a MetaHuman Animator performance processed from audio, and the LOD pyramid against the mesh and an actor's
// LOD sync. Needs RigLogic's bridge and MetaHuman Animator on (metahuman-rig-enable.test.mjs).
// (tests/mcp-tools/gameplay/metahuman-rig.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Rig_${ts}`;
const DNA = `${DIR}/DNA_Face`;
const FILE = `Saved/EngineWire/DNA/Face_${ts}.dna`;
const FILE_REPLACED = `Saved/EngineWire/DNA/Face_${ts}_Replaced.dna`;
const SK = `${DIR}/SK_Face`;
const ACTOR = `MH_FaceRig_${ts}`;
const R = 'structuredContent.result';
const TOL = [0.05, 0.1, 0.2, 0.4, 0.8, 1, 1, 1];
const LONG = { expected: 'success', awaitTask: true, timeoutMs: 1200000 };
const WHOLE = { maxReplyChars: 30000 }; // every LOD's row on the first page
const VERIFY = 'verify_rig_performance';
const MHP = `${DIR}/MHP_Speech`;

const testCases = [
  { scenario: 'unit: L_inf bound, chain pruning, closure, plateaus', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Character.RigProfile', maxTests: 5, timeoutSeconds: 60 }, expected: 'success', timeoutMs: 100000, assertions: [{ path: `${R}.allPassed`, equals: true, label: 'every check passed' }] },

  { scenario: 'PROFILE: the archetype face pruned per LOD, with a skeletal mesh built one to one', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', outputPath: DNA, dnaFile: FILE, tolerances: TOL, samples: 16, seed: 3, skeletalMeshPath: SK }, ...LONG, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.rules.deviation.failed`, equals: 0, label: 'every LOD within its tolerance on every sample' },
    { path: `${R}.rules.bound.failed`, equals: 0, label: 'what moved stays under the L_inf chain bound' },
    { path: `${R}.rules.closure.failed`, equals: 0, label: 'every listed joint has its parent, LOD rows nested' },
    { path: `${R}.rules.stored.failed`, equals: 0, label: 'the saved asset holds what was written' },
    { path: `${R}.rules.dnacalib.failed`, equals: 0, label: 'DNACalib removed the rows of the joints pruned everywhere and no other' },
    { path: `${R}.rules.optimizedCooking.failed`, equals: 0, label: 'the cooked state evaluates exactly as the DNA at the precision it restores to' },
    { path: `${R}.rules.cookedPrecision.failed`, equals: 0, label: 'the half-float reload stays within every LOD\'s tolerance' },
    { path: `${R}.cooking.useOptimizedCooking`, equals: true, label: 'the asset cooks RigLogic\'s state' },
    { path: `${R}.cooking.speedup`, gte: 5, label: 'restoring the state is far faster than building from the DNA' },
    { path: `${R}.cooking.restoredPrecision`, equals: 'half', label: 'RigLogic\'s state reloads at half precision' },
    { path: `${R}.inputs.curveControls`, equals: 251, label: '251 curve-fed raw controls' },
    { path: `${R}.inputs.driverJointControls`, equals: 12, label: '12 driver-joint quaternion controls' },
    { path: `${R}.inputs.psdControls`, equals: 545, label: '545 corrective PSD controls' },
    { path: `${R}.rules.lodCount.failed`, equals: 0, label: 'the mesh has the DNA\'s 8 LODs' },
    { path: `${R}.rules.lodBones.failed`, equals: 0, label: 'every listed joint is a bone at its LOD' },
    { path: `${R}.rules.lodExtraBones.failed`, equals: 0, label: 'no bone kept that the DNA\'s LOD does not ask for' },
    { path: `${R}.joints`, equals: 870, label: 'the face\'s 870 joints' },
    { path: `${R}.ancestorsAdded`, gte: 1, label: 'the closure lists parents the DNA\'s own LOD lists lacked' },
    { path: `${R}.lodSync.7.meshBones`, lte: 40, label: 'the mesh keeps a few dozen bones at LOD 7' },
    { path: `${R}.skeletalMeshPath`, equals: `${SK}.SK_Face`, label: 'the mesh is written' },
  ] },
  { scenario: 'PROFILE: what each LOD drops, without a mesh', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', outputPath: `${DIR}/DNA_Lods`, tolerances: TOL, samples: 8 }, ...LONG, options: WHOLE, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.lods.2.animatedJointsAfter`, lte: 405, label: 'LOD 2 drops joints (413 animated)' },
    { path: `${R}.lods.2.rowsAfter`, lte: 2390, label: 'LOD 2 drops rows (2396)' },
    { path: `${R}.lods.0.animatedJointsAfter`, equals: 840, label: 'LOD 0 keeps every animated joint at 0.05 cm' },
  ] },
  // At 5 cm a write over the file would prune most of LOD 0, which the next case reads back.
  { scenario: 'ERROR: the file read is never the file written', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', dnaPath: FILE, dnaFile: FILE, outputPath: `${DIR}/DNA_SameFile`, tolerance: 5, samples: 0 }, expected: 'error|INVALID_ARGUMENT', awaitTask: true, timeoutMs: 600000 },
  { scenario: 'PROFILE from the file written, which the refusal left as it was: tolerance x lodGrowth^l', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', dnaPath: FILE, outputPath: `${DIR}/DNA_FromFile`, tolerance: 0.02, lodGrowth: 3, samples: 4, seed: 9 }, ...LONG, options: WHOLE, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.lods.0.rowsBefore`, equals: 4873, label: 'the file still animates every LOD 0 row (the profile kept them at 0.05 cm)' },
    { path: `${R}.lods.0.animatedJointsBefore`, equals: 840, label: 'and every LOD 0 joint' },
    { path: `${R}.lods.2.rowsBefore`, lte: 2390, label: 'the profile\'s LOD 2 pruning is what the file holds' },
    { path: `${R}.lods.2.tolerance`, approximately: 0.18, tolerance: 1e-9, label: '0.02 x 3^2' },
    { path: `${R}.replaced`, equals: false, label: 'a new asset' },
  ] },
  { scenario: 'ERROR: the DNA asset read is never the DNA asset written', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', dnaAssetPath: DNA, outputPath: DNA, tolerance: 5, samples: 0 }, expected: 'error|INVALID_ARGUMENT', awaitTask: true, timeoutMs: 600000 },
  { scenario: 'PROFILE from the DNA asset, which the refusal left as it was, over another profile', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', dnaAssetPath: DNA, outputPath: `${DIR}/DNA_Lods`, dnaFile: FILE_REPLACED, tolerances: TOL, samples: 0 }, ...LONG, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.replaced`, equals: true, label: 'the DNA asset there replaced in place' },
    { path: `${R}.ancestorsAdded`, equals: 0, label: 'a profiled DNA is already closed' },
    { path: `${R}.lods.0.animatedJointsBefore`, equals: 840, label: 'the source still animates its 840 joints at LOD 0 (not pruned at 5 cm)' },
  ] },

  { scenario: 'VERIFY expressions: no saturation; blink and eyelid-up fight', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['expressions'], steps: 8, plateauLimit: 0.05, cosLimit: 0.3, cancelLimit: 0.3 }, ...LONG, assertions: [
    { path: `${R}.rules.saturation.failed`, equals: 0, label: 'no GUI control plateaus' },
    { path: `${R}.rules.agonistConflict.failed`, gte: 1, label: 'antagonist pairs found' },
    { path: `${R}.expressions.conflicts.0.a`, includes: 'eye_blink', label: 'the strongest is the blink' },
    { path: `${R}.expressions.conflicts.0.b`, includes: 'eyelidU', label: 'against the upper eyelid' },
    { path: `${R}.guiControls`, equals: 174, label: '174 GUI controls' },
  ] },
  { scenario: 'VERIFY contact: eyelids hold to the eyeballs; the teeth controls push into the lips', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: DNA, checks: ['contact'], lod: 0, zoneRadius: 0.5, contactTolerance: 0.1, samples: 8, seed: 5, skinMeshes: ['head_lod0_mesh'], eyeMeshes: ['eyeLeft_lod0_mesh', 'eyeRight_lod0_mesh'], teethMeshes: ['teeth_lod0_mesh'] }, ...LONG, assertions: [
    { path: `${R}.rules.eyelidContact.failed`, equals: 0, label: 'no lid goes 0.1 cm into an eyeball' },
    { path: `${R}.rules.lipContact.failed`, gte: 1, label: 'lip-teeth intersections found' },
    { path: `${R}.contact.0.insideAtRest`, lte: 10, label: 'the lids rest outside the eyeballs (the sign is right)' },
    { path: `${R}.contact.1.worstExpressions.0`, includes: 'CTRL_C_teeth', label: 'the worst is a teeth control' },
    { path: `${R}.skinMesh`, equals: 'head_lod0_mesh', label: 'the skin named' },
  ] },
  { scenario: 'VERIFY budget: a crowd per LOD against 2 ms, from the file', toolName: 'animation_physics', arguments: { action: VERIFY, dnaPath: FILE, checks: ['budget'], crowd: [0, 0, 1, 2, 4, 8, 16, 32], budgetMs: 2, samples: 32 }, ...LONG, assertions: [
    { path: `${R}.rules.crowdBudget.failed`, equals: 0, label: 'the crowd fits' },
    { path: `${R}.budgetLods`, length: 8, label: 'a p95 per LOD' },
    { path: `${R}.rules.animNodeDrives.failed`, equals: 0, label: 'RigLogic\'s anim node moves bones at every LOD' },
    { path: `${R}.budgetLods.0.bonesMoved`, gte: 700, label: 'most face bones move at LOD 0' },
    { path: `${R}.crowdMicros`, lte: 2000, label: 'within 2000 us' },
  ] },
  { scenario: 'VERIFY budget: twenty LOD 0 faces do not fit in 1 ms', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['budget'], crowd: [20], budgetMs: 1, samples: 16 }, ...LONG, assertions: [
    { path: `${R}.rules.crowdBudget.failed`, equals: 1, label: 'over budget' },
    { path: `${R}.verdict`, equals: 'fail', label: 'fails' },
  ] },

  { scenario: 'VERIFY liveLink: every control streamed, and the stream poses the face as curves do', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['liveLink'], skeletalMeshPath: SK, liveLinkSamples: 8 }, ...LONG, assertions: [
    { path: `${R}.rules.liveLinkCoverage.failed`, equals: 0, label: 'all 251 curve-fed controls among the streamed properties' },
    { path: `${R}.rules.liveLinkDrive.failed`, equals: 0, label: 'Live Link\'s remap asset drives the anim node exactly' },
    { path: `${R}.liveLink.streamedProperties`, equals: 251, label: '251 streamed properties' },
  ] },
  { scenario: 'PERFORMANCE: speech processed by MetaHuman Animator from audio', toolName: 'animation_physics', arguments: { action: 'process_face_performance', audioPath: '/MetaHuman/TestData/Audio/I_Am_MetaHuman', outputPath: MHP, generateBlinks: false, downmixChannels: true }, ...LONG, assertions: [
    { path: `${R}.processedFrames`, gte: 30, label: 'animated frames' },
    { path: `${R}.curves`, gte: 100, label: 'raw control curves on a frame' },
  ] },
  { scenario: 'PERFORMANCE: the same performance reprocessed in place with blinks, as one undo step', toolName: 'animation_physics', arguments: { action: 'process_face_performance', audioPath: '/MetaHuman/TestData/Audio/I_Am_MetaHuman', outputPath: MHP, generateBlinks: true }, ...LONG, assertions: [
    { path: `${R}.replaced`, equals: true, label: 'reprocessed in place' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' },
    { path: `${R}.undo.transactionScope`, equals: 'Process Face Performance', label: 'named' },
    { path: `${R}.processedFrames`, gte: 30, label: 'animated frames' },
  ] },
  { scenario: 'VERIFY with the performance: its frames drive contact and the budget', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: DNA, checks: ['contact', 'budget'], performancePath: MHP, performanceFrames: 64, crowd: [1], budgetMs: 5, samples: 4 }, ...LONG, assertions: [
    { path: `${R}.rules.performanceCoverage.failed`, equals: 0, label: 'every curve-fed control among the performance\'s curves' },
    { path: `${R}.rules.performanceRange.failed`, equals: 0, label: 'every value inside its control\'s range' },
    { path: `${R}.performance.framesUsed`, gte: 30, label: 'frames used' },
  ] },
  { scenario: 'place the face with a LOD sync component', toolName: 'control_actor', arguments: { action: 'spawn', meshPath: SK, actorName: ACTOR, location: { x: 0, y: 0, z: 0 } }, expected: 'success' },
  { scenario: 'add the LOD sync component', toolName: 'control_actor', arguments: { action: 'add_component', actorName: ACTOR, componentType: 'LODSyncComponent', componentName: 'LODSync' }, expected: 'success' },
  { scenario: 'VERIFY lodSync: the face is not among the components synced', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: DNA, skeletalMeshPath: SK, actorName: ACTOR, steps: 2, samples: 1 }, ...LONG, assertions: [
    { path: `${R}.checks`, includes: 'lodSync', label: 'lodSync runs by default with a mesh' },
    { path: `${R}.rules.lodSyncMapping.failed`, equals: 1, label: 'not synced' },
    { path: `${R}.rules.lodBones.failed`, equals: 0, label: 'the mesh holds every listed joint' },
  ] },
  { scenario: 'sync the face with a mapping that goes back up', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: ACTOR, componentName: 'LODSync', properties: { NumLODs: 8, ComponentsToSync: [{ Name: 'SkeletalMeshComponent0', SyncOption: 'Drive' }], CustomLODMapping: { SkeletalMeshComponent0: { Mapping: [0, 1, 3, 2, 4, 5, 6, 7] } } } }, expected: 'success' },
  { scenario: 'VERIFY lodSync: a mapping that is not monotonic', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: DNA, checks: ['lodSync'], skeletalMeshPath: SK, actorName: ACTOR }, ...LONG, assertions: [
    { path: `${R}.rules.lodSyncMapping.failed`, equals: 1, label: 'refused' },
    { path: `${R}.lodSyncMapping.2`, equals: 3, label: 'the mapping read back' },
  ] },
  { scenario: 'sync ten LODs onto the face\'s eight', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: ACTOR, componentName: 'LODSync', properties: { NumLODs: 10, CustomLODMapping: { SkeletalMeshComponent0: { Mapping: [0, 1, 2, 3, 4, 5, 6, 7, 7, 7] } } } }, expected: 'success' },
  { scenario: 'VERIFY lodSync: synced, and the proportional mapping recommended', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: DNA, checks: ['lodSync'], skeletalMeshPath: SK, actorName: ACTOR }, ...LONG, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.recommendedMapping`, length: 10, label: 'one entry per synced LOD' },
    { path: `${R}.recommendedMapping.9`, equals: 7, label: 'the last to the mesh\'s last' },
  ] },
  { scenario: 'VERIFY lodSync: the archetype\'s own lists against the synced mesh', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['lodSync'], skeletalMeshPath: SK }, ...LONG, assertions: [
    { path: `${R}.rules.lodBones.failed`, equals: 0, label: 'every archetype joint the mesh needs is there' },
  ] },
  { scenario: 'remove the face actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: ACTOR }, expected: 'success' },

  { scenario: 'two sources at once', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', dnaAssetPath: DNA }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'a DNA file outside the project', toolName: 'animation_physics', arguments: { action: VERIFY, dnaPath: '/etc/face.dna', checks: ['budget'] }, expected: 'error|SECURITY_VIOLATION' },
  { scenario: 'a DNA file that is not there', toolName: 'animation_physics', arguments: { action: VERIFY, dnaPath: 'Saved/EngineWire/DNA/Nobody.dna', checks: ['budget'] }, expected: 'error|FILE_NOT_FOUND' },
  { scenario: 'no DNA asset there', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: `${DIR}/DNA_Nothing`, checks: ['budget'] }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'lodSync without a mesh', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['lodSync'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'an output outside /Game', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', outputPath: '/Engine/DNA_Face' }, expected: 'error|INVALID_PATH' },
  { scenario: 'a DNA file that is not .dna', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', outputPath: DNA, dnaFile: 'Saved/EngineWire/DNA/Face.txt' }, expected: 'error|INVALID_PATH' },
  { scenario: 'a mesh path over a DNA asset', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', outputPath: `${DIR}/DNA_Other`, skeletalMeshPath: DNA, samples: 0 }, expected: 'error|ASSET_EXISTS', awaitTask: true, timeoutMs: 600000 },
  { scenario: 'a mesh whose own DNA asset would be the output', toolName: 'animation_physics', arguments: { action: 'compile_rig_profile', archetype: 'face', outputPath: `${DIR}/SK_Clash_DNA`, skeletalMeshPath: `${DIR}/SK_Clash`, samples: 0 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'a performance that is not there', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['budget'], performancePath: `${DIR}/MHP_Nothing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'a DNA asset as the performance', toolName: 'animation_physics', arguments: { action: VERIFY, archetype: 'face', checks: ['budget'], performancePath: DNA }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'no sound wave there', toolName: 'animation_physics', arguments: { action: 'process_face_performance', audioPath: `${DIR}/Nothing`, outputPath: `${DIR}/MHP_None` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'a performance over a DNA asset', toolName: 'animation_physics', arguments: { action: 'process_face_performance', audioPath: '/MetaHuman/TestData/Audio/I_Am_MetaHuman', outputPath: DNA }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'a performance outside /Game', toolName: 'animation_physics', arguments: { action: 'process_face_performance', audioPath: '/MetaHuman/TestData/Audio/I_Am_MetaHuman', outputPath: '/Engine/MHP' }, expected: 'error|INVALID_PATH' },
  { scenario: 'no actor of that name', toolName: 'animation_physics', arguments: { action: VERIFY, dnaAssetPath: DNA, checks: ['lodSync'], skeletalMeshPath: SK, actorName: `Nobody_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
];

await runToolTests('metahuman-rig', testCases);
