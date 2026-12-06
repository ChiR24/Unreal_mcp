/**
 * Facial animation records: verify_facial_animation (a facial take's curves checked for capture faults and, given its
 * voice line, lip-sync), clean_facial_animation (those faults cleaned into a new sequence), retarget_facial_animation
 * (curves moved onto another rig's names) and make_lipsync (a mouth made from a voice line), answered by the
 * EngineWireCharacter domain pack (plugins/EngineWire/Source/EngineWireCharacter/Private/Facial/).
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'animation_physics';
const F = 'facial';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const NAMES = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const BOUNDARY = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const LIMITS: Record<string, JsonObject> = {
  minWeight: { type: 'number', description: 'The lowest a weight should go (default 0).' },
  maxWeight: { type: 'number', description: 'The highest a weight should go (default 1).' },
  spikeJump: { type: 'number', minimum: 0.01, maximum: 10, description: 'A one-frame excursion of at least this, away and back, is a spike (default 0.3).' },
  dropoutFrames: { type: 'integer', minimum: 1, maximum: 1000, description: 'This many frames with every moving curve at zero or held, ended by a jump, is a dropout (default 3).' },
  maxLagMs: { type: 'number', minimum: 0, maximum: 2000, description: 'How far the mouth may run from the voice (default 80).' },
  mouthCurves: NAMES('The curves that open the mouth (default: those named jawOpen or mouthOpen, any prefix).'),
};

const CHECKS: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (no_curves, spikes, dropouts, out_of_range, unmapped_curves, lipsync_offset, lipsync_mismatch), count, text, at (up to 10).'),
  notes: ROWS('Worth knowing: jittery_curves, dead_curves, asymmetric_pairs, no_mouth_curve; check, count, text, at.'),
  animationPath: STR('The sequence checked (or written).'),
  frames: NUM('Keys a curve (frames, both ends).'),
  frameRate: NUM('Frames a second.'),
  curves: NUM('Float curves.'),
  rows: ROWS('One per curve: curve, min, max, mean, spikes, jitter (second over first difference: about 0.1 smooth, 1.7 noise), noise (RMS off its neighbours\' mean).'),
  lipSync: BOUNDARY('With a sound: mouthCurve, lagMs (positive: the mouth is late), correlation of the mouth with the voice\'s loudness there.'),
};

const SOUND = STR('A sound wave of the line the face performs, to check lip-sync against (its imported samples are heard).');

export const FACIAL_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_facial_animation`, action: 'verify_facial_animation', family: F,
    topics: ['check facial mocap', 'facial animation glitches', 'lip sync offset', 'blendshape curves out of range', 'face tracking dropout', 'arkit curves check'],
    summary: 'Check a facial animation\'s weight curves (blend shapes or rig controls) for what a capture leaves behind: one-frame spikes, dropouts (frames where every moving curve falls to zero or freezes, then jumps back: the solver lost the face), weights outside minWeight to maxWeight, and, with meshPath (its morph targets) or targetCurves, curves the rig has no target for (unmapped_curves). Noted: jittery curves (noise-like and over 0.01), curves that never move, mirrored Left/Right curves that disagree. With soundPath, the mouth (mouthCurves) is lined up against the voice\'s loudness by cross-correlation: late or early by more than maxLagMs is lipsync_offset, not following it at all (correlation under 0.3) lipsync_mismatch. One row per curve.',
    whenToUse: ['A facial capture or a lip-sync should be checked before it is used: pops, lost tracking, overdriven shapes, mouth out of sync with the line, curves the face rig ignores.'],
    whenNotToUse: ['The faults should be fixed (clean_facial_animation), the curves renamed for another rig (retarget_facial_animation) or a mouth made from audio (make_lipsync).'],
    inputProps: {
      animationPath: STR('The animation sequence.'),
      soundPath: SOUND,
      meshPath: STR('The skeletal mesh (face) it plays on: its morph targets are the names curves must match.'),
      targetCurves: NAMES('Names the rig answers to besides its morph targets (rig control curves).'),
      ...LIMITS,
    },
    required: ['animationPath'],
    outputProps: CHECKS, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'low', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'verify_facial_animation', animationPath: '/Game/Faces/A_Line01', soundPath: '/Game/Audio/VO_Line01', meshPath: '/Game/Faces/SK_Face' },
    exampleOutput: { success: true, message: 'A_Line01: 52 curves over 241 frames; problems.', verdict: 'problems', problems: [{ check: 'lipsync_offset', count: 1, text: 'The mouth runs 133 ms behind the voice.', at: [] }], lipSync: { mouthCurve: 'jawOpen', lagMs: 133, correlation: 0.82 } },
  }),
  buildRecord({
    parentTool: T, id: `${T}.clean_facial_animation`, action: 'clean_facial_animation', family: F,
    topics: ['clean facial mocap', 'remove face capture jitter', 'fix lip sync offset', 'smooth blendshape curves', 'fill tracking dropouts'],
    summary: 'Clean a facial animation into a new sequence beside it (outputPath, default its path plus _Clean, made unique; the source is never changed): dropouts bridged from the frame before to the frame after (fillDropouts), spikes taken to their neighbours\' mean (despike), weights clamped to minWeight to maxWeight (clamp), and curves smoothed by a One Euro filter (minCutoffHz, default 3; beta, default 0.5: the cutoff opens with speed, so drift is stilled and fast motion kept) run forward and backward so it adds no lag (smooth). With soundPath the take is moved onto its voice by the measured lag (alignToSound, default true, when the mouth follows the voice); shiftMs moves it by hand instead (positive: later). Answers with verify_facial_animation\'s checks on the result, before (the source\'s verdict, problems and lip-sync) and fixed (dropoutFrames, spikes, clamped, smoothed, shiftedMs).',
    whenToUse: ['A facial capture pops, buzzes, loses tracking or runs out of sync with its line.'],
    whenNotToUse: ['The take should only be checked (verify_facial_animation).'],
    inputProps: {
      animationPath: STR('The animation sequence to clean.'),
      outputPath: STR('Where to write the cleaned sequence (/Game/...).'),
      soundPath: SOUND,
      alignToSound: { type: 'boolean', description: 'Move the take onto the voice by the measured lag (default true with soundPath).' },
      shiftMs: { type: 'number', minimum: -10000, maximum: 10000, description: 'Move every curve by this much (positive: later), instead of aligning to the sound.' },
      despike: { type: 'boolean', description: 'Take spikes to their neighbours\' mean (default true).' },
      fillDropouts: { type: 'boolean', description: 'Bridge dropouts (default true).' },
      clamp: { type: 'boolean', description: 'Clamp to minWeight..maxWeight (default true).' },
      smooth: { type: 'boolean', description: 'Smooth with the zero-lag One Euro filter (default true).' },
      minCutoffHz: { type: 'number', minimum: 0.1, maximum: 60, description: 'The filter\'s cutoff at rest (default 3): lower is smoother.' },
      beta: { type: 'number', minimum: 0, maximum: 100, description: 'How fast the cutoff opens with speed (default 0.5): higher keeps fast motion sharper.' },
      ...LIMITS,
    },
    required: ['animationPath'],
    outputProps: { ...CHECKS, before: BOUNDARY('The source\'s verdict, problems and lipSync.'), fixed: BOUNDARY('dropoutFrames, spikes, clamped, smoothed, shiftedMs (positive: later, as shiftMs).'), saved: { type: 'boolean', description: 'Saved to disk.' } },
    outputRequired: ['verdict', 'animationPath'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'clean_facial_animation', animationPath: '/Game/Faces/A_Line01', soundPath: '/Game/Audio/VO_Line01' },
    exampleOutput: { success: true, message: 'Cleaned A_Line01 into A_Line01_Clean: 52 curves over 241 frames; ok.', verdict: 'ok', animationPath: '/Game/Faces/A_Line01_Clean.A_Line01_Clean', fixed: { dropoutFrames: 6, spikes: 3, clamped: 0, smoothed: true, shiftedMs: 133 }, saved: true },
  }),
  buildRecord({
    parentTool: T, id: `${T}.retarget_facial_animation`, action: 'retarget_facial_animation', family: F,
    topics: ['retarget facial animation', 'arkit to metahuman curves', 'rename blendshape curves', 'map face curves to rig', 'facial curve mapping'],
    summary: 'Move a facial animation\'s curves onto another face rig into a new sequence (outputPath, default its path plus _Retarget, made unique) on the rig\'s skeleton (meshPath\'s, else skeletonPath, else the source\'s). Each source curve goes where mapping names it (from, to, scale), else to the one target its name matches: the rig\'s morph targets and targetCurves, equal or one ending with the other once reduced to letters and digits (jawOpen finds CTRL_expressions_jawOpen); with no target names curves keep theirs. Curves landing on a morph target are flagged as morph curves on the skeleton. Answers with mapped, unmappedSources, undrivenTargets and verify_facial_animation\'s checks against the rig. Refused with INVALID_ARGUMENT when nothing maps.',
    whenToUse: ['A capture made for one face (ARKit blend shapes, another character) should drive a different rig.'],
    whenNotToUse: ['The curves only need checking (verify_facial_animation) or cleaning (clean_facial_animation).'],
    inputProps: {
      animationPath: STR('The animation sequence to retarget.'),
      meshPath: STR('The target face mesh: its skeleton and morph targets.'),
      skeletonPath: STR('The target skeleton, without a mesh.'),
      targetCurves: NAMES('Target curve names besides the mesh\'s morph targets (rig controls).'),
      mapping: { type: 'array', items: { type: 'object', additionalProperties: false, properties: { from: { type: 'string' }, to: { type: 'string' }, scale: { type: 'number' } }, required: ['from', 'to'] }, description: 'Pairs that win over name matching: source curve, target name, optional scale (default 1).' },
      outputPath: STR('Where to write the retargeted sequence (/Game/...).'),
      ...LIMITS,
    },
    required: ['animationPath'],
    outputProps: { ...CHECKS, mapped: ROWS('from, to, scale.'), unmappedSources: NAMES('Source curves left behind.'), undrivenTargets: NAMES('Target names nothing drives.'), saved: { type: 'boolean', description: 'Saved to disk.' } },
    outputRequired: ['verdict', 'animationPath'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'retarget_facial_animation', animationPath: '/Game/Faces/A_Line01', meshPath: '/Game/MetaHumans/Ada/Face/SK_Face' },
    exampleOutput: { success: true, message: 'Retargeted A_Line01 into A_Line01_Retarget: 49 curves over 241 frames; ok.', verdict: 'ok', animationPath: '/Game/Faces/A_Line01_Retarget.A_Line01_Retarget', mapped: [{ from: 'jawOpen', to: 'CTRL_expressions_jawOpen', scale: 1 }], unmappedSources: ['tongueOut'] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.make_lipsync`, action: 'make_lipsync', family: F,
    topics: ['make lip sync from audio', 'audio driven jaw', 'generate mouth animation', 'lipsync from voice line', 'jaw open from sound'],
    summary: 'Make a mouth for a voice line: the sound wave\'s imported samples heard a frame at a time (frameRate, default 30), the jaw (jawCurve, default jawOpen) opening with loudness above gate (default 0.08 of the loudest frame) times gain, rising over attackMs (default 25) and falling over releaseMs (default 80), and the lips rounding (funnelCurve, default mouthFunnel; empty for none) where the voice has few zero crossings (vowels). leadMs moves the mouth ahead of the sound. Written as a new sequence at outputPath (default the sound\'s path plus _LipSync, made unique; give one under /Game for an engine sound) on meshPath\'s or skeletonPath\'s skeleton, and answered with verify_facial_animation\'s checks against the same voice.',
    whenToUse: ['A voice line needs a moving mouth, or a stand-in lip-sync until a capture arrives.'],
    whenNotToUse: ['A capture exists and should be checked or cleaned (verify_facial_animation, clean_facial_animation).'],
    inputProps: {
      soundPath: STR('The sound wave of the line.'),
      meshPath: STR('The face mesh (its skeleton, and its morph targets to check the curve names against).'),
      skeletonPath: STR('The skeleton, without a mesh.'),
      outputPath: STR('Where to write the sequence (/Game/...).'),
      frameRate: { type: 'number', minimum: 1, maximum: 240, description: 'Frames a second (default 30).' },
      jawCurve: STR('The curve that opens the jaw (default jawOpen).'),
      funnelCurve: STR('The curve that rounds the lips (default mouthFunnel; empty for none).'),
      gain: { type: 'number', minimum: 0, maximum: 10, description: 'Jaw opening per loudness (default 1).' },
      gate: { type: 'number', minimum: 0, maximum: 0.99, description: 'Loudness under this is silence (default 0.08).' },
      attackMs: { type: 'number', minimum: 1, maximum: 1000, description: 'How fast the jaw opens (default 25).' },
      releaseMs: { type: 'number', minimum: 1, maximum: 1000, description: 'How fast it closes (default 80).' },
      leadMs: { type: 'number', minimum: -500, maximum: 500, description: 'Move the mouth this much ahead of the sound (default 0).' },
      ...LIMITS,
    },
    required: ['soundPath'],
    outputProps: { ...CHECKS, soundPath: STR('The sound heard.'), saved: { type: 'boolean', description: 'Saved to disk.' } },
    outputRequired: ['verdict', 'animationPath'],
    effect: 'write', latency: 'interactive', resources: 'low', editorStates: ['edit'], behavior: { idempotency: 'non-idempotent' },
    exampleInput: { action: 'make_lipsync', soundPath: '/Game/Audio/VO_Line01', meshPath: '/Game/Faces/SK_Face', outputPath: '/Game/Faces/A_Line01_Lips' },
    exampleOutput: { success: true, message: 'Made lip-sync for VO_Line01 in A_Line01_Lips: 2 curves over 121 frames; ok.', verdict: 'ok', animationPath: '/Game/Faces/A_Line01_Lips.A_Line01_Lips', lipSync: { mouthCurve: 'jawOpen', lagMs: 0, correlation: 0.97 }, saved: true },
  }),
];
