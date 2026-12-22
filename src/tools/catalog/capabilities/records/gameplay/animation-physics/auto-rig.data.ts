/**
 * Auto-rigging records: solve_skin_weights (bounded biharmonic weights over the mesh's solid), fit_skeleton (joints
 * moved onto the medial axis), audit_skin_weights (a skin proved by rules and a range-of-motion sweep) and
 * assemble_modular_rig (a Modular Control Rig built from the skeleton's own limbs), answered by
 * the EngineWireCharacter domain pack (plugins/EngineWire/Source/EngineWireCharacter/Private/Rig/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'auto_rig';
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const NAMES = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const MESH = STR('The skeletal mesh (LOD 0 source data). Writes need it under /Game.');

const SWEEP_INPUT: Record<string, JsonObject> = {
  sweep: { type: 'boolean', description: 'Run the range-of-motion sweep (default true).' },
  range: { type: 'string', enum: ['anatomical', 'uniform'], description: 'anatomical (default): each bone posed to the ends of its body class\'s range (flexion, abduction, twist about its own joint frame: knee and elbow as hinges, the spine, neck, limbs, hands, feet and tails by normal human ranges); uniform: every bone bent bendDeg about two axes across it and twisted twistDeg.' },
  bendDeg: { type: 'number', minimum: 1, maximum: 170, description: 'range uniform: each swept bone is bent this far both ways about two axes across it (default 60).' },
  twistDeg: { type: 'number', minimum: 0, maximum: 170, description: 'range uniform: and twisted this far both ways about itself (default 45).' },
  maxVolumeChange: { type: 'number', minimum: 0, description: 'Share of a bone region\'s volume a pose may lose or gain (default 0.2).' },
  maxFoldShare: { type: 'number', minimum: 0, maximum: 1, description: 'Share of a bone region\'s triangles a pose may turn over (default 0.005).' },
  maxStretch: { type: 'number', minimum: 1, maximum: 100, description: 'An edge a pose stretches past this ratio of its rest length is torn (default 3).' },
  maxTornShare: { type: 'number', minimum: 0, maximum: 1, description: 'Share of a bone region\'s triangles a pose may tear (default 0.005).' },
  maxNewIntersections: { type: 'integer', minimum: 0, description: 'Triangle crossings a pose may add over the reference pose within one side of the bent joint (default 0). Crossings between the side the bone carries and the rest are the bend closing (skin pressing on skin) and are reported as contactCrossings, not counted.' },
  selfIntersections: { type: 'boolean', description: 'Test every pose for faces pushed through each other (BVH triangle tests; default true).' },
  sweepBones: NAMES('Bones to sweep (default every bone weighting at least 0.2% of the vertices).'),
  maxLeakShare: { type: 'number', minimum: 0, maximum: 1, description: 'Share of vertices allowed to have a dominant bone they cannot see through the solid (default 0.01).' },
  symmetryTolerance: { type: 'number', minimum: 0, maximum: 1, description: 'Mean weight difference allowed between mirror vertices on mirror bones, where the mesh is symmetric (default 0.02).' },
};

const PROOF: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
  failedRules: NUM('Rules that failed.'),
  rules: BOUNDARY('Each rule {checked, failed, text}: partition (weights sum to one), bounds (0 to 1), influences (at most maxInfluences), unweighted, leak (dominant bone visible through the solid), symmetry (mirror vertices weighted alike, where the mesh is symmetric), rom_volume, rom_folds, rom_tears (edges stretched past maxStretch), rom_self_intersection (the sweep).'),
  rom: ROWS('One per swept bone: bone, class (its anatomical class, when range is anatomical), regionTriangles, volumeChange (worst pose), foldShare, tornShare, maxStretch, newCrossings (within one side of the joint), contactCrossings (the two sides meeting), failsAt (the first pose that broke a rule, e.g. "flex +110").'),
  range: STR('anatomical or uniform: how the sweep posed the bones.'),
  againstReference: { type: 'boolean', description: 'The rom rules also allowed each bone what the previous skin did in the same poses.' },
  poses: NUM('Poses the sweep skinned.'),
  leakShare: NUM('Share of vertices that cannot see their dominant bone through the solid.'),
  symmetryError: NUM('Mean weight difference between mirror vertices on mirror bones.'),
  mirrorAxis: STR('The mesh\'s mirror plane axis (x, y or z), when it is symmetric.'),
  vertices: NUM('Vertices checked.'),
  maxInfluencesSeen: NUM('The most influences any vertex has.'),
};

export const AUTO_RIG_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.solve_skin_weights`, action: 'solve_skin_weights', family: F,
    topics: ['auto skin weights', 'bounded biharmonic weights', 'automatic skinning', 'skin a mesh to its skeleton', 'rig a character automatically', 'paint weights automatically', 'bbw skinning'],
    summary: 'Skin a skeletal mesh to its own skeleton by bounded biharmonic weights (Jacobson et al. 2011). The solid the surface encloses is voxelized by fast winding number (resolution cells along its longest side; neighbouring cells join only where the path between them stays inside, so fingers a cell apart stay apart). Each handle bone (default every bone whose joint is inside the solid, or bones) is fixed to 1 on its own segments and 0 on every other bone\'s, and its weight elsewhere minimizes the squared Laplacian over the solid within 0 to 1 (ADMM on one sparse LDLT factorization shared by every bone). Vertices take the weights of the cells around them that they can see through the solid, normalized, the strongest maxInfluences kept and those under minWeight dropped. Where the mesh is mirror symmetric (symmetric, default true) every weight is averaged with its mirror vertex\'s on the mirror bone, so both sides match exactly. Written into the mesh\'s source data (or skin weight profile), rebuilt (morph targets only its render data has are asked about before the solve: RENDER_ONLY_MORPHS unless dropRenderOnlyMorphs), read back and proved by the audit_skin_weights rules and range-of-motion sweep, each bone held to the absolute limits or to the mesh\'s previous skin in the same poses (againstPrevious). dryRun solves and proves without writing.',
    whenToUse: ['A skeletal mesh needs skin weights that follow its shape: a new character, a mesh whose weights bleed across limbs, a creature with a non-standard skeleton.'],
    whenNotToUse: ['Weights are to be copied from another mesh (copy_weights) or mirrored (mirror_weights) as they are.', 'Only the engine\'s quick smooth binding is wanted (auto_skin_weights).'],
    inputProps: {
      skeletalMeshPath: MESH,
      resolution: { type: 'integer', minimum: 16, maximum: 160, description: 'Cells along the solid\'s longest side (default 64): finer resolves thinner parts and costs more.' },
      maxInfluences: { type: 'integer', minimum: 1, maximum: 8, description: 'Influences kept per vertex (default 4).' },
      minWeight: { type: 'number', minimum: 0, maximum: 0.5, description: 'Influences under this are dropped (default 0.01).' },
      maxIterations: { type: 'integer', minimum: 1, maximum: 5000, description: 'ADMM iterations per bone at most (default 400).' },
      symmetric: { type: 'boolean', description: 'Mirror the weights exactly where the mesh is symmetric (default true).' },
      bones: NAMES('The handle bones (default every bone whose joint is inside the solid).'),
      excludeBones: NAMES('Bones that get no weight.'),
      profile: STR('A skin weight profile to write into instead of the default weights (UE 5.4+).'),
      dryRun: { type: 'boolean', description: 'Solve and prove without writing (default false).' },
      dropRenderOnlyMorphs: { type: 'boolean', description: 'The write rebuilds the mesh from its source data, which deletes morph targets only its render data has. Without true, a mesh with any is refused with RENDER_ONLY_MORPHS naming them before the solve, and nothing changes (default false). dryRun never asks.' },
      againstPrevious: { type: 'boolean', description: 'When the mesh already has a skin, a swept bone also passes a range-of-motion rule by deforming no worse than that skin does in the same poses (default true). Each rom row then carries the previous skin\'s reference measures.' },
      audit: { type: 'boolean', description: 'Prove the result (default true).' },
      save: { type: 'boolean', description: 'Save the mesh after writing (default true). A save that fails is SAVE_FAILED, with the proof; the weights stay in the editor, unsaved.' },
      ...SWEEP_INPUT,
    },
    required: ['skeletalMeshPath'],
    outputProps: {
      skeletalMeshPath: STR('The mesh skinned.'),
      handles: NAMES('Bones that got a weight function.'),
      vertices: NUM('Vertices skinned.'),
      cells: NUM('Cells of the solid.'),
      freeCells: NUM('Cells solved for.'),
      handleCells: NUM('Cells fixed by a bone.'),
      droppedCells: NUM('Cells in pieces of the solid no bone reaches.'),
      unreachedVertices: NUM('Vertices that saw no cell and took the nearest.'),
      maxBoundViolation: NUM('How far the unbounded biharmonic weights left 0 to 1 before ADMM bounded them.'),
      admmIterations: NUM('The most ADMM iterations a bone needed.'),
      admmResidual: NUM('The largest ADMM residual left.'),
      factorSeconds: NUM('Time to factor the system.'),
      solveSeconds: NUM('Time to solve every bone.'),
      mirrorMatched: NUM('Share of vertices with a mirror image.'),
      written: { type: 'boolean', description: 'The weights were written.' },
      morphTargetsDropped: NAMES('Morph targets only the render data had, removed by the rebuild (only with dropRenderOnlyMorphs true).'),
      saved: { type: 'boolean', description: 'The mesh was saved.' },
      proof: BOUNDARY('The audit of the weights the mesh holds after the write (audit_skin_weights).'),
      seconds: NUM('Time the whole call took.'),
      ...PROOF,
    },
    outputRequired: ['skeletalMeshPath', 'handles'],
    effect: 'write', latency: 'interactive', resources: 'high', editorStates: ['edit'],
    exampleInput: { action: 'solve_skin_weights', skeletalMeshPath: '/Game/Characters/SKM_Hero', resolution: 72 },
    exampleOutput: { success: true, message: 'Bounded biharmonic weights for 41 bones over 21890 cells of SKM_Hero: pass', skeletalMeshPath: '/Game/Characters/SKM_Hero.SKM_Hero', handles: ['pelvis', 'spine_01'], verdict: 'pass', mirrorAxis: 'x', symmetryError: 0.001 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.fit_skeleton`, action: 'fit_skeleton', family: F,
    topics: ['fit skeleton to mesh', 'center joints in the mesh', 'embed skeleton', 'medial axis skeleton', 'joints outside the mesh', 'fix bone placement'],
    summary: 'Move a skeletal mesh\'s joints onto the medial axis of its solid. The solid is voxelized by fast winding number and its exact Euclidean distance transform taken (Felzenszwalb-Huttenlocher); each joint inside the solid moves, within its cross-section across the bone (the solid\'s slab one cell thick through the joint, flooded through joined cells), to the centroid of that cross-section, where the medial axis of a limb crosses it (the distance ridge itself bends off to the corners near a limb\'s end), keeping its place along the bone and at most maxMove (default the local radius). Joints outside the solid (a root on the floor, IK targets) stay. A junction joint (a hip or shoulder where a limb meets the trunk) has a cross-section that is a slice of the trunk, not the limb (less round than maxSectionRatio, default 1.3: its RMS radius over an equal-area disk\'s, 1.3 being a 3:1 ellipse; or an area over its square times the limb\'s own section halfway down): it moves instead onto the limb\'s medial axis extended into the trunk (the line through the limb\'s section centres a third and two thirds of the way down), or stays when no limb hangs from it (the pelvis, the head); these are listed in junctions. Mirror joints are kept exact mirror images where the mesh is symmetric; with bones, only those joints move, and a pair is mirrored only when both sides are named. maxMove caps each joint\'s final move, after mirroring. The mesh\'s reference pose is rewritten with each bone\'s rotation kept (the mesh is not moved: at rest it looks the same) and the skeleton\'s updated from it (updateSkeleton) in one undo step, saved after, and the joints read back. A skeleton that is engine content or outside the caller\'s paths is refused before anything changes (ENGINE_CONTENT, PATH_NOT_PERMITTED): pass updateSkeleton false to fit the mesh alone. dryRun reports without writing. Run solve_skin_weights after, since the weights follow the bones.',
    whenToUse: ['A skeleton was placed by hand or retargeted and its joints sit off-centre or outside the limbs.', 'Before skinning a mesh whose skeleton came from another body.'],
    whenNotToUse: ['A single bone must be placed exactly (set_bone_transform).'],
    inputProps: {
      skeletalMeshPath: MESH,
      resolution: { type: 'integer', minimum: 16, maximum: 200, description: 'Cells along the solid\'s longest side (default 96).' },
      maxMove: { type: 'number', minimum: 0, description: 'The farthest a joint may move in all, after mirroring, in cm (default the solid\'s radius there). A mirror pair is placed as exact images within both caps, nearest the average of its two fits; a pair no placement mirrors within both (it lies further from mirror images than the caps together allow) stays where it was and is listed in unmirrored, as does a joint whose nearest image is paired with another joint (pairs are one to one).' },
      maxSectionRatio: { type: 'number', minimum: 1, maximum: 100, description: 'A joint whose cross-section is less round than this (RMS radius over an equal-area disk\'s), or has an area over its square times the limb\'s own section halfway down, is a junction (where a limb meets the trunk), fitted to the limb\'s extended axis instead (default 1.3).' },
      symmetric: { type: 'boolean', description: 'Keep mirror joints mirror images (default true); with bones, only pairs whose both sides are named.' },
      bones: NAMES('Fit only these joints; no other joint moves.'),
      updateSkeleton: { type: 'boolean', description: 'Update the skeleton asset\'s reference pose from the mesh too (default true). A skeleton that is engine content or outside the caller\'s paths is refused before anything changes (ENGINE_CONTENT, PATH_NOT_PERMITTED); false fits the mesh alone.' },
      dryRun: { type: 'boolean', description: 'Report the fit without writing (default false).' },
      save: { type: 'boolean', description: 'Save the mesh and skeleton after writing (default true). A save that fails is SAVE_FAILED, naming the asset not saved; the fit stays in the editor, one undo step.' },
    },
    required: ['skeletalMeshPath'],
    outputProps: {
      skeletalMeshPath: STR('The mesh fitted.'),
      bones: ROWS('Each joint fitted: bone, moved (cm), radius (the medial ball there), joint {x, y, z} in the mesh\'s space, section {roundness, inscribedRadius, areaOverLimb (its area over the limb\'s own section halfway down), junction}.'),
      junctions: NAMES('Junction joints (their cross-section is a slice of the trunk): moved onto their limb\'s axis extended, or left in place when no limb hangs from them.'),
      unmirrored: NAMES('Mirror joints left where they were: no placement keeps the pair exact mirror images within both caps, or the joint\'s nearest image is paired with another joint.'),
      fitted: NUM('Joints fitted.'),
      maxMoved: NUM('The largest move, in cm.'),
      cells: NUM('Cells of the solid.'),
      written: { type: 'boolean', description: 'The reference pose was rewritten.' },
      skeletonUpdated: { type: 'boolean', description: 'The skeleton asset\'s reference pose was updated.' },
      skeletonSaved: { type: 'boolean', description: 'The skeleton was saved.' },
      undo: BOUNDARY('What editor undo takes back: the mesh and skeleton edit is one step {undoable, transactionScope}. Absent when nothing was written.'),
      readBackError: NUM('The farthest a joint read back from where it was fitted, in cm.'),
      saved: { type: 'boolean', description: 'The mesh was saved.' },
    },
    outputRequired: ['skeletalMeshPath', 'fitted'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'fit_skeleton', skeletalMeshPath: '/Game/Characters/SKM_Hero' },
    exampleOutput: { success: true, message: '38 joints of SKM_Hero fitted to the medial axis (largest move 2.41 cm)', skeletalMeshPath: '/Game/Characters/SKM_Hero.SKM_Hero', fitted: 38, maxMoved: 2.41, written: true, readBackError: 0.0 },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_skin_weights`, action: 'audit_skin_weights', family: F,
    topics: ['check skin weights', 'skinning problems', 'weights bleeding', 'candy wrapper twist', 'mesh collapses when bending', 'range of motion test', 'skin deformation check'],
    summary: 'Prove a skeletal mesh\'s skin (LOD 0 source weights, or a profile). It only reads. Rules: partition (weights sum to one), bounds, influences (at most maxInfluences, default 8), unweighted vertices, leak (a vertex whose dominant bone it cannot see along a straight path through the solid, by winding number: a hand\'s weight on the thigh it rests by), symmetry (mirror vertices weighted alike on mirror bones, where the mesh is symmetric). Then the headless range-of-motion sweep: the skeleton is read as a body (spine, neck, arms, legs, fingers, tails; forward from the feet, lateral across the mirror plane) and every bone weighting enough vertices is posed to the ends of its class\'s anatomical range about its own joint frame (flexion, abduction, twist; knees, elbows and fingers as hinges), or with range uniform bent bendDeg both ways about two axes and twisted twistDeg. The mesh is skinned by linear blend skinning in each pose and each pose measured: the volume of the bone\'s region about its joint (rom_volume: candy-wrapper collapse, bulges), triangles turned over against their bone\'s rotation (rom_folds), edges stretched past maxStretch times their rest length (rom_tears: a seam between parts on bones that move apart), and new faces pushed through each other within one side of the joint (rom_self_intersection, BVH triangle tests against the reference pose; the carried side meeting the rest as the bend closes is contact, reported apart). One row per bone names the first pose that broke a rule.',
    whenToUse: ['Skin weights must be checked before a character ships or is animated: bleeding, missing weights, collapse when bent or twisted, interpenetration.'],
    whenNotToUse: ['The weights must be made (solve_skin_weights).'],
    inputProps: {
      skeletalMeshPath: STR('The skeletal mesh.'),
      profile: STR('A skin weight profile to audit instead of the default weights (UE 5.4+).'),
      maxInfluences: { type: 'integer', minimum: 1, maximum: 12, description: 'Influences allowed per vertex (default 8).' },
      ...SWEEP_INPUT,
    },
    required: ['skeletalMeshPath'],
    outputProps: { skeletalMeshPath: STR('The mesh audited.'), ...PROOF },
    outputRequired: ['skeletalMeshPath', 'verdict', 'rules'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_skin_weights', skeletalMeshPath: '/Game/Characters/SKM_Hero', bendDeg: 90 },
    exampleOutput: { success: true, message: 'Skin audit of SKM_Hero: fail (1 rules failed)', skeletalMeshPath: '/Game/Characters/SKM_Hero.SKM_Hero', verdict: 'fail', failedRules: 1, rules: { partition: { checked: 9102, failed: 0 }, rom_volume: { checked: 18, failed: 1 } }, rom: [{ bone: 'lowerarm_l', volumeChange: 0.31, failsAt: 'twist +' }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.assemble_modular_rig`, action: 'assemble_modular_rig', family: F, plugins: ['ControlRig'],
    topics: ['auto rig control rig', 'modular control rig from skeleton', 'build a control rig automatically', 'rig a character with modules', 'animation controls for a skeleton', 'ik controls for arms and legs'],
    summary: 'Build a Modular Control Rig for a skeletal mesh from its own skeleton (UE 5.6+). The bone tree is classified by shape, not names: the deform bones are those whose joints lie inside the mesh\'s solid (winding number); the hips are where the root-most deform bone\'s largest subtree first splits into three or more chains; the hips\' largest subtree is the spine up to the bone it branches at (the chest; a branch reaches at least a third as far as the longest child, so twist and corrective helpers on a limb do not split it); subtrees reaching down are legs, the rest tails; at the chest the subtree reaching farthest along the spine is the neck and the others arms (front legs when the spine lies level), an arm\'s short first bone a shoulder, the chains a hand branches into fingers; any other chain gets the generic chain module. Each chain gets the engine\'s module for it (Spine, Neck, Shoulder, Arm, Leg, Finger, Tail, Chain; a quadruped\'s AnimalSpine, AnimalNeck and HindLeg for all four legs) under a Root module whose left axis is set from the skeleton (leftAxis). Its primary connector goes to the chain\'s first bone where the rules allow, else to the parent module\'s socket named for the chain or what it hangs from, on its side, nearest; its bone connectors by role (start, knees, foot, end, pelvis, chest) to the bones the classification found, the rest by the module\'s own rules; its parent control to a control (not an animation channel) of the module holding the chain\'s nearest ancestor bone, nearest where the chain starts, on the module\'s side. Then each module is calibrated against the rest pose on a fresh rig over the bones it carries: settings measured from the skeleton (the bone axis its chain points down, the knee\'s bend axis for the secondary, controls kept in their bones\' frames, a spline spine\'s hips at the pelvis where the pelvis lies on its line) and the next few parent controls of the same module are each tried and kept only where they bring the untouched rig closer to the reference pose (calibration rows: proposal, restBefore, restWith, kept); moduleSettings apply after. Every module asset the chains need is loaded before anything is made, and the rig is made straight at outputPath with the mesh\'s bones and curves. A module whose primary or required connectors find no target is taken out again with every module under it. The rig is compiled and proved headless on a fresh instance: every module built, every required connector resolved, controls built, the reference pose held when untouched (to 0.001 cm and 0.1 degrees over the skeleton\'s bones; restDrift names the bones furthest off), and each module driving its own bones (any one of its animation controls, moved and turned, moving its chain). A spline spine (AnimalSpine) keeps a residual of its own between its controls that no setting removes; restDrift shows it. A failed rest_pose or drive rule keeps the rig (saved unless save is false) with verdict fail. Refused with nothing made: INVALID_PATH (outside /Game), ENGINE_CONTENT, PATH_NOT_PERMITTED, ASSET_ALREADY_EXISTS, NO_CHAINS, CONTENT_MISSING (a module asset this engine install lacks or that does not compile, named with the packages it uses that are missing). Refused at or after creation: CREATION_FAILED (the engine made no rig, or made it at another path), NOT_MODULAR, ASSEMBLY_INCOMPLETE (a module not built, a connector unresolved or no controls; its modules rows and proof come back as the error\'s detail): a rig made is deleted again, and one the editor will not delete stays, unsaved, named in the error.',
    whenToUse: ['A character or creature needs animation controls (FK, IK) without building a rig by hand.', 'A rig for a new skeleton, to animate in Sequencer.'],
    whenNotToUse: ['An empty rig to build by hand (create_control_rig).', 'A rig exists and needs edits (edit_control_rig).'],
    inputProps: {
      skeletalMeshPath: STR('The skeletal mesh to rig.'),
      outputPath: STR('Where the rig is made (default /Game/ControlRigs/CR_<mesh>): a new /Game asset path. Engine content, a path outside a restricted caller\'s prefixes and an asset already there are refused before anything is made (ENGINE_CONTENT, PATH_NOT_PERMITTED, ASSET_ALREADY_EXISTS).'),
      moduleSettings: { type: 'object', additionalProperties: { type: 'object', additionalProperties: { type: ['string', 'number', 'boolean'] } }, description: 'Settings per kind of module (animalspine, hindleg, tail, spine, leg, arm, neck, chain, ...): {kind: {setting: value}}, a setting named as the module\'s variable or Variable->Member, its value as Unreal text (a vector as (X=0,Y=0,Z=1)). They apply after the calibration, so they win; each module row lists them under settingsApplied.' },
      leftAxis: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'The body\'s left as [x, y, z] in component space, which the side modules read to know their side (default: the side the left-named bones are on, else Forward x Up).' },
      save: { type: 'boolean', description: 'Save the rig (default true).' },
    },
    required: ['skeletalMeshPath'],
    outputProps: {
      assetPath: STR('The rig.'),
      skeletalMeshPath: STR('The mesh rigged.'),
      chains: NUM('Chains found.'),
      modules: ROWS('One per module: module, kind (root, spine, neck, shoulder, arm, leg, finger, tail, chain, animalspine, animalneck, hindleg), bones, connectors [{connector, kind, target}], primaryConnected (the controller took the element picked for the primary connector), calibration [{proposal, settings, restBefore, restWith, kept}], parentControl (when calibration changed it), settingsApplied, settings (the module\'s editable settings as set), skipped (why the module is not in the rig: the controller refused it, its primary or required connectors found no target (named; it was taken out), or the module it hangs from was not built).'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule of the proof held.' },
      proof: BOUNDARY('rules {modules (the root and one per chain built; each one not built named with why), connectors, controls, rest_pose, drive} each {checked, failed, text}; controls; restError (cm), restTurnDeg, restWorstBone, restDrift [{bone, cm, deg, localAxis, parent}]; drive [{module, controls, movingControls (how many of its animation controls moved its chain), control (the one that moved it most), moved, turnedDeg, driven}].'),
      saved: { type: 'boolean', description: 'The rig was saved.' },
    },
    outputRequired: ['assetPath', 'verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'assemble_modular_rig', skeletalMeshPath: '/Game/Characters/SKM_Hero' },
    exampleOutput: { success: true, message: 'Modular rig CR_SKM_Hero: 18 modules over 17 chains, 96 controls; pass', assetPath: '/Game/ControlRigs/CR_SKM_Hero.CR_SKM_Hero', verdict: 'pass' },
  }),
];
