/**
 * Gameplay camera records: verify_gameplay_camera measures the camera the player sees while their pawn walks and turns
 * through a fixed probe; tune_gameplay_camera moves a spring arm to fix what the probe finds. Answered by the
 * EngineWireCinematics domain pack (plugins/EngineWire/Source/EngineWireCinematics/Private/Camera/). The Play world is
 * stepped by hand at a fixed rate, so the same probe from the same place gives the same numbers.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const T = 'manage_character';
const F = 'gameplay_camera';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const PROBE_INPUT: Record<string, JsonObject> = {
  targets: { type: 'array', items: { type: 'string' }, description: 'Actors (enemies, objectives) the camera should keep in view; each gets a row of how often it was on screen and seen.' },
  target: STR('One target actor instead of targets.'),
  stepHz: { type: 'number', minimum: 10, maximum: 240, description: 'The rate the world is stepped and sampled at (default 60).' },
  playerScreenHeight: { type: 'number', minimum: 0.02, maximum: 1, description: 'The share of the frame height the player should fill (default 0.3); under half of it is player_small, over twice player_large.' },
  jitterCm: { type: 'number', minimum: 0.01, description: 'A step-to-step zig-zag of the camera at least this big is jitter (default 0.5).' },
  maxTurnDegS: { type: 'number', minimum: 1, description: 'The camera turning faster than this is a whip (default 720).' },
};

const MEASURED: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: no problem found (notes may remain).' },
  problems: ROWS('Each problem: check (occluded, clipping, lost_player, pop, jitter, whip, fov_jump), count, text, at (up to 10 times).'),
  notes: ROWS('Worth knowing: brief_occlusion, roll, pawn_still, player_small, player_large, target_out_of_frame; check, count, text, at.'),
  samples: NUM('Samples taken.'),
  seconds: NUM('The probe\'s length.'),
  distanceCm: NUM('The median distance from the camera to the player.'),
  lagCm: NUM('The most the distance strayed from its median (how far the camera trails or closes in).'),
  playerScreenHeight: NUM('The median share of the frame height the player fills.'),
  hiddenSamples: NUM('Samples with every sight line to the player blocked.'),
  maxTurnDegS: NUM('The camera\'s fastest turn.'),
  pawnTravelCm: NUM('How far the player moved in the probe.'),
  targets: ROWS('One per target: target, onScreen and seen (shares of the samples), and blockedBy (the actor that hides it most often, when something does).'),
};

const PROBE = 'The probe: the player\'s pawn is put back where it stood and the world stepped a second so a lagging camera settles; then the pawn stands, walks forward, turns round while walking, strafes, backs up, looks up and down, and stands (7 seconds), and every step the player camera manager\'s view (whatever drives it: a spring arm, a Gameplay Cameras rig, a camera manager subclass) is sampled with the pawn and the targets. The pawn and its control rotation are put back after, so the session goes on as it was.';

export const CAMERA_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.verify_gameplay_camera`, action: 'verify_gameplay_camera', family: F,
    topics: ['check gameplay camera', 'camera feel', 'camera clipping through walls', 'camera jitter', 'player hidden behind wall', 'combat framing', 'third person camera check', 'camera keeps enemy in view'],
    summary: `Measure the camera the player sees in a running Play session. ${PROBE} Problems: occluded (the player hidden 0.2 s or more), clipping (the near plane inside a wall), lost_player (outside the middle 90% of the frame, or behind), pop (the camera jumping 30 cm or more beyond the player's own move: an arm snapping), jitter, whip (turning faster than maxTurnDegS), fov_jump. Notes: brief_occlusion, roll, pawn_still (the player hardly moved: movement off or boxed in, so the camera was seen only standing), player_small, player_large, target_out_of_frame. Refused with NOT_PLAYING, NO_PLAYER_PAWN or NOT_FOUND.`,
    whenToUse: ['A game camera should be checked for feel: clipping, jitter, losing the player, keeping the enemy in view.', 'A camera change should be compared with before (the numbers repeat).'],
    whenNotToUse: ['The camera should be fixed (tune_gameplay_camera).', 'A Character has no camera yet (configure_character camera_component).', 'The player is lost at a moment of the game (a launch, a long fall), which the probe does not play: control_actor sample_motion with a judge clause on outOfPicture watches it.'],
    inputProps: PROBE_INPUT,
    required: [],
    outputProps: { ...MEASURED, pawn: STR('The pawn probed.'), cameraManager: STR('The player camera manager\'s class.') },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['pie'],
    exampleInput: { action: 'verify_gameplay_camera', targets: ['Boss'] },
    exampleOutput: { success: true, message: 'Probed the camera on BP_Hero_C_0 for 7.0 s: problems.', verdict: 'problems', problems: [{ check: 'clipping', count: 12, text: 'Samples with the camera\'s near plane inside blocking geometry: the view cuts into walls.', at: ['3.12 s'] }], distanceCm: 402.5, playerScreenHeight: 0.34, targets: [{ target: 'Boss', onScreen: 0.62, seen: 0.55 }] },
  }),
  buildRecord({
    parentTool: T, id: `${T}.tune_gameplay_camera`, action: 'tune_gameplay_camera', family: F,
    topics: ['tune gameplay camera', 'fix camera clipping', 'fix camera jitter', 'spring arm tuning', 'camera too close or too far', 'fix the player camera while playing', 'improve camera feel', 'auto tune camera'],
    summary: `Tune the player pawn's spring arm in a running Play session by measuring it. ${PROBE} The arm is scored by verify_gameplay_camera's findings (clipping, pop and lost_player weigh three times), hidden samples, targets not seen and how far the player's size on screen is from playerScreenHeight; then, for rounds rounds, each change (collision test on, the arm fitted to the player's size, the arm 25% longer or shorter, the socket 40 cm higher, camera lag on or off or tighter, rotation lag on or off) is probed and kept when it scores better. With apply (default) the kept arm is written to the pawn's Blueprint (the component template, in whichever parent Blueprint adds it), compiled and saved, and the live arm keeps it. Refused with NOT_PLAYING, NO_PLAYER_PAWN, NOT_TUNABLE (no spring arm) or NOT_FOUND.`,
    whenToUse: ['A third person camera clips, pops, loses the player or frames them too small or large, and should be fixed.'],
    whenNotToUse: ['The camera should only be measured (verify_gameplay_camera).', 'A specific arm length is wanted (configure_character camera_component).'],
    inputProps: {
      ...PROBE_INPUT,
      rounds: { type: 'number', minimum: 1, maximum: 8, description: 'Passes over the changes (default 3); each pass probes every change.' },
      apply: { type: 'boolean', description: 'Write the kept arm to the Blueprint and save it (default true); false only reports.' },
    },
    required: [],
    outputProps: {
      verdict: MEASURED.verdict,
      scoreBefore: NUM('The score before (lower is better; 0 is a clean probe at the wanted size).'),
      scoreAfter: NUM('The score of the arm kept.'),
      kept: { type: 'array', items: { type: 'string' }, description: 'The changes kept, in order, each with the score it reached.' },
      armBefore: OBJ('The arm before: targetArmLength, socketOffset, collisionTest, probeSize, cameraLag, cameraLagSpeed, rotationLag, rotationLagSpeed.'),
      armAfter: OBJ('The arm kept, the same fields.'),
      before: OBJ('verify_gameplay_camera\'s measurement before.'),
      after: OBJ('Its measurement of the arm kept.'),
      pawn: STR('The pawn tuned.'),
      blueprint: STR('The Blueprint whose arm was written (empty when none was).'),
      saved: { type: 'boolean', description: 'The Blueprint was compiled and saved.' },
      notSavedBecause: { type: 'string', description: 'With saved false: a C++ spring arm (no Blueprint template to write) or a refused save.' },
    },
    outputRequired: ['verdict', 'scoreBefore', 'scoreAfter'],
    effect: 'write', latency: 'long-running', resources: 'high', editorStates: ['pie'], behavior: { idempotency: 'non-idempotent', longRunning: true },
    exampleInput: { action: 'tune_gameplay_camera', targets: ['Boss'], playerScreenHeight: 0.35 },
    exampleOutput: { success: true, message: 'Tuned BP_Hero_C_0\'s camera: score 41.0 to 2.5 in 2 changes; ok, written to BP_Hero.', verdict: 'ok', scoreBefore: 41, scoreAfter: 2.5, kept: ['camera collision on (score 6.0)', 'arm shorter (score 2.5)'], blueprint: '/Game/BP_Hero.BP_Hero', saved: true },
  }),
];
