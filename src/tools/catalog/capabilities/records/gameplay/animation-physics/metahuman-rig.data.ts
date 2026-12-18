/**
 * MetaHuman rig performance: compile_rig_profile (a DNA's joint behaviour pruned per LOD under an
 * L_inf bound over the controls' real ranges, with ancestor closure, written through DNACalib as a DNA asset that cooks
 * RigLogic's state, and proved through RigLogic) and verify_rig_performance (expression saturation and agonist
 * conflicts, eyelid-eyeball and lip-teeth contact, the crowd CPU budget through RigLogic's anim node, LiveLink Face
 * through Live Link's remap asset, a MetaHuman Performance's frames and the LOD pyramid against a skeletal mesh) and
 * process_face_performance (a MetaHuman Animator performance processed from audio by Speech2Face, to drive the checks),
 * answered by the EngineWireRigLogic bridge plugin
 * (plugins/EngineWireRigLogic/Source/EngineWireRigLogic/Private/Rig/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'metahuman_rig';
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NAMES = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });

const SOURCE: Record<string, JsonObject> = {
  archetype: { type: 'string', enum: ['face', 'body', 'combined'], description: 'The MetaHuman archetype DNA the engine ships (MetaHumanCoreTech ArchetypeDNA: SKM_Face, SKM_Body, body_head_combined).' },
  dnaPath: STR('A .dna file inside the project.'),
  dnaAssetPath: STR('A DNA asset (UDNA).'),
};

export const METAHUMAN_RIG_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_rig_profile`, action: 'compile_rig_profile', family: F, plugins: ['RigLogic'],
    topics: ['metahuman lod profile', 'riglogic joint pruning', 'dna lod optimization', 'prune facial joints per lod', 'metahuman crowd performance', 'dna behaviour lod'],
    summary: 'Prune a MetaHuman DNA\'s joint behaviour per LOD within a tolerance and write it as a new DNA, proved by evaluating both rigs through RigLogic. Give exactly one source: archetype, dnaPath or dnaAssetPath. The behaviour is RigLogic\'s sparse matrix per joint group: rows are joint attributes (translation cm, rotation degrees, scale) and columns are inputs: raw controls, then corrective PSD, machine-learned and RBF controls. Each input\'s range is read from the DNA as RigLogic and its anim node produce it: a raw control fed by an animation curve or the GUI-to-raw table is clamped to [0, 1]; one the anim node fills from a driver joint\'s quaternion (named <joint>.x/.y/.z/.w or .qx/.qy/.qz/.qw) spans [-1, 1]; a PSD is min(1, the product of its weights x its inputs clamped to [0, 1]), its interval computed exactly from the DNA\'s PSD table; machine-learned and RBF outputs have no enforced bound, so a row that reads one is never pruned. Over that box a row moves at most max(sum of each entry\'s largest product, -sum of its smallest), its L_inf bound, reached at a corner. A joint\'s error is what dropping all its rows can move any point it carries, exact for those bounds: sqrt(sum of translation bounds squared) + reach x the largest scale bound + the chord 2 x reach x sin(theta / 2) of the largest angle theta its rotation rows reach (their sum in radians, capped at pi), where reach is the farthest descendant joint or skinned vertex of any LOD (one reach for all LODs, so a coarse LOD\'s reskinned mesh is covered and errors never grow down the pyramid). Per LOD, joints are pruned cheapest first while the pruned errors along every root-to-leaf chain sum to at most that LOD\'s tolerance (the triangle inequality). Tolerances are given per LOD, or as tolerance x lodGrowth^l (default 0.01 cm, x2), and are made non-decreasing so each LOD prunes at least what the finer one did. Each LOD\'s joint list is then closed under ancestors: every joint still animated or skinning a mesh there, and each of its parents. The DNA is edited on DNACalib\'s reader (FDNACalibDNAReader): the joints pruned at every LOD lose their animation through DNACalib\'s RemoveJointAnimation command, and since DNACalib has no command that drops a joint\'s rows from some LODs only, the per-LOD row prefixes (rows reordered deepest-kept first, inputs with no entry left dropped) and joint lists are then written onto DNACalib\'s result with RigLogic\'s binary DNA writer. Every output is checked before anything is built (an output that is the source, by path or by a link to its file, is INVALID_ARGUMENT; a mesh, its skeleton or its DNA asset with unsaved changes is UNSAVED_CHANGES) and built before any is written: the pruned DNA read back (READ_BACK_FAILED otherwise) and the skeletal mesh built. Then the file (dnaFile), the dedicated DNA asset (outputPath, bUseOptimizedCooking on, so the cooked asset stores RigLogic\'s initialized state) and the mesh with every package its build changed are written as one step: a failure puts back what the step wrote as it was on disk (the file, the asset, the mesh\'s packages), each only while it still holds what this call wrote (compared and changed as one step, so another writer\'s file or update stays), and names any it could not; a file the call made is removed while it is still that file. The step is recorded on disk as it goes (Saved/EngineWire/RigCompiles), so a compile the editor did not finish is put back the same way at its next start; what cannot be is named in the log, its bytes as kept left beside the record with a note. Proof: both rigs are run through FRigLogic/FRigInstance with no pruning thresholds of their own. Per LOD the samples are every raw control alone at the top of its range, all there, none, and samples sparse random settings within the ranges; every listed joint is measured, and on the random settings every skinned vertex (linear blend skinning in DNA space). Rules: deviation (the measured movement within each LOD\'s tolerance), bound (within the L_inf chain bound), closure (no listed joint without its parent, LOD rows nested), dnacalib (DNACalib removed every row of the joints pruned everywhere and no other), optimizedCooking (RigLogic restored from its dumped state, as the cooked asset loads it, evaluates exactly as RigLogic built from the DNA at the precision the state restores to; both initialisation times reported), cookedPrecision (RigLogicLib\'s configuration serializer leaves the floating point type out, so the dumped state always reloads at half precision whatever the rig was built at: what that moves, per joint |dt| + reach x (the angle between the rotations + |ds|) summed along each chain, plus the pruning\'s measured deviation, stays within each LOD\'s tolerance) and stored (the saved asset holds what was written). Each LOD reports the p95 microseconds of Calculate before and after, each setting timed as the fastest of 5 runs. With skeletalMeshPath, a skeletal mesh is built one to one from the pruned DNA through the MetaHuman SDK\'s Interchange DNA import, with the DNA attached, and its LOD pyramid is checked (rules lodCount and lodBones, as in verify_rig_performance).',
    whenToUse: ['A MetaHuman face or body must be cheaper per LOD for crowds or lower platforms without visibly changing its expressions.', 'A DNA\'s LOD joint lists must be made consistent (every listed joint\'s parent listed, LOD rows nested).'],
    whenNotToUse: ['Checking a rig without changing it (verify_rig_performance).', 'Editing the face\'s shape or expressions (the MetaHuman Character editor).'],
    inputProps: {
      ...SOURCE,
      outputPath: STR('The DNA asset written (default /Game/MetaHumans/DNA/DNA_<name>_Profile); a DNA asset there is replaced. Refused before anything is written: the source DNA asset itself (INVALID_ARGUMENT), a DNA asset holding no DNA data or any other asset (ASSET_EXISTS).'),
      dnaFile: STR('The .dna file written, inside the project (default Saved/EngineWire/DNA/<name>_Profile.dna); the source dnaPath itself is refused (INVALID_ARGUMENT).'),
      tolerances: { type: 'array', items: { type: 'number', minimum: 0 }, maxItems: 16, description: 'Largest movement per LOD, cm (missing LODs: tolerance x lodGrowth^l).' },
      tolerance: { type: 'number', minimum: 0, maximum: 10, description: 'LOD 0 tolerance, cm (default 0.01).' },
      lodGrowth: { type: 'number', minimum: 1, maximum: 10, description: 'Tolerance factor per LOD (default 2).' },
      samples: { type: 'integer', minimum: 0, maximum: 512, description: 'Random control settings per LOD in the proof (default 32).' },
      seed: { type: 'integer', minimum: 0, description: 'Random seed (default 1).' },
      skeletalMeshPath: STR('Also build a skeletal mesh from the pruned DNA here (a /Game path; a skeletal mesh there is replaced, any other asset there refused (ASSET_EXISTS) before anything is written). It and the DNA asset its import makes beside it (<path>_DNA) must be neither outputPath nor the source (INVALID_ARGUMENT). Needs the MetaHuman SDK.'),
    },
    required: [], requiredOneOf: ['archetype', 'dnaPath', 'dnaAssetPath'],
    outputProps: {
      assetPath: STR('The DNA asset written.'),
      replaced: { type: 'boolean', description: 'A DNA asset was there and was replaced.' },
      dnaFile: STR('The DNA file written.'),
      source: STR('What was read.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
      failed: NUM('Rule failures.'),
      rules: BOUNDARY('deviation, bound, closure, dnacalib, optimizedCooking, cookedPrecision, stored, and lodCount, lodBones, lodExtraBones with skeletalMeshPath: each {checked, failed, text}.'),
      lods: ROWS('Per LOD: lod, tolerance, bound, maxJointDeviation, maxVertexDeviation (cm), worstJoint, worstVertex, movedJointsBefore/After, animatedJointsBefore/After, jointsBefore/After, rowsBefore/After, p95MicrosBefore/After, samples.'),
      joints: NUM('Joints in the DNA.'),
      rawControls: NUM('Raw controls.'),
      jointGroups: NUM('Joint groups.'),
      meshes: NUM('Meshes in the DNA.'),
      ancestorsAdded: NUM('Joints the closure added that the DNA\'s own LOD lists lacked.'),
      dnaBytes: NUM('Size of the DNA written.'),
      jointsAnimationRemoved: NUM('Joints pruned at every LOD, whose animation DNACalib removed.'),
      cooking: BOUNDARY('useOptimizedCooking, initMicrosFromDna, initMicrosFromCookedState, speedup, stateBytes, builtPrecision, restoredPrecision (float or half), restoredExactGap, precisionMovedCm (per LOD).'),
      inputs: BOUNDARY('Input columns by kind: curveControls, driverJointControls, psdControls, mlControls, rbfControls.'),
      skeletalMeshPath: STR('The skeletal mesh built (with skeletalMeshPath).'),
      lodSync: ROWS('With skeletalMeshPath: per LOD dnaJoints, meshBones, missing.'),
      recommendedMapping: { type: 'array', items: { type: 'number' }, description: 'With skeletalMeshPath: the LOD sync mapping the mesh should follow.' },
      changedAssets: NAMES('Assets written.'),
      seconds: NUM('Time taken, s.'),
    },
    outputRequired: ['verdict', 'rules', 'lods'],
    effect: 'write', latency: 'long-running', resources: 'high', behavior: { longRunning: true }, editorStates: ['edit'],
    exampleInput: { action: 'compile_rig_profile', archetype: 'face', tolerance: 0.01, lodGrowth: 2 },
    exampleOutput: { success: true, message: 'Profiled MH_SKM_Face into /Game/MetaHumans/DNA/DNA_MH_SKM_Face_Profile.DNA_MH_SKM_Face_Profile: 8 LODs pruned within tolerance, every rule held.', assetPath: '/Game/MetaHumans/DNA/DNA_MH_SKM_Face_Profile.DNA_MH_SKM_Face_Profile', verdict: 'pass', failed: 0, rules: { deviation: { checked: 8, failed: 0, text: 'the pruned rig stays within each LOD\'s tolerance of the original on every sample' } }, lods: [{ lod: 0, tolerance: 0.01, maxJointDeviation: 0.004, animatedJointsBefore: 600, animatedJointsAfter: 540 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.verify_rig_performance`, action: 'verify_rig_performance', family: F, plugins: ['RigLogic'],
    topics: ['metahuman rig check', 'eyelid eyeball intersection', 'lip teeth intersection', 'facial control saturation', 'riglogic cpu budget', 'lod sync metahuman', 'agonist antagonist controls'],
    summary: 'Check a MetaHuman DNA rig through RigLogic. Give exactly one source: archetype, dnaPath or dnaAssetPath. Expressions are the GUI controls swept from rest (0) to each end of their GUI-to-raw range, each end one expression, through the DNA\'s own GUI-to-raw mapping and corrective (PSD) stage. Responses are measured in cm: a joint\'s translation, its rotation as the chord it moves the farthest point it carries (along its axis), its scale change times that reach, and a blend shape channel\'s weight times its largest vertex delta. Raw controls take the ranges RigLogic\'s anim node feeds them: curves in [0, 1], driver-joint quaternion components in [-1, 1]. Checks (checks, default all that apply): expressions, with rule saturation (a sweep, steps steps, whose last part moves under 1% of its mean step for more than plateauLimit of its travel, default 0.25; controls that drive nothing are listed as inert) and rule agonistConflict (two expressions of different controls whose responses point apart, cosine below -cosLimit (default 0.5), and which together cancel at least cancelLimit (default 0.9) of the larger, measured by setting both). contact, with rules eyelidContact and lipContact: skin vertices within zoneRadius (default 0.5 cm) of the eye or teeth meshes at rest and in front of them (+Z, the front of a DNA in its source space: the lids over the eyeballs and the lips over the teeth, not the socket or the mouth behind) form each zone. Over every expression, samples random settings and the performance\'s frames, the skin and its target are deformed by linear blend skinning plus blend shapes, and each zone vertex\'s signed depth (to twice zoneRadius) is taken against the target\'s nearest triangles, found in a uniform spatial hash (signed by the face normal or the pseudo-normal of a shared edge or corner, faces wound outward as the DNA winds them: the teeth are open shells). A pose fails when a vertex goes deeper than at rest by more than contactTolerance (default 0.05 cm). Meshes are found by name (head, eyeLeft/eyeRight, teeth) unless skinMeshes, eyeMeshes or teethMeshes name them. budget, with rules crowdBudget and animNodeDrives: per LOD the p95 cycles (Cycles64) of one frame of face animation over samples random settings (or the performance\'s frames), each frame timed as the fastest of 5 runs: RigLogic\'s own anim node (FAnimNode_RigLogic: curves into raw controls, driver joints, RigLogic, then joints and blend shape and animated map curves out) evaluated on the LOD\'s bones of skeletalMeshPath (or, with none, of a transient skeleton of the DNA\'s joints) plus the component-space pose the mesh is skinned from; the crowd (characters per LOD, default one at LOD 0) costs sum(crowd[l] x p95[l]) within budgetMs (default 1 ms). RigLogic\'s Calculate alone is reported beside it; GPU skinning and morph blending are not CPU work and are not counted. animNodeDrives fails a LOD where the anim node moves no bone though the DNA animates joints there. liveLink, with rules liveLinkCoverage (every curve-fed control of the rig is among the properties a MetaHuman Live Link Face subject streams: the raw controls of MetaHuman\'s GUI-to-raw conversion) and liveLinkDrive (liveLinkSamples random frames streamed through Live Link\'s remap asset, ULiveLinkRemapAsset, into the anim node pose the face exactly as the same values set as curves). performancePath names a MetaHuman Performance (MetaHuman Animator) whose processed frames (its raw control curves) drive contact and the budget, at most performanceFrames spread over the take, with rules performanceCoverage (every curve-fed control of the rig among its curves) and performanceRange (every value within its control\'s range, where the anim node would clamp it); a performance with no processed frames is refused PERFORMANCE_NOT_PROCESSED. lodSync, with skeletalMeshPath: rules lodCount (as many LODs as the DNA), lodBones (every joint the DNA lists at a LOD is a bone the mesh keeps at that LOD) and lodExtraBones (no DNA joint kept as a bone at a LOD that neither lists it nor needs it as a parent). With actorName, rule lodSyncMapping checks the actor\'s LOD sync component: its custom LOD mapping for the component that renders the mesh (or one to one) covers every synced LOD, starts at 0, never decreases and stays within the mesh\'s LODs. The mapping to follow is reported as recommendedMapping.',
    whenToUse: ['A MetaHuman (archetype, custom DNA or a profiled one) must be checked before shipping: expressions that saturate or fight, eyelids or lips passing through the eyes or teeth, RigLogic cost for a crowd, and its LOD pyramid against the skeletal mesh and LOD sync setup.'],
    whenNotToUse: ['Making the rig cheaper (compile_rig_profile).', 'Checking an animation\'s facial curves (verify_facial_animation).'],
    inputProps: {
      ...SOURCE,
      checks: { type: 'array', items: { type: 'string', enum: ['expressions', 'contact', 'budget', 'liveLink', 'lodSync'] }, description: 'Checks to run (default expressions, contact, budget, liveLink, and lodSync with skeletalMeshPath).' },
      skeletalMeshPath: STR('The skeletal mesh built from this DNA: for lodSync, and the mesh the budget and liveLink run the anim node on.'),
      performancePath: STR('A MetaHuman Performance (MetaHuman Animator) whose processed frames drive contact and the budget.'),
      performanceFrames: { type: 'integer', minimum: 1, maximum: 4096, description: 'Most performance frames used, spread over the take (default 256).' },
      liveLinkSamples: { type: 'integer', minimum: 1, maximum: 256, description: 'Random frames streamed through Live Link for liveLinkDrive (default 16).' },
      actorName: STR('An actor in the editor level whose LOD sync component and skeletal mesh component (rendering skeletalMeshPath) are checked; one in a level outside the caller\'s paths answers ACTOR_NOT_FOUND, as a missing one does.'),
      lod: { type: 'integer', minimum: 0, maximum: 15, description: 'LOD the contact check runs at (default 0).' },
      steps: { type: 'integer', minimum: 2, maximum: 256, description: 'Steps per expression sweep (default 16).' },
      plateauLimit: { type: 'number', minimum: 0, maximum: 1, description: 'Largest share of a sweep that may be a plateau (default 0.25).' },
      cosLimit: { type: 'number', minimum: 0, maximum: 1, description: 'Pairs whose responses have a cosine below -cosLimit are measured together (default 0.5).' },
      cancelLimit: { type: 'number', minimum: 0, maximum: 1, description: 'Share of the larger response a pair may cancel before it is a conflict (default 0.9).' },
      zoneRadius: { type: 'number', minimum: 0.01, maximum: 10, description: 'Zone distance from the eye or teeth mesh at rest, cm (default 0.5).' },
      contactTolerance: { type: 'number', minimum: 0, maximum: 10, description: 'Extra depth allowed beyond rest, cm (default 0.05).' },
      skinMeshes: NAMES('DNA mesh names of the skin (default the one named head).'),
      eyeMeshes: NAMES('DNA mesh names of the eyes (default eyeLeft, eyeRight).'),
      teethMeshes: NAMES('DNA mesh names of the teeth (default teeth).'),
      samples: { type: 'integer', minimum: 1, maximum: 1024, description: 'Random settings for contact and budget (default 64).' },
      seed: { type: 'integer', minimum: 0, description: 'Random seed (default 1).' },
      crowd: { type: 'array', items: { type: 'integer', minimum: 0 }, maxItems: 16, description: 'Characters per LOD (default [1]).' },
      budgetMs: { type: 'number', minimum: 0, maximum: 1000, description: 'Face animation budget for the crowd per frame, ms (default 1).' },
    },
    required: [], requiredOneOf: ['archetype', 'dnaPath', 'dnaAssetPath'],
    outputProps: {
      source: STR('What was read.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
      failed: NUM('Rule failures.'),
      rules: BOUNDARY('saturation, agonistConflict, eyelidContact, lipContact, crowdBudget, animNodeDrives, liveLinkCoverage, liveLinkDrive, performanceCoverage, performanceRange, lodCount, lodBones, lodExtraBones, lodSyncMapping: each {checked, failed, text} for the checks run.'),
      checks: NAMES('Checks run.'),
      expressions: BOUNDARY('expressions, responsive, inert, plateaus [{expression, saturatesAt, deadFraction}], pairsMeasured, conflicts [{a, b, cosine, cancelled}].'),
      contact: ROWS('Per zone: zone, targets, vertices, worstPenetration (cm beyond rest), worstAt, poses, failedSamples, failedVertices, failedExpressions, failedRandom, insideAtRest, worstExpressions.'),
      skinMesh: STR('The skin mesh the contact check used.'),
      budgetLods: ROWS('Per LOD: lod, p95Micros (the face through the anim node), p95MicrosRigLogic, bones, bonesMoved, characters, charactersWithinBudget.'),
      crowdMicros: NUM('The crowd\'s face animation cost per frame, us.'),
      crowdMicrosRigLogic: NUM('The crowd\'s RigLogic Calculate cost per frame, us.'),
      budgetMesh: STR('The mesh the budget ran the anim node on.'),
      budgetFrames: STR('What the budget sampled.'),
      liveLink: BOUNDARY('streamedProperties, curveControls, unfedControls, unfed, unusedProperties, unused, samples, worstGap.'),
      performance: BOUNDARY('performance, frames, processedFrames, framesUsed, unsetControls, curvesWithoutControl, valuesOutsideRange, worstOutside, worstOutsideCurve.'),
      inputs: BOUNDARY('Input columns by kind: curveControls, driverJointControls, psdControls, mlControls, rbfControls.'),
      lodSync: ROWS('Per LOD: lod, dnaJoints, meshBones, missing.'),
      skeletalMesh: STR('The skeletal mesh checked.'),
      lodSyncMapping: { type: 'array', items: { type: 'number' }, description: 'The mapping the LOD sync component applies to the mesh.' },
      recommendedMapping: { type: 'array', items: { type: 'number' }, description: 'The mapping the mesh should follow.' },
      joints: NUM('Joints.'),
      lods: NUM('LODs.'),
      guiControls: NUM('GUI controls.'),
      rawControls: NUM('Raw controls.'),
      blendShapeChannels: NUM('Blend shape channels.'),
      meshes: NUM('Meshes.'),
      seconds: NUM('Time taken, s.'),
    },
    outputRequired: ['verdict', 'rules', 'checks'],
    effect: 'read', latency: 'long-running', resources: 'high', behavior: { longRunning: true }, editorStates: ['edit'],
    exampleInput: { action: 'verify_rig_performance', archetype: 'face', crowd: [2, 4, 8, 16], budgetMs: 1 },
    exampleOutput: { success: true, message: 'Checked MH_SKM_Face (expressions, contact, budget): every rule held.', verdict: 'pass', failed: 0, checks: ['expressions', 'contact', 'budget'], rules: { crowdBudget: { checked: 1, failed: 0, text: 'the crowd costs 410.0 us of face animation a frame' } }, crowdMicros: 410 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.process_face_performance`, action: 'process_face_performance', family: F, plugins: ['MetaHuman'],
    topics: ['metahuman animator audio', 'speech to face animation', 'audio driven facial animation', 'metahuman performance from audio', 'lip sync metahuman', 'process metahuman performance'],
    summary: 'Make a MetaHuman Performance (MetaHuman Animator, plugin MetaHuman) from a sound wave and process it with MetaHuman Animator\'s own audio pipeline (Speech2Face\'s neural models on NNE\'s CPU runtime), so its frames of raw control curves can drive verify_rig_performance (performancePath). The performance is set up through its own setters: input type Audio, the sound wave, generateBlinks and downmixChannels, blocking processing; then StartPipeline runs to completion on the editor\'s thread and the asset is saved. A performance already at outputPath is reprocessed in place, in one undo step; any other asset there is refused ASSET_EXISTS. Refused PLUGIN_DISABLED while MetaHuman Animator is off (system_control enable_plugin MetaHuman, then restart), CONTENT_MISSING when its default face animation solver (/MetaHuman/Solver/GenericFaceAnimationSolver) is not installed, CANNOT_PROCESS when MetaHuman Animator cannot take the audio, and PROCESSING_FAILED when the run starts no pipeline or yields no animated frame. An engine whose performance lacks the Audio input or a call the action makes (refused naming what it lacks), CONTENT_MISSING and a run already in progress are asked before the performance is touched; a refusal after the setters, a failed save (SAVE_FAILED) included, takes the undo step back, and a performance the call made is removed.',
    whenToUse: ['A MetaHuman face must be checked against real speech animation: process the audio here, then pass the performance to verify_rig_performance as performancePath.'],
    whenNotToUse: ['Footage (depth or mono video) performances, which need a capture and an identity.', 'Checking the rig itself (verify_rig_performance).'],
    inputProps: {
      audioPath: STR('The sound wave to animate from (for example /MetaHuman/TestData/Audio/I_Am_MetaHuman).'),
      outputPath: STR('The MetaHuman Performance written, a /Game package path; a performance there is reprocessed.'),
      generateBlinks: { type: 'boolean', description: 'Add blinks to the speech animation (default true).' },
      downmixChannels: { type: 'boolean', description: 'Mix a multi-channel sound to one before processing (default true).' },
    },
    required: ['audioPath', 'outputPath'],
    outputProps: {
      performancePath: STR('The performance written.'),
      audioPath: STR('The sound wave processed.'),
      replaced: { type: 'boolean', description: 'A performance was already there and was reprocessed.' },
      audioSeconds: NUM('Length of the sound, s.'),
      frames: NUM('Frames in the performance.'),
      processedFrames: NUM('Frames with animation curves.'),
      curves: NUM('Control curves on a processed frame.'),
      processSeconds: NUM('Time MetaHuman Animator took, s.'),
      undo: BOUNDARY('What editor undo takes back of a performance that was there: the reprocessing is one step {undoable, transactionScope}. Absent for a new one.'),
      changedAssets: NAMES('Assets written.'),
      seconds: NUM('Time taken, s.'),
    },
    outputRequired: ['performancePath', 'frames', 'processedFrames'],
    effect: 'write', latency: 'long-running', resources: 'high', behavior: { longRunning: true }, editorStates: ['edit'],
    exampleInput: { action: 'process_face_performance', audioPath: '/MetaHuman/TestData/Audio/I_Am_MetaHuman', outputPath: '/Game/MetaHumans/Performances/MHP_Speech' },
    exampleOutput: { success: true, message: 'Processed /Game/MetaHumans/Performances/MHP_Speech.MHP_Speech from I_Am_MetaHuman: 150 of 150 frames animated on 251 control curves.', performancePath: '/Game/MetaHumans/Performances/MHP_Speech.MHP_Speech', frames: 150, processedFrames: 150, curves: 251 },
  }),
];
