/**
 * Stylized rigging: compile_stylized_rig (free-form deformation lattices written as exact basis
 * morph targets), answered by the EngineWireCharacter domain pack
 * (plugins/EngineWire/Source/EngineWireCharacter/Private/Stylized/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'auto_rig';
const FACIAL = 'facial';
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const LATTICE: JsonObject = {
  type: 'object',
  additionalProperties: false,
  properties: {
    name: { type: 'string', description: 'The lattice\'s name (up to 32 letters and digits), in its morph targets\' names.' },
    bones: { type: 'array', items: { type: 'string' }, description: 'The box is fitted around the vertices these bones hold at least half of (default: the whole mesh).' },
    withChildren: { type: 'boolean', description: 'The bones\' subtrees count too (default true).' },
    points: { type: 'integer', minimum: 2, maximum: 8, description: 'Control points along each edge (default 4: a cubic lattice).' },
    continuity: { type: 'integer', minimum: 0, maximum: 1, description: 'For a box around part of the mesh: 0 keeps the outer layer of control points still (the surface is C0 where it leaves the box), 1 the outer two (C1). Default 0.' },
    padding: { type: 'number', minimum: 0, maximum: 1, description: 'The box grown by this share of each edge on both sides (default 0.05).' },
  },
  required: ['name'],
};


const CHAIN: JsonObject = {
  type: 'object',
  additionalProperties: false,
  properties: {
    name: STR('A name for the chain in the answer (default its start bone).'),
    start: STR('The chain\'s first bone.'),
    end: STR('Its last bone (a bone below start).'),
    stretch: { description: 'How much the chain stretches: a number for the whole clip, or [[time s, stretch], ...] keys, linear between them (1 = as the clip has it, 2 twice as long, 0.5 squashed to half; 0.1 to 10).' },
    velocity: { type: 'object', additionalProperties: false, properties: { gain: { type: 'number', minimum: 0, maximum: 10, description: 'Stretch per m/s of the chain\'s centre (default 0.15).' }, min: { type: 'number', minimum: 0.1, maximum: 1, description: 'Least stretch (default 1).' }, max: { type: 'number', minimum: 1, maximum: 10, description: 'Most stretch (default 1.6).' } }, description: 'Stretch by speed instead: s = clamp(1 + gain x speed in m/s, min, max), the speed the chain\'s centre moves in component space.' },
    axis: { type: 'string', enum: ['chord', 'motion'], description: 'What the chain stretches along: chord, its first joint to its last (default with stretch), or motion, the way its centre moves (default with velocity).' },
  },
  required: ['start', 'end'],
};


const SEGMENT: JsonObject = {
  type: 'object',
  additionalProperties: false,
  properties: {
    phoneme: STR('An ARPAbet phoneme (AA, B, UW1, ...; stress digits ignored; SIL or SP for silence) or a viseme (sil PP FF TH DD kk CH SS nn RR aa E ih oh ou).'),
    start: { type: 'number', minimum: 0, description: 'When it starts, s: no earlier than the one before ends.' },
    end: NUM('When it ends, s: after it starts.'),
  },
  required: ['phoneme', 'start', 'end'],
};
const LAYER: JsonObject = {
  type: 'object',
  additionalProperties: false,
  properties: {
    curves: { type: 'object', additionalProperties: { type: 'number' }, description: 'Curve name (1 to 1023 characters) -> value the layer holds (ARKit names, matched to the rig\'s like the speech).' },
    start: NUM('When it starts, s (default 0).'),
    end: NUM('When it ends, s (default the last phoneme\'s end).'),
    blendIn: NUM('Seconds it eases in over (default 0.2).'),
    blendOut: NUM('Seconds it eases out over (default 0.3).'),
    weight: NUM('Its weight (default 1).'),
  },
  required: ['curves'],
};

export const STYLIZED_RIG_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_stylized_rig`, action: 'compile_stylized_rig', family: F,
    topics: ['ffd lattice deformer', 'free form deformation', 'lattice cage deform character', 'cartoon squash lattice', 'bernstein lattice morph targets', 'stylized rig'],
    summary: 'Write free-form deformation lattices (Sederberg and Parry 1986) into a skeletal mesh as morph targets, and prove them on what its rebuild made. Each lattice is a box fitted along the principal axes of the vertices its bones hold (or the whole mesh), grown by padding, holding points x points x points control points; a vertex at lattice coordinates (s, t, u) goes to the sum of B_i(s) B_j(t) B_k(u) P_ijk, B the Bernstein polynomials. That map is linear in the control points, so moving one control point one lattice spacing along one box axis is an exact per-vertex offset, and one morph target per movable control point and axis (named FFD_<lattice>_<i>_<j>_<k>_<X|Y|Z>, weight 1 = one spacing, negative weights move it back) makes the engine\'s GPU morph blending evaluate the lattice exactly at any mix of control point moves. A box around part of the mesh keeps its outer layer of control points still (continuity 0: C0 where the surface leaves the box) or two (continuity 1: C1), since a Bernstein volume\'s face values and first derivatives depend only on those layers; one around the whole mesh moves them all. The morphs go into the mesh\'s source data and the mesh is rebuilt. Proof (rule ffd_exact): at proofPoses random lattice poses (default 3, every movable control point up to proofReach spacings, default 0.5, along each axis) the built morph targets blended at the render vertices are held against the Bernstein sum evaluated directly there; it passes when no vertex inside the box is off by more than tolerance (default 0.05 cm), the blend is within 0.001 cm of the deltas the build was given less those under the mesh\'s morph threshold (the build drops every delta shorter than its LOD 0 MorphThresholdPosition, 0.015 cm by default, so a far control point\'s faint pull is lost; morphThreshold sets a smaller one before the build), none outside the box moves, and no morph is missing. The morphs carry position only: normals are those the mesh\'s build recomputes.',
    whenToUse: ['A stylized character or prop needs cartoon-style squash, bulge or bend deformations a skeleton cannot give (a belly, a head, a car body).', 'A lattice deformer must run in the game on the GPU, driven by morph target weights from animation curves or Blueprint.'],
    whenNotToUse: ['Sculpted corrective shapes (create_morph_target with deltas).', 'Deforming by bones (solve_skin_weights, assemble_modular_rig).'],
    inputProps: {
      skeletalMeshPath: STR('The mesh (project content; it is changed in place).'),
      lattices: { type: 'array', items: LATTICE, minItems: 1, description: 'The lattices.' },
      proofPoses: { type: 'integer', minimum: 1, maximum: 20, description: 'Random lattice poses the built morphs are proved at (default 3).' },
      proofReach: { type: 'number', minimum: 0.01, maximum: 4, description: 'How far each control point moves in a proof pose, in spacings (default 0.5).' },
      tolerance: { type: 'number', minimum: 0.00001, maximum: 10, description: 'Largest distance between the blended morphs and the Bernstein sum, cm (default 0.05).' },
      morphThreshold: { type: 'number', minimum: 0.00001, maximum: 1, description: 'Set the mesh\'s LOD 0 morph threshold (the shortest delta its build keeps, cm; the engine\'s default is 0.015) before the build (default: left as it is).' },
      dropRenderOnlyMorphs: { type: 'boolean', description: 'Let the rebuild drop morph targets the mesh renders but its source data lacks (default false: refused).' },
      save: { type: 'boolean', description: 'Save the mesh (default true).' },
    },
    required: ['skeletalMeshPath', 'lattices'],
    outputProps: {
      skeletalMeshPath: STR('The mesh.'),
      lattices: ROWS('One per lattice: name, origin, edges (the box\'s three edge vectors, cm), points, frozenLayers, controlPoints (movable), morphs, regionVertices, morphPattern, proof {poses, missingMorphs, maxError (cm, against the Bernstein sum), pipelineError (cm, against the deltas given less those under the threshold), buildThreshold (cm), maxMove (cm), outsideMove (cm), seamMove (cm, the most a vertex within 2% of the box\'s faces moved)}.'),
      morphs: NUM('Morph targets written.'),
      saved: { type: 'boolean', description: 'The mesh was saved.' },
      rules: BOUNDARY('ffd_exact: {checked, failed, text}.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every lattice proved exact.' },
      seconds: NUM('Time taken, s.'),
    },
    outputRequired: ['verdict', 'rules', 'lattices'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_stylized_rig', skeletalMeshPath: '/Game/Characters/Hero', lattices: [{ name: 'Belly', bones: ['spine_01'], points: 4 }] },
    exampleOutput: { success: true, message: '24 lattice morph targets on Hero: pass', skeletalMeshPath: '/Game/Characters/Hero.Hero', morphs: 24, verdict: 'pass', rules: { ffd_exact: { checked: 1, failed: 0 } }, lattices: [{ name: 'Belly', points: 4, frozenLayers: 1, controlPoints: 8, morphs: 24, proof: { maxError: 0.0004, outsideMove: 0 } }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.compile_squash_stretch`, action: 'compile_squash_stretch', family: F,
    topics: ['squash and stretch animation', 'volume preserving stretch', 'cartoon stretch bones', 'smear stretch by speed', 'stretchy spine tail arm', 'stylized animation squash'],
    summary: 'Bake volume-preserving squash and stretch into a clip\'s bone chains as a new sequence, and prove it on the mesh\'s own skin. Per key (rate, default 30 a second) each chain\'s joints are moved by the affine map that scales by s along the chain\'s axis (chord: its first joint to its last; motion: the way its centre moves) and by s^-t across it; s comes from stretch (a number, or keys) or from the chain\'s speed (velocity: s = clamp(1 + gain x m/s, min, max)). Each bone but the last turns with its segment and is scaled by the segment\'s own length change sigma along the local axis its child lies on and by sigma^-t across. t is solved in each key so the chain\'s region keeps its skinned volume: the rigid 1/2 (determinant s (1/sqrt s)^2 = 1) where that already holds it, as for a region bound to its chain alone, else the root of its volume change over t in [0, 3] by bisection, as where smooth weights share the region with bones off the chain; the last bone keeps its orientation and size, and every other child of a chain bone keeps its size while riding the squashed cross-section. The local keys are written as they are (scale tracks included) to a copy of the clip and read back as the engine evaluates it. Proof: every key is skinned on the mesh\'s source surface by linear blend skinning with the bones\' full transforms, and the volume of each chain\'s region (the triangles its segment bones hold most, an open patch measured about its first joint) is held against the clip\'s own in the same key: rule volume (at most maxVolumeChange, default 3%), beside the change the same stretch gives without thinning across (naiveVolumeChange, which grows with s), and rule written (the clip read back within 0.05 cm and 0.001 in scale).',
    whenToUse: ['A stylized character\'s clip needs cartoon squash and stretch (a jump, a smear on a fast swing, a bouncing tail) without the body inflating or shrinking.', 'Stretch keyed by an animator, or driven by speed, must be baked into a sequence the game plays as it is.'],
    whenNotToUse: ['Deforming the mesh\'s shape inside a part (compile_stylized_rig lattices).', 'Retiming a clip (edit the sequence\'s rate).'],
    inputProps: {
      animationPath: STR('The clip.'),
      skeletalMeshPath: STR('The mesh whose skin proves the volume (default the skeleton\'s preview mesh).'),
      chains: { type: 'array', items: CHAIN, minItems: 1, description: 'The chains to stretch, applied in order.' },
      rate: { type: 'integer', minimum: 10, maximum: 120, description: 'Keys per second (default 30).' },
      maxVolumeChange: { type: 'number', minimum: 0, maximum: 1, description: 'Largest share a chain\'s region volume may change in a key (default 0.03).' },
      outputPath: STR('The sequence written (default beside the clip as <clip>_Squash, or /Game/Animation for engine content); a sequence there is replaced (REPLACE_FAILED while another asset uses it); any other asset there is refused (ASSET_EXISTS), and so is the clip itself (INVALID_ARGUMENT).'),
      save: { type: 'boolean', description: 'Save the sequence (default true).' },
    },
    required: ['animationPath', 'chains'],
    outputProps: {
      animationPath: STR('The sequence written.'),
      saved: { type: 'boolean', description: 'It was saved.' },
      keys: NUM('Keys written.'),
      rate: NUM('Keys per second.'),
      chains: ROWS('One per chain: name, bones, axis, regionTriangles, peakStretch (the s furthest from 1), reachedStretch (the chord\'s length change there), volumeChange (the most its region\'s volume changed in a key), naiveVolumeChange (the same without thinning across), rigidVolumeChange (the same thinned by the rigid 1/sqrt(s)), crossExponent [least, most t over the keys that stretch or squash it] (0.5: 1/sqrt(s)).'),
      writeError: NUM('The farthest a bone of the clip read back is from the stretched pose, cm.'),
      scaleError: NUM('and in scale.'),
      rules: BOUNDARY('volume, written: each {checked, failed, text}.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
    },
    outputRequired: ['verdict', 'rules', 'chains'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_squash_stretch', animationPath: '/Game/Characters/Jump', chains: [{ start: 'spine_01', end: 'head', stretch: [[0, 1], [0.3, 1.4], [0.6, 0.7], [0.9, 1]] }] },
    exampleOutput: { success: true, message: 'Squash and stretch of Jump on 1 chains: pass', animationPath: '/Game/Characters/Jump_Squash.Jump_Squash', verdict: 'pass', rules: { volume: { checked: 1, failed: 0 } }, chains: [{ name: 'spine_01', peakStretch: 1.4, reachedStretch: 1.4, volumeChange: 0.012, naiveVolumeChange: 0.38 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.bake_facial_layers`, action: 'bake_facial_layers', family: FACIAL,
    topics: ['facial acting', 'coarticulation lip sync', 'phoneme to viseme animation', 'cohen massaro', 'visemes from phoneme timing', 'layered facial animation', 'blink animation'],
    summary: 'Bake a facial performance from a timed phoneme track, expression layers and blinks into a new sequence of curves, and check it. Speech follows Cohen and Massaro\'s co-articulation model: each phoneme maps to one of 15 visemes (sil PP FF TH DD kk CH SS nn RR aa E ih oh ou) on ARKit curve names (jawOpen, mouthClose, mouthFunnel, mouthPucker, mouthPress*, mouthStretch*, mouthRollLower, mouthUpperUp*, mouthLowerDown*, tongueOut); a segment sets the curves its viseme needs with a dominance a exp(-theta |t - centre|) (theta the anticipatory rate before the centre and the carry-over rate after it; bilabials and labiodentals sharp and strong) and the curves it leaves free with weakDominance (default 0.05, target 0), and each curve is the dominance-weighted mean of the segments\' targets, so a free curve takes its neighbours\' shape (the lips of /s/ already round for the /u/ after it). A bilabial (p b m) that does not reach mouthClose at 75% of its target, as the model undershoots in fast speech, has its dominance doubled until it does (enforceClosure, default true, at most six times). Expression layers (curve values over a span, eased in and out) are summed beneath: a curve the current segment sets is the speech\'s alone, a free one adds the layers (F + (1 - g) E, g the strong share of its dominance). Curves no segment of the line moves are left out. Each frame sums only the segments near enough to matter: a segment is left out where its term is under 1e-7 / (segments) of a term kept, so every curve is within 1e-7 of the sum over all segments. A take runs to the last phoneme\'s or layer\'s end, at most 600 s (else TAKE_TOO_LONG, nothing written); phonemes (at most 20000) start at 0 or later, each no earlier than the one before ends. Blinks are added at blinksPerMinute (default 17, the spontaneous rate in conversation; 0 none), seeded. With meshPath the curves are matched to the rig\'s morph target names (as retarget_facial_animation matches) and written as morph target curves; unmatched ones are kept under their ARKit names. Checks: the facial checks every take gets (spikes, range, dropouts and, with soundPath, the mouth\'s lag behind the voice), rule closure, and the measures targetsReached (share of segment targets within 0.25 at the segment\'s centre) and anticipation (the share of a rounded vowel\'s rounding the free-lipped segment before it already has).',
    whenToUse: ['A dialogue line has phoneme timings (from a forced aligner) and needs facial animation with natural co-articulation, emotion layered under it and blinks.', 'Facial animation for many lines must be generated without a capture session.'],
    whenNotToUse: ['Only a voice recording without phonemes (make_lipsync follows its loudness).', 'Cleaning a captured take (clean_facial_animation).'],
    inputProps: {
      phonemes: { type: 'array', items: SEGMENT, minItems: 1, maxItems: 20000, description: 'The timed segments, one after another (as an aligner gives them).' },
      meshPath: STR('The face mesh (its skeleton gets the sequence and its morph targets the curves).'),
      skeletonPath: STR('The skeleton, when no meshPath.'),
      layers: { type: 'array', items: LAYER, maxItems: 64, description: 'Expression layers summed beneath the speech: at most 256 curve values over all of them.' },
      frameRate: { type: 'number', minimum: 10, maximum: 240, description: 'Frames per second (default 30).' },
      weakDominance: { type: 'number', minimum: 0, maximum: 1, description: 'The dominance a segment keeps on the curves it leaves free (default 0.05; higher holds them to neutral and carries less).' },
      enforceClosure: { type: 'boolean', description: 'Raise an undershooting bilabial\'s dominance until it closes (default true).' },
      blinksPerMinute: { type: 'integer', minimum: 0, maximum: 60, description: 'Blinks a minute (default 17; 0 none).' },
      seed: { type: 'integer', description: 'The blinks\' seed (default 1).' },
      soundPath: STR('The voice line, to check the mouth\'s lag behind it.'),
      outputPath: STR('The sequence (default beside the skeleton as <skeleton>_Acting, made unique).'),
      save: { type: 'boolean', description: 'Save it (default true).' },
    },
    required: ['phonemes'],
    outputProps: {
      animationPath: STR('The sequence written.'),
      saved: { type: 'boolean', description: 'It was saved.' },
      segments: NUM('Segments baked.'),
      bilabials: NUM('Bilabial segments.'),
      closed: NUM('Of them, those that close.'),
      closureBoosts: NUM('Dominance doublings the closure rule made.'),
      targetsReached: NUM('Share of segment targets reached within 0.25 at the segment\'s centre (segments of 80 ms or more).'),
      roundedVowels: NUM('Rounded vowels after a free-lipped segment.'),
      anticipation: NUM('The mean share of their rounding that segment already has.'),
      blinks: NUM('Blinks added.'),
      unmatchedCurves: { type: 'array', items: { type: 'string' }, description: 'Curves the rig has no morph target for (written under their own names).' },
      checks: BOUNDARY('The facial checks (verify_facial_animation\'s answer): verdict, problems, curves, lipSync.'),
      rules: BOUNDARY('take, closure: each {checked, failed, text}.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: the take passes its checks and every bilabial closes.' },
    },
    outputRequired: ['verdict', 'rules'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'bake_facial_layers', meshPath: '/Game/Characters/Face', phonemes: [{ phoneme: 'HH', start: 0.1, end: 0.18 }, { phoneme: 'EH1', start: 0.18, end: 0.3 }, { phoneme: 'L', start: 0.3, end: 0.38 }, { phoneme: 'OW1', start: 0.38, end: 0.6 }], layers: [{ curves: { mouthSmileLeft: 0.4, mouthSmileRight: 0.4 }, start: 0, end: 1 }] },
    exampleOutput: { success: true, message: 'Baked facial acting into Face_Acting: 18 curves over 28 frames; pass.', animationPath: '/Game/Characters/Face_Acting.Face_Acting', verdict: 'pass', bilabials: 0, closed: 0, targetsReached: 0.9, rules: { closure: { checked: 0, failed: 0 } } },
  }),
  buildRecord({
    parentTool: T, id: `${T}.verify_stylized_rom`, action: 'verify_stylized_rom', family: F,
    topics: ['stylized rig range of motion', 'morph target self intersection', 'lattice deform intersection check', 'rig rom test', 'skin pokes through itself', 'verify stylized rig'],
    summary: 'Prove a stylized rig through its whole range of motion: the mesh (LOD 0 source surface, weights and morph targets) is skinned on the CPU by linear blend skinning, morph targets applied first as the engine does, and every pose is tested for faces pushed through each other by a BVH sweep with exact triangle tests, against the crossings the rest pose already has. Poses: every bone to the ends of its range (the audit_skin_weights sweep: range anatomical by default, or uniform with bendDeg and twistDeg; sweepBones narrows it; rule rom_bones, its crossings within one side of a joint), every plain morph target at full weight and every FFD lattice (compile_stylized_rig\'s FFD_<lattice>_ morphs) at latticePoses random control point moves of up to latticeReach spacings both ways (rule rom_shapes), and combinedPoses random poses that bend three bones up to bendDeg (default 45 here) about random axes while every lattice moves and the plain morphs take random weights (rule rom_combined). A new crossing between triangles held most by one bone, or touching a lattice\'s region, is the surface pushed through itself and counts against maxNewIntersections (default 0); one between triangles of different bones is skin meeting skin and is reported apart as a contact. A triangle that already crosses another at rest (overlapping layers the model was built with) is left out of every count, the bone sweep\'s too. It only reads.',
    whenToUse: ['After compile_stylized_rig, or after adding corrective or cartoon morph targets, to find the poses where the mesh pushes through itself.', 'Signing off a stylized character rig before animation starts.'],
    whenNotToUse: ['Checking skin weights alone (audit_skin_weights).', 'Checking a baked clip (audit_locomotion, verify_facial_animation).'],
    inputProps: {
      skeletalMeshPath: STR('The mesh.'),
      latticeReach: { type: 'number', minimum: 0, maximum: 4, description: 'How far a lattice control point moves in a pose, spacings (default 1).' },
      latticePoses: { type: 'integer', minimum: 0, maximum: 50, description: 'Random poses per lattice (default 6).' },
      combinedPoses: { type: 'integer', minimum: 0, maximum: 100, description: 'Random poses that combine bones, morphs and lattices (default 8).' },
      bendDeg: { type: 'number', minimum: 0, maximum: 170, description: 'The most a combined pose bends a bone, degrees (default 45); with range uniform also the bone sweep\'s bend.' },
      range: { type: 'string', enum: ['anatomical', 'uniform'], description: 'The bone sweep\'s range (default anatomical).' },
      twistDeg: { type: 'number', minimum: 0, maximum: 170, description: 'range uniform: the bone sweep\'s twist (default 45).' },
      sweepBones: { type: 'array', items: { type: 'string' }, description: 'Bones the bone sweep poses (default every bone weighting at least 0.2% of the vertices).' },
      maxNewIntersections: { type: 'integer', minimum: 0, description: 'New crossings within one part a pose may have (default 0).' },
      seed: { type: 'integer', minimum: 0, description: 'The random poses\' seed (default 28).' },
    },
    required: ['skeletalMeshPath'],
    outputProps: {
      skeletalMeshPath: STR('The mesh.'),
      morphs: NUM('Plain morph targets posed.'),
      lattices: NUM('Lattices posed.'),
      restCrossings: NUM('Crossings the rest pose already has.'),
      restOverlapTriangles: NUM('Triangles in them, left out of the counts.'),
      shapes: ROWS('One per morph or lattice pose: pose, newCrossings (within one part), contactCrossings.'),
      combined: ROWS('One per combined pose: pose, newCrossings, contactCrossings.'),
      bones: BOUNDARY('The bone sweep: rules, bones (one row per swept bone), poses, range, restCrossings.'),
      rules: BOUNDARY('rom_bones, rom_shapes, rom_combined: each {checked, failed, text}.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: no pose pushes the surface through itself past the limit.' },
    },
    outputRequired: ['verdict', 'rules'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_stylized_rom', skeletalMeshPath: '/Game/Characters/Hero', latticeReach: 1.5 },
    exampleOutput: { success: true, message: 'Range of motion of Hero: 13 shape and 8 combined poses; pass', skeletalMeshPath: '/Game/Characters/Hero.Hero', verdict: 'pass', lattices: 2, rules: { rom_shapes: { checked: 13, failed: 0 } } },
  }),
];
