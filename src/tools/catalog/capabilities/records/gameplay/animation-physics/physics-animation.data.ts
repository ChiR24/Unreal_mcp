/**
 * Physics-driven animation (anim_physics): compile_physics_animation (a clip played through the
 * engine's physical animation component over a physics asset, each drive held to the Jury bound of the solver's step,
 * hits landed as impulses, baked into a new sequence and judged), answered by the EngineWireCharacter domain pack
 * (plugins/EngineWire/Source/EngineWireCharacter/Private/PhysAnim/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'locomotion';
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const HIT: JsonObject = {
  type: 'object',
  additionalProperties: false,
  properties: {
    bone: STR('The bone whose body is hit.'),
    from: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'The direction the hit comes from, component space (default [0, 1, 0], the front of a mesh facing +Y as the engine imports characters).' },
    speed: { type: 'number', minimum: 0, maximum: 5000, description: 'The speed the impulse gives the body, cm/s (default 300).' },
    time: NUM('When it lands, s (default three tenths of the bake).'),
  },
  required: ['bone'],
};

export const PHYSICS_ANIMATION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_physics_animation`, action: 'compile_physics_animation', family: F,
    topics: ['physics driven animation', 'physical animation hit reaction', 'bake hit react animation', 'active ragdoll', 'animation follows physics', 'physical animation profile unstable', 'powered ragdoll'],
    summary: 'Bake a clip played through the engine\'s physical animation component over a physics asset (default the mesh\'s; compile_ragdoll writes one with three profiles) into a new sequence, with hits, and prove it. The mesh (default the skeleton\'s preview mesh) is put in a headless preview world (FPreviewScene with its own Chaos scene) on a floor (floor, default true) playing the clip in single-node mode; the body of keepBone (default the root body, the pelvis) and those above it follow the clip kinematically, every body below it simulates, and each is driven to the clip\'s pose by the profile\'s acceleration drive (profile, default HitReactMedium; a local drive targets the clip\'s pose relative to the parent body as it is, a world drive the clip\'s pose in the world). A drive is a damped spring x\'\' = -wn^2 x - 2 z wn x\' on the body\'s error: wn = sqrt(strength x the engine\'s drive stiffness scale) and z from the damping x its damping scale (the component multiplies a profile\'s strengths by Chaos\'s constraint drive scales), read as the mode it gives the subtree the body swings (Chaos scales an acceleration drive by the body\'s own inertia, so that mode is w / sqrt(load) and z / sqrt(load), load the subtree\'s composite rigid-body inertia about the joint over the body\'s own, from the bodies Chaos made), that mode checked against the Jury bound of the solver\'s step (the world step at rate, default 60 Hz, or its substep or async step), wn dt <= 2(sqrt(z^2+1) - z); with clamp (default true) a drive past it is pulled to nine tenths of it, z kept. The bound is that of an explicit symplectic step; Chaos solves a drive as a soft constraint, which is more forgiving, so it is a conservative design rule and the measured stability is judged beside it; the faster mode of a light body alone between heavy ones (localHz) is left to that implicit solve. Each step the clip is set to the step\'s time (a looping clip comes round again, so seconds may run past its length, unless its root ends more than 1 cm or 1 degree from where it starts: that clip plays once, its last key held, and seconds past its length is ROOT_MOTION_LOOP), the hits due land as impulses (each giving its body speed; default one from the front at three tenths of the bake on the trunk body three fifths of the way from keepBone to the highest driven bone; a hit on a body that does not simulate, keepBone\'s or one above it, is BODY_NOT_SIMULATED) and the world is stepped once. A bake is at most 3600 keys, seconds x rate (TOO_MANY_KEYS past it). A simulated body\'s bone is read from the body, a bone without one carries the clip\'s local pose from its parent (the component\'s own blend at full weight), and every bone\'s track of the new sequence is written from those keys: into a copy of the clip staged in memory, at rate (through a common multiple of the clip\'s own rate where the engine refuses a rate that is neither a multiple nor a factor of it), its rate and length read back (FRAME_RATE_REFUSED, nothing kept, when they are not those asked), then moved to outputPath over the sequence there (replaced). The output path is checked before any work. Rules: jury (every drive inside the bound), stable (no NaN, and the simulated bodies\' kinetic energy at most maxEnergyRatio, default 3.5, times the clip\'s own for the same bodies plus what the hits gave and the potential energy the bodies gave up sinking below the clip), limits (no joint more than limitTolerance, default 5 degrees, further past its limits than the clip itself bends it), recovery (the bake is run a second time without hits, and after each hit every driven body comes back to within recoveryTolerance, default 3 degrees, of where that calm bake has it, each in its parent\'s frame, so the clip\'s own tracking error both share is left out, inside recoveryFactor, default 3, times the slowest drive\'s 2% settling time, the mode stepped at the solver\'s step, or finely where that step is past its bound), tracking (that deviation away from the hits; a rule when maxTracking is given) and written (the baked clip read back within 0.05 cm of the simulated pose).',
    whenToUse: ['A clip needs a physics-driven hit reaction or secondary motion baked into it as an animation asset.', 'A physics asset\'s physical animation profiles must be checked for drives that ring or blow up at the game\'s physics step before they are used.'],
    whenNotToUse: ['Making the physics asset itself (compile_ragdoll).', 'A falling ragdoll with no drives (prove_ragdoll).', 'Runtime hit reactions in an Animation Blueprint (the profiles drive the component there).'],
    inputProps: {
      animationPath: STR('The clip.'),
      skeletalMeshPath: STR('The mesh to simulate on (default the skeleton\'s preview mesh).'),
      physicsAssetPath: STR('The physics asset (default the mesh\'s).'),
      profile: STR('The physical animation profile the bodies are driven by (default HitReactMedium).'),
      keepBone: STR('The bone whose body, and those above it, follow the clip kinematically (default the root body).'),
      rate: { type: 'integer', minimum: 30, maximum: 240, description: 'Steps and keys per second (default 60).' },
      seconds: { type: 'number', minimum: 0, maximum: 60, description: 'How long the bake runs, s (default the clip\'s length; a looping clip whose root comes back may run on to 60); at most 3600 keys with rate (TOO_MANY_KEYS).' },
      hits: { type: 'array', items: HIT, description: 'Impulses landed during the bake (default one from the front at three tenths of it on the trunk).' },
      strength: { type: 'number', minimum: 0, maximum: 1000, description: 'The physical animation component\'s strength multiplier on every drive, strengths and damping alike (default 1); the Jury check counts it.' },
      clamp: { type: 'boolean', description: 'Pull a drive past the Jury bound to nine tenths of it, its damping ratio kept (default true).' },
      floor: { type: 'boolean', description: 'Simulate on a floor at z 0 (default true).' },
      positionIterations: { type: 'integer', minimum: 0, maximum: 255, description: 'Position solver iterations each body gets (default 0: the asset\'s).' },
      maxEnergyRatio: { type: 'number', minimum: 1, maximum: 100, description: 'Largest kinetic energy over the clip\'s own plus the hits\' (default 3.5).' },
      limitTolerance: { type: 'number', minimum: 0, maximum: 90, description: 'Degrees a joint may go further past its limits than the clip bends it (default 5).' },
      recoveryTolerance: { type: 'number', minimum: 0.1, maximum: 90, description: 'Degrees above the deviation before a hit that counts as recovered (default 3).' },
      recoveryFactor: { type: 'number', minimum: 1, maximum: 20, description: 'Times the slowest drive\'s settling time a hit may take to recover from, plus 0.1 s (default 3).' },
      maxTracking: { type: 'number', minimum: 0, maximum: 180, description: 'Largest RMS deviation from the clip away from the hits, degrees (default 0: measured only).' },
      outputPath: STR('The sequence written (default beside the clip as <clip>_Physics, or /Game/Animation for engine content); a sequence there is replaced once the new one is known good (REPLACE_FAILED, before any work, while another asset uses it); any other asset there is refused (ASSET_EXISTS), and so is the clip itself (INVALID_ARGUMENT).'),
      save: { type: 'boolean', description: 'Save the sequence (default true).' },
      trace: { type: 'boolean', description: 'Give each key too: trace [[time, deviationDeg, energy, clipEnergy]] (default false).' },
    },
    required: ['animationPath'],
    outputProps: {
      animationPath: STR('The sequence written.'),
      saved: { type: 'boolean', description: 'It was saved.' },
      replaced: { type: 'boolean', description: 'A sequence already at outputPath was replaced.' },
      seconds: NUM('Its length, s, read back.'),
      profile: STR('The profile driven by.'),
      keepBone: STR('The bone kept kinematic with those above it.'),
      keys: NUM('Keys simulated and written.'),
      rate: NUM('Keys per second.'),
      solverDt: NUM('The solver\'s step, s, the bound is checked at.'),
      drives: ROWS('One per driven body: bone, local, hz and zeta (the mode it gives its subtree), load, localHz (the drive on the body alone), boundHz, margin (wn over the bound), clamped, usedHz, settlingSeconds, meanDeviationDeg, clipPastLimitsDeg (how far the clip itself bends the joint past its limits).'),
      driven: NUM('Bodies driven.'),
      undriven: { type: 'array', items: { type: 'string' }, description: 'Simulated bodies the profile has no row for (they hang limp).' },
      clamped: NUM('Drives pulled inside the bound.'),
      hits: ROWS('One per hit: bone, time, speed, baselineDeg (the RMS deviation before it), peakDeg and peakBone (the most a body was turned from the calm bake), recoverySeconds, allowedSeconds, moved, recovered, note.'),
      predictedSettlingSeconds: NUM('The slowest drive\'s 2% settling time, s.'),
      peakEnergy: NUM('The simulated bodies\' largest kinetic energy, kg cm2/s2.'),
      peakClipEnergy: NUM('The clip\'s own for the same bodies.'),
      hitEnergy: NUM('What the hits gave.'),
      gravityEnergy: NUM('The most potential energy the bodies gave up below where the clip holds them.'),
      startBodyDeg: NUM('The farthest a body began from the clip\'s first key, degrees.'),
      startBodyCm: NUM('and cm.'),
      writeError: NUM('The farthest a bone of the baked clip read back is from the simulated pose, cm.'),
      trace: { type: 'array', items: { type: 'array', items: { type: 'number' } }, description: 'With trace: per key [time, deviationDeg, energy, clipEnergy].' },
      nanTime: NUM('When the simulation went NaN, s (then nothing is written).'),
      rules: BOUNDARY('jury, stable, limits, recovery, tracking, written: each {checked, failed, text, value, pass}.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
    },
    outputRequired: ['verdict', 'rules', 'drives'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_physics_animation', animationPath: '/Game/Characters/Idle', physicsAssetPath: '/Game/Characters/Hero_Ragdoll', hits: [{ bone: 'spine_03', from: [0, 1, 0], speed: 300, time: 0.5 }] },
    exampleOutput: { success: true, message: 'Physics animation of Idle: 121 keys, 20 drives (0 pulled inside the bound), 1 hits; pass', animationPath: '/Game/Characters/Idle_Physics.Idle_Physics', verdict: 'pass', rules: { jury: { checked: 20, failed: 0, pass: true } }, drives: [{ bone: 'spine_01', hz: 2.5, zeta: 1, boundHz: 3.95, margin: 0.63, clamped: false }] },
  }),
];
