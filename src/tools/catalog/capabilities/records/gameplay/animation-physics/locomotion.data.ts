/**
 * Locomotion records: audit_locomotion (the world-space foot-skate and polar coverage oracle over clips or a blend space)
 * and compile_foot_lock (a clip's feet locked where they land, on flat ground, a slope or stairs, banked into turns,
 * solved through the engine's Full Body IK and proved by the oracle), answered by the EngineWireCharacter domain pack
 * (plugins/EngineWire/Source/EngineWireCharacter/Private/Locomotion/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'locomotion';
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const VEC2 = (description: string): JsonObject => ({ type: 'array', items: { type: 'number' }, minItems: 2, maxItems: 2, description });

const GROUND: JsonObject = {
  type: 'object',
  additionalProperties: false,
  description: 'The ground the feet stand on, in the world the clip moves through (default flat). Stairs: rise and run per step (cm) from start cm along along, steps of them (0: they go on; a negative rise goes down). A slope: slopeDeg up along along from start. along is a direction in the world, default the way the clip travels (its root\'s travel, or the capsule\'s velocity), else the way the body faces. Heights are relative to the ground at the clip\'s origin.',
  properties: {
    along: VEC2('The direction the stairs or slope climb, [x, y] (default the way the clip travels).'),
    start: NUM('cm along it where the first step (or the slope) begins.'),
    rise: NUM('Step height, cm.'),
    run: NUM('Step depth, cm (0: no stairs).'),
    steps: { type: 'integer', minimum: 0, description: 'Steps in the flight (0: unbounded).' },
    slopeDeg: NUM('Slope, degrees (with no stairs).'),
  },
};

const ORACLE_INPUT: Record<string, JsonObject> = {
  skeletalMeshPath: STR('The mesh whose anatomy names the feet and the way the body faces (default the skeleton\'s preview mesh).'),
  feet: { type: 'array', items: { type: 'string' }, description: 'Ankle bones to check instead of the anatomy\'s legs (each with its first child as the ball of the foot).' },
  forwardAxis: VEC2('The way the character faces in component space, [x, y] (default the way the anatomy\'s feet point).'),
  skateThreshold: { type: 'number', minimum: 0, description: 'World speed above which a planted point skates, cm/s (default 12).' },
  contactHeight: { type: 'number', minimum: 0, description: 'A point plants at or below this height over its rest height on the ground, cm (default 3).' },
  releaseHeight: { type: 'number', minimum: 0, description: 'and releases above this one (default twice contactHeight): a Schmitt trigger, so a foot hovering between does not flicker.' },
  liftSpeed: { type: 'number', minimum: 0, description: 'A point plants only while its vertical speed is at most this, cm/s (default 10): a heel lifting off or coming down is not planted, while a foot sliding along the ground keeps it near zero, so it never hides a skate.' },
  releaseLiftSpeed: { type: 'number', minimum: 0, description: 'and releases above this one (default twice liftSpeed).' },
  minPlant: { type: 'number', minimum: 0, maximum: 1, description: 'Seconds a plant must last (default 0.08): a swinging foot skimming past the ground is no plant.' },
  velocity: VEC2('The capsule velocity an in-place clip is played at, component frame cm/s (default the velocity its planted feet imply).'),
  turnRateDeg: NUM('The rate an in-place clip\'s capsule turns, degrees per second, positive right (default 0).'),
  ground: GROUND,
  maxSkateRatio: { type: 'number', minimum: 0, maximum: 1, description: 'A clip passes with at most this share of planted samples skating (default 0).' },
  sampleRate: { type: 'number', minimum: 10, maximum: 1000, description: 'Samples per second the clips are read at (default 120).' },
  trace: { type: 'boolean', description: 'Give each contact point\'s samples too: trace [[time, height, lift, speed, planted]] (default false).' },
};

const CLIP_OUTPUT = 'animation, rootMotion, loop, samples, sampleRate, motion {speed, directionDeg (0 forward, positive right), turnRateDeg, from: root motion, planted feet or given}, points [{bone, limb, point (ankle or ball), plantedSamples, plants, skateSamples, skateRatio, maxSpeed, p95Speed, meanSpeed, slideCm, worstTime, trace (with trace)}], plantedSamples, skateSamples, pass, why (when no contact point planted)';

export const LOCOMOTION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.audit_locomotion`, action: 'audit_locomotion', family: F,
    topics: ['foot skating', 'feet slide on the ground', 'foot sliding check', 'locomotion coverage', 'blend space directions missing', 'blend space speed does not match animation', 'check walk and run animations'],
    summary: 'Prove locomotion clips (animationPath, animationPaths, or the sequences of a blend space) against foot skate, and a set of them against holes in direction and speed. It writes nothing. The feet are the mesh\'s legs read by shape (its anatomy: legs, and a four-legged body\'s front legs too), each foot two contact points, the ankle and the ball (its toe bone); feet names them instead. Each clip is read at sampleRate (default 120 Hz) in component space with its root motion on the root bone. A clip whose root travels (10 cm/s or more) or turns (5 degrees/s or more) carries its feet through the world itself; an in-place clip is carried by a capsule moving at velocity and turning at turnRateDeg, the velocity by default the one its planted feet imply (with the turn known, a planted point\'s world speed is |p\' + w (up x p) + V| in the character\'s frame, so V is minus the geometric median of p\' + w (up x p) over every planted sample: least absolute deviations by Weiszfeld\'s iteration, which a few fast landing samples do not drag), on the ground (flat, a slope or stairs, the capsule riding the ground under it; off flat ground, where a planted foot also sinks in the character\'s frame as the capsule climbs, the plants are first read over the ground\'s mean grade through the capsule, then the velocity and the plants of the paths it carries are refound in turn until it holds). A point is planted by a Schmitt trigger on its height over the ground under it, above its own lowest (rest) height, and the speed of that height: on at contactHeight (default 3 cm) and liftSpeed (default 10 cm/s), off above releaseHeight (default 6) or releaseLiftSpeed (default 20), held between, so a heel lifting off or landing is not planted while a foot sliding level is, and a plant shorter than minPlant (default 0.08 s: a swinging foot skimming the ground) is dropped; a looping clip starts from the state its end leaves. A planted sample skates when its world-space horizontal speed (central differences) is above skateThreshold (default 12 cm/s); rule skate: a clip with more than maxSkateRatio (default 0) of its planted samples skating. Coverage (a blend space, more than one clip, or coverage true): each clip\'s motion (the root\'s travel over the clip or the capsule\'s velocity) as a direction from the way the body faces (0 forward, positive right as the engine\'s yaw turns) and a speed; clips under idleSpeed (default 10 cm/s) are idle; the speeds are split into rings (speedRings, else one per gait the clips show: walk below 250 cm/s, run below 500, sprint above), each ring into sectors (default 8); rule coverage: a sector no clip of its ring points within half a sector of, with the widest gap between neighbouring directions per ring. Blend space: each sample\'s place read from its axes by name (Speed, Direction, Forward Speed, Right Speed) against the velocity its clip\'s feet move at; rule blend_space: a sample whose difference is above skateThreshold, which slides the feet by that wherever it plays.',
    whenToUse: ['Locomotion animations must be checked for feet sliding on the ground before they ship, in place or with root motion, on stairs or turning.', 'A locomotion set or blend space must cover every direction and speed the character moves at, with samples placed at the speeds their clips move.'],
    whenNotToUse: ['Fixing the skate (compile_foot_lock locks the feet and proves the result).', 'Laying out a blend space from clips (the blend space authoring actions).'],
    inputProps: {
      animationPath: STR('One clip.'),
      animationPaths: { type: 'array', items: { type: 'string' }, description: 'Clips of a locomotion set.' },
      blendSpacePath: STR('A blend space: its sequences are audited and its samples checked against them.'),
      coverage: { type: 'boolean', description: 'Check coverage (default with a blend space or more than one clip).' },
      sectors: { type: 'integer', minimum: 1, maximum: 72, description: 'Direction sectors per speed ring (default 8).' },
      speedRings: { type: 'array', items: { type: 'number' }, description: 'Ascending speed edges, cm/s, for the rings (default one per gait the clips show).' },
      idleSpeed: { type: 'number', minimum: 0, description: 'Slower than this a clip is idle, cm/s (default 10).' },
      ...ORACLE_INPUT,
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: no rule failed.' },
      rules: BOUNDARY('skate, coverage, blend_space: each {checked, failed}.'),
      clips: ROWS(`One per clip: ${CLIP_OUTPUT}.`),
      coverage: BOUNDARY('sectors, idle, rings [{low, high, clips, holesDeg, maxGapDeg}].'),
      blendSpace: BOUNDARY('path, axes, axesRead, samples [{animation, sampleValue, declaredSpeed, declaredDirectionDeg, measuredSpeed, measuredDirectionDeg, slide, skates}].'),
      feet: ROWS('The feet checked: ankle, ball.'),
      feetFrom: STR('anatomy, given or names.'),
      forward: VEC2('The way the body faces, component frame.'),
    },
    outputRequired: ['verdict', 'clips'],
    effect: 'read', latency: 'interactive', resources: 'low', editorStates: ['edit'],
    exampleInput: { action: 'audit_locomotion', animationPath: '/Game/Characters/Walk_Fwd' },
    exampleOutput: { success: true, message: 'Locomotion of 1 clip(s): fail (1 skating)', verdict: 'fail', clips: [{ animation: '/Game/Characters/Walk_Fwd.Walk_Fwd', plantedSamples: 212, skateSamples: 31, pass: false }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.compile_foot_lock`, action: 'compile_foot_lock', family: F, plugins: ['IKRig'],
    topics: ['fix foot sliding', 'lock feet to the ground', 'foot locking ik', 'walk up stairs animation', 'feet on stairs', 'lean into turns', 'banking when turning', 'full body ik on animation'],
    summary: 'Lock a clip\'s feet to the ground where they land and write the result as a new sequence, solved by the engine\'s Full Body IK (UE 5.6+, IK Rig plugin), then prove it with audit_locomotion\'s oracle. The clip is read at keyRate (default 120 Hz, the oracle\'s rate: a 30 Hz clip\'s keys cannot start or end a lock between them, and the engine interpolates there) in component space and carried through the world as audit_locomotion carries it (root motion, or an in-place clip\'s capsule at its fitted or given velocity and turn, riding the ground asked for). The plants are the oracle\'s own, read on the source\'s flat ground, so what it later reads as planted is what was held. A plant holds its point where it lands at the point\'s rest height over the ground under it. A foot is one rigid body: a point that lands while the other point of its foot is held is held where the foot puts it from that hold, turned in its vertical plane until it stands on its own ground (on a slope the foot pitches with it), its length kept; a foot landing with nothing of it held whose sole (from behind its heel point to past its ball) is over no one plane of the ground, hanging over a step\'s edge, is placed the least distance along the climb that puts it on one (feetPlaced), the move carried through the swing before it. Every key within a key step of a plant is held in full; the hold eases in over lockBlend (default 0.06 s) before the foot lands and out over releaseBlend (default 0.12 s) after it lifts, along the ground only. Off its hold a foot clears the ground under it: lifted by the highest ground under either of its points over the floor under the component, through an upper envelope (the critically damped follower forward and back, never below what a key needs), so it rises before a step\'s edge, not into it; while one point of a foot is held harder than the other, the other rides it at the animation\'s offset turned as the foot stands. A looping clip planted across its wrap holds across it, its other cycles a cycle off in the world. The pelvis drops as far as the farthest goal needs (below its animated point, or out of its leg\'s reach: the hip-to-ankle length of the reference pose, a little bent, from the hip where the bank puts it), and on a turn the trunk banks into it by atan(v^2 / (g r)) = atan(v w / g) (v the speed, w the path\'s turn rate, clamped to maxBankDeg, default 30, bank false turns it off), rolled about the facing axis around the floor under the pelvis; both smoothed by a critically damped follower stepped as a physics drive is (symplectic Euler) at nine tenths of the Jury bound of the key step, w dt <= 2(sqrt(z^2+1) - z), run forward and back over the clip (zero phase, a loop wrapped), the drop kept at least what each key needs. Before the solve each hold is stretched over the plant its own target makes (the oracle\'s trigger read on the targets), and after it over the written clip\'s own plants (the clip planned, solved and proved again, at most three rounds), so no sample the proof reads as planted is left free. An IK Rig is written beside the clip (<output>_IKRig): the Full Body IK solver from the pelvis (the ankles\' common ancestor, pinned to its input) with one goal per foot on its ankle, position and rotation (the animation\'s foot orientation turned by the least rotation that takes its ankle-to-ball onto the targets\'); it solves every key (ikIterations, default 64), and every bone\'s track is rewritten from the solved poses at keyRate, round(length x keyRate) keys (a rate that is neither a multiple nor a factor of the clip\'s own is reached through their common multiple, which the engine accepts; the length then matches the source\'s within half a key). The clip and its IK Rig are made in memory and moved to their paths over what is there (replaced, ikRigReplaced) only once the clip reads back at the rate and length asked (FRAME_RATE_REFUSED, nothing kept, otherwise); both paths are checked before any work. A bake is at most 3600 keys, the clip\'s length x the larger of keyRate and the oracle\'s 120 Hz (TOO_MANY_KEYS past it). The proof: rule skate (the written clip through the oracle, carried as the source was, on the ground asked for: no planted point faster than skateThreshold), reach (each fully held point within tolerance, default 1 cm, of its target), ground (planted points at their rest height over the ground under them, within 1.5 tolerance), bank (on a turn, the trunk\'s roll over the clip\'s second half within 2 degrees of the bank asked) and written (the written clip read back at its keys within 0.05 cm of the solved poses).',
    whenToUse: ['A walk, run or turn animation slides its feet and must be fixed in the asset.', 'A clip must be made to climb stairs or lean into a turn with its feet planted.'],
    whenNotToUse: ['Only checking for skate (audit_locomotion).', 'Runtime foot placement in an Animation Blueprint (the IK Rig it writes can drive one).'],
    inputProps: {
      animationPath: STR('The clip.'),
      outputPath: STR('The sequence written (default beside the clip as <clip>_FootLock, or /Game/Locomotion for engine content); a sequence there is replaced once the new one is known good (REPLACE_FAILED, before any work, while another asset uses it); any other asset there is refused (ASSET_EXISTS), and so is the clip itself (INVALID_ARGUMENT). The IK Rig it solves through is written beside it as <outputPath>_IKRig, held to the same rule, and replaced only once the clip is in place.'),
      lockBlend: { type: 'number', minimum: 0, maximum: 1, description: 'Seconds a lock eases in before the foot lands (default 0.06).' },
      releaseBlend: { type: 'number', minimum: 0, maximum: 1, description: 'Seconds a released lock eases back to the animation (default 0.12).' },
      bank: { type: 'boolean', description: 'Bank into turns (default true).' },
      maxBankDeg: { type: 'number', minimum: 0, maximum: 60, description: 'Largest bank, degrees (default 30).' },
      tolerance: { type: 'number', minimum: 0.01, description: 'cm a locked point may miss its lock (default 1).' },
      keyRate: { type: 'integer', minimum: 1, maximum: 480, description: 'Keys per second the clip is written at (default 120, the oracle\'s rate): a lock begins and ends between a 30 Hz clip\'s keys, which the engine interpolates. At most 3600 keys over the clip with the oracle\'s 120 Hz (TOO_MANY_KEYS).' },
      ikIterations: { type: 'integer', minimum: 1, maximum: 1000, description: 'Full Body IK solver iterations per key (default 64).' },
      ...Object.fromEntries(Object.entries(ORACLE_INPUT).filter(([name]) => name !== 'sampleRate')),
    },
    required: ['animationPath'],
    outputProps: {
      animationPath: STR('The sequence written.'),
      replaced: { type: 'boolean', description: 'A sequence already at outputPath was replaced.' },
      seconds: NUM('The written clip\'s length, s, read back.'),
      ikRigPath: STR('The IK Rig it was solved with.'),
      ikRigReplaced: { type: 'boolean', description: 'An IK Rig already at <outputPath>_IKRig was replaced.' },
      ikRigError: STR('Why the IK Rig could not replace the one at its path, which the editor found still in use after the clip was placed (the clip is kept; ikRigPath is then absent).'),
      saved: { type: 'boolean', description: 'Every asset placed was saved.' },
      solver: STR('The solver.'),
      pelvis: STR('The bone the solver starts from.'),
      keys: NUM('Keys solved.'),
      keyRate: NUM('Keys per second written.'),
      plants: NUM('Plants held over every contact point.'),
      feetPlaced: NUM('Feet placed off where they landed, onto one plane of the ground.'),
      holdsStretched: NUM('Holds stretched over a plant their own target or the written clip made.'),
      rounds: NUM('Times the clip was planned, solved and proved (1 to 3).'),
      goals: NUM('IK goals.'),
      jurybound: NUM('The largest stable follower frequency at the key step, Hz.'),
      before: BOUNDARY(`The source through the oracle: ${CLIP_OUTPUT}.`),
      after: BOUNDARY('The written clip through the oracle, the same fields.'),
      skateBefore: NUM('Planted samples skating in the source.'),
      skateAfter: NUM('in the written clip.'),
      ikResidual: NUM('The farthest a fully held point ended from its target, cm.'),
      ikResidualBone: STR('Its bone.'),
      ikResidualTime: NUM('Its time, s.'),
      groundError: NUM('The farthest a planted point ended from its rest height over the ground under it, cm.'),
      writeError: NUM('The farthest a bone of the written clip, read back at its keys, is from the solved pose, cm.'),
      expectedBankDeg: NUM('The bank asked over the clip\'s second half, degrees.'),
      measuredBankDeg: NUM('The trunk\'s roll reached there, degrees.'),
      rules: BOUNDARY('skate, reach, ground, bank, written: each {pass, value}.'),
      verdict: { type: 'string', enum: ['pass', 'fail'], description: 'pass: every rule held.' },
    },
    outputRequired: ['animationPath', 'verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_foot_lock', animationPath: '/Game/Characters/Walk_Fwd', ground: { rise: 18, run: 28, start: 60 } },
    exampleOutput: { success: true, message: 'Foot lock Walk_Fwd_FootLock: 4 plants, skate 31 -> 0 samples, IK residual 0.12 cm; pass', animationPath: '/Game/Characters/Walk_Fwd_FootLock.Walk_Fwd_FootLock', verdict: 'pass' },
  }),
];
