/**
 * Combat feel records (2 actions): compile_combat_feel writes a frame-data melee moveset onto a Character Blueprint
 * (combos, an input buffer, hit pause, knockback and camera shake) and proves it with audit_combat_feel, which holds
 * the compiled CombatStep to its model frame by frame.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const T = 'manage_combat';
const F = 'combat_feel';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const MOVE = {
  type: 'object',
  additionalProperties: false,
  required: ['name'],
  properties: {
    name: { type: 'string', description: 'The move\'s name, unique in the set.' },
    startup: { type: 'integer', minimum: 1, maximum: 120, description: 'Frames (60 a second) before it can hit (default 4).' },
    active: { type: 'integer', minimum: 1, maximum: 120, description: 'Frames it can hit (default 3).' },
    recovery: { type: 'integer', minimum: 1, maximum: 240, description: 'Frames after (default 12).' },
    cancelFrom: { type: 'integer', minimum: 0, description: 'First frame of the cancel window, from the move\'s first frame (default the first recovery frame).' },
    cancelTo: { type: 'integer', minimum: 0, description: 'Last frame of the cancel window (default its last frame).' },
    damage: { type: 'number', minimum: 0, maximum: 100000, description: 'ApplyDamage per target (default 10).' },
    range: { type: 'number', minimum: 10, maximum: 5000, description: 'Horizontal reach from the pawn\'s location to a target\'s body (its root component\'s bounds, the narrower side), cm (default 150).' },
    arc: { type: 'number', minimum: 1, maximum: 360, description: 'Width of the arc in front, degrees (default 100).' },
    height: { type: 'number', minimum: 10, maximum: 2000, description: 'Most height from the pawn to a target\'s body (above or below its root component\'s bounds), cm (default 120).' },
    knockback: { type: 'number', minimum: 0, maximum: 10000, description: 'Launch speed away from the pawn for a Character hit no heavier than the pawn (a heavier one, by CharacterMovement Mass, in proportion less), cm/s (default 300).' },
    lift: { type: 'number', minimum: 0, maximum: 10000, description: 'Upward launch speed, cm/s (default 0).' },
    hitstop: { type: 'integer', minimum: 0, maximum: 60, description: 'Hit pause, frames (default grows with damage: round(4 + damage/4), 2 to 20).' },
    shake: { type: 'number', minimum: 0, maximum: 1, description: 'Camera trauma a hit adds (default 0.25).' },
    chain: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['input', 'to'], properties: { input: { type: 'integer', minimum: 0, description: 'Index into inputs.' }, to: { type: 'string', description: 'The move it cancels into.' } } }, description: 'Combos: a press of input inside the cancel window starts to.' },
  },
} as const;

export const COMBAT_FEEL_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_combat_feel`, action: 'compile_combat_feel', family: F,
    topics: ['combat feel', 'melee combo', 'hit stop', 'hitstop', 'hit pause', 'screen shake on hit', 'frame data', 'input buffer', 'cancel window', 'punchy combat', 'brawler attacks', 'light and heavy attack'],
    summary: 'Write a melee moveset onto a Character Blueprint and prove it. Each move is frame data at 60 steps a second (startup, active, recovery) run by a CombatStep function on a 1/60 s looping timer: a key press (Enhanced Input, one binding per input) is buffered for buffer frames; from idle it starts its input\'s move; inside a move\'s cancel window it chains into the move its chain names. On an active frame every target (targetClass, default Pawn) whose body (its root component\'s bounds, so a big target is struck at its side and middle) is within the move\'s range and height, its centre in a horizontal arc in front, is hit once per swing (with teamVariable, never one of the pawn\'s own side): ApplyDamage, a launch away and up for a Character (scaled down by how much heavier its CharacterMovement Mass is than the pawn\'s, so a heavy boss is staggered, not thrown), the OnCombatHit dispatcher; then a hit pause (hitstop frames, the pawn and those hit slowed to freezeDilation) and camera trauma: the camera component turns by trauma squared times shakeAngle on Perlin noise, trauma decaying by shakeDecay a second. Without moves: Jab, Cross, Hook on the light input (LeftMouseButton) and a Heavy (RightMouseButton) that Jab and Cross cancel into. Every value is a Blueprint default a designer can edit. The proof is audit_combat_feel. With keepPlayTest each pawn of the class in the open level (and the player, when the level\'s game mode gives one) is also kept as a Play test of the level: in the running game its move is idle or one of the moveset, its frame within the longest move, its buffer empty or one of the inputs, its hit pause at most the longest hitstop and its trauma in 0..1. The pawn the player plays (the game mode\'s pawn from the level\'s one Player Start, or a placed pawn with Auto Possess Player 0), with no target in reach, is also driven: the test presses the first input that starts a move at 1 s, and judges the model\'s 60 Hz trajectory from that press frame by frame: idle before, the move it starts while every possible start agrees, its frame against the clock (FeelFrame in floor((t - 1) * 60) - k .. floor((t - 1) * 60)), idle after; a moveset retimed or an input that no longer starts its move fails it. Refused: NOT_A_CHARACTER_BLUEPRINT, INVALID_ARGUMENT (also a teamVariable the Blueprint lacks or of a type a team cannot be), COMPONENT_NOT_FOUND, NOT_FOUND.',
    whenToUse: ['A character should punch, slash or combo with weight: hit pause, knockback, screen shake, buffered inputs and cancel windows, tuned as frame data.'],
    whenNotToUse: ['Checking one: audit_combat_feel.', 'A gun or projectile: configure_projectile.', 'A one-off attack ability: manage_gas.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      moves: { type: 'array', minItems: 1, maxItems: 12, items: MOVE, description: 'The moveset (default the four-move string above).' },
      inputs: { type: 'array', minItems: 1, maxItems: 4, items: { type: 'object', additionalProperties: false, required: ['key'], properties: { key: { type: 'string', description: 'Key name, such as LeftMouseButton or Gamepad_FaceButton_Left.' }, starts: { type: 'string', description: 'The move it starts from idle (none: it only chains).' } } }, description: 'Inputs by index (default light and heavy).' },
      buffer: { type: 'integer', minimum: 0, maximum: 30, description: 'Frames a press waits (default 8).' },
      shakeAngle: { type: 'number', minimum: 0, maximum: 30, description: 'Degrees of camera turn at full trauma (default 4).' },
      shakeDecay: { type: 'number', minimum: 0.1, maximum: 10, description: 'Trauma lost a second (default 1).' },
      freezeDilation: { type: 'number', minimum: 0.01, maximum: 1, description: 'Time dilation during a hit pause (default 0.05).' },
      targetClass: { type: 'string', description: 'The Pawn class hits look for (default /Script/Engine.Pawn).' },
      teamVariable: { type: 'string', description: 'A variable of the Blueprint (Integer, Byte, Boolean, Name or String), such as Team: a target of the class that declares it is struck only when its value differs from the pawn\'s own, so a side never hits itself; a target not of that class (a boss, a monster) has no side and is struck (default none: every target).' },
      camera: { type: 'string', description: 'The camera component the shake turns (default the Blueprint\'s first camera; none: no shake).' },
      ...PLAY_TEST_IN,
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_combat_feel on the class.' },
      camera: { type: 'string', description: 'The camera the shake turns; empty for none.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added.' },
      ...PLAY_TEST_OUT,
    },
    exampleInput: { action: 'compile_combat_feel', blueprintPath: '/Game/Characters/BP_Hero' } }),
  buildRecord({ parentTool: T, id: `${T}.audit_combat_feel`, action: 'audit_combat_feel', family: F,
    topics: ['check combat feel', 'combo does not work', 'attack does not hit', 'hitstop too long', 'input buffer check', 'frame data check'],
    summary: 'Prove a combat feel as the class holds it now (edited defaults included); the level is left as it was. Rules: frames (startup, active, recovery at least a frame; the cancel window inside the move, after startup), chains (they name moves; every move reachable from idle), hitstop (at most 20 frames; more damage never pauses less), buffer (3 to 12 frames), shake (trauma 0 to 1, at most 10 degrees), wiring (CombatStep, its helpers, CombatTick and each input\'s binding compiled), reach (each move, played from idle along its shortest combo, strikes a target in front at half its range), team (with a team variable: targets of the team class are made rivals, and the swing that strikes the rival in front passes by an ally of the pawn\'s side standing on the same spot; an abstract target or team class is stood in for by the pawn\'s own class or a loaded class under it) and conformance: a probe of the class placed out of the level\'s way, with targets in and just out of each arc, has its compiled CombatStep held to the model after every frame (state, who the swing hit, every hit-pause time dilation) along each combo, each input pressed at every frame of each move and past it, mashing, and 16 seeded random plays; restored (probe and targets gone, other targets\' time dilation put back). Refused: NOT_A_COMBAT_FEEL, NOT_FOUND.',
    whenToUse: ['A melee moveset should be checked: do combos chain, do moves land, is the hit pause and buffer in a good range, does the Blueprint do what its frame data says.'],
    whenNotToUse: ['Making one: compile_combat_feel.'],
    inputProps: { blueprintPath: P.blueprintPath }, required: ['blueprintPath'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when the probe could not run, no target could stand in front of it (rules.reach.why), or an ally could be a target and none could stand on its spot (rules.team.why).' },
      failed: { type: 'integer', description: 'Checks broken.' },
      moves: { type: 'integer', description: 'Moves.' },
      inputs: { type: 'integer', description: 'Inputs.' },
      runs: { type: 'integer', description: 'Plays driven through the compiled CombatStep.' },
      frames: { type: 'integer', description: 'CombatStep calls held to the model.' },
      moveset: { type: 'array', items: { ...BOUNDARY }, description: '{name, frames (startup/active/recovery), hitstop, damage, comboDepth}.' },
      rules: { ...BOUNDARY, description: 'frames, chains, hitstop, buffer, shake, wiring, reach, team, conformance and restored, each {checked, failed}; reach and team also give why when they could not be checked (no class of target or ally that can be placed is loaded, one could not be placed, or no target can be on the pawn\'s side, which leaves the team rule nothing to check).' },
      teamVariable: { type: 'string', description: 'The team variable the moveset compares, when it has one.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_combat_feel', blueprintPath: '/Game/Characters/BP_Hero' } }),
];
