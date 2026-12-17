#!/usr/bin/env node
/**
 * audit_physics_puzzle and compile_physics_puzzle on platforms built from EngineWire's own tools, in a level of their
 * own: A, B and C in a row (4 m squares, edge to edge, walked between), D 1.5 m past C (a jump every body of the range
 * makes) and F 5 m past D (too far to jump: only a bridge reaches it); a second row A2 to D2 the same, 15 m aside; and a
 * hub H (4 m by 10 m) with two rooms on its +X edge, H1 and H2, 2 m apart.
 *   A crate and a plate on A and a gate between B and C opened by the plate: solvable, and the shortest plan shoves the
 *   crate onto the plate first. With no crate the goal and the gate are the minimal conflict, and F is never reached.
 *   A jump only the strongest bodies of a wider range make is reported as partial and not planned with. A crate in
 *   the middle of D stands under the arc from C and shuts that jump.
 *   The jump C to D has a band of takeoff points 3 m wide: proven with a takeoff tolerance of 1 m, not of 1.6 m. A body
 *   that brakes in the air (falling braking 1500) makes it only with air control and its input held forward, and falls
 *   short with none; falling friction is read too; a Third-Person-like Character Blueprint's own numbers are read.
 *   Generated puzzles (a crate, two plates, a gate and a bridge to F) are solvable for each seed tried. A generation that
 *   keeps no placement says so (unplaceable, with the rules in conflict and what the body reaches without elements),
 *   and counts that have no place at all are told apart from rules in conflict. A long search keeps to budgetSeconds.
 *   A gate between the hub and one room would stand its wall across the other room's edge with the hub too: given, it
 *   is refused, naming that room; generated, no gate is placed on the hub.
 *   compile writes the elements, the director and a Play test that replays the plan with probe characters: each jump's
 *   probe lands on its platform, the gate stands as the plan leaves it, and the dropped bridge rests at its proven
 *   pitch in the running game. Each puzzle gets a director Blueprint and a probe of its own beside it: a second puzzle
 *   on the second row, solved by the Third-Person-like character, keeps its own director and probe, and the first
 *   puzzle's Play test still passes after it; a third puzzle may not take over the first one's director, and the first
 *   one is not recompiled while its probe stands placed in the level. A recompile refused before it writes (a folder
 *   in engine content, two of its actors labelled alike), and one that fails half-way (its director Blueprint cannot
 *   take the recipe, after that Blueprint's probe was saved), leave the level as it was and the first puzzle's test
 *   still passes. A plank from D across the 5 m gap to F, dropped once the crate is shoved onto the plate on A, is
 *   planned, written and replayed the same way; within 3 actions it has no plan; rebuilt on the same Blueprint, it
 *   keeps its director and removes exactly its own elements, and a Play test that would stop holding before its replay
 *   ends is not kept; rebuilt on another Blueprint, its director is replaced. A gate between platforms that do not face
 *   each other and a bridge that does not fit are refused before anything is written. A search of a minute or more
 *   answers, and the editor answers other calls meanwhile. Play and a generate given with elements are refused.
 *   Platforms are named by label or by their index in platforms (an index past the list is refused); a jump speed
 *   as low as the record allows is taken.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/PhysicsPuzzle_${ts}`;
const LEVEL = `PhysicsPuzzle_${ts}`;
const OWN = `/Game/Puzzle/${LEVEL}`; // where a puzzle's director Blueprint goes when the call names none
const P = (n) => `PZ${n}_${ts}`;
const [A, B, C, D, F] = ['A', 'B', 'C', 'D', 'F'].map(P);
const [A2, B2, C2, D2] = ['A2', 'B2', 'C2', 'D2'].map(P);
const [H, H1, H2] = ['H', 'H1', 'H2'].map(P);
const PREFIX = `PZ_${ts}`;
const TP = `${DIR}/BP_ThirdPersonLike`;
const R = 'structuredContent.result';
const E = 'structuredContent.typedError.unrealDetail'; // a refusal's own report
const CUBE = '/Engine/BasicShapes/Cube';
const platform = (name, x, y = 0, wide = 4) => ({ scenario: `Setup: platform ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: name, location: { x, y, z: -50 }, scale: [4, wide, 1] }, options: { generateTest: false }, expected: 'success' });
const ROW = [A, B, C, D, F];
// a plank across the 5 m gap from D to F, dropped once a crate is shoved onto the plate beside it on A
const SPANNED = { platforms: ROW, start: A, goal: F, crates: [{ platform: A }], plates: [{ platform: A, name: 'P1' }], bridges: [{ between: [D, F], plate: 'P1', name: 'Plank' }], minOverlapCm: 40, crateCm: 60 };
const GATED = { platforms: ROW, start: A, goal: D, plates: [{ platform: A, name: 'P1' }], gates: [{ between: [B, C], plates: ['P1'], name: 'G1' }] };
const GATED2 = { platforms: [A2, B2, C2, D2], start: A2, goal: D2, crates: [{ platform: A2 }], plates: [{ platform: A2, name: 'P1' }], gates: [{ between: [B2, C2], plates: ['P1'], name: 'G1' }] };
// the first puzzle: generated on the first row
const FIRST = { action: 'compile_physics_puzzle', platforms: ROW, start: A, goal: F, generate: { crates: 1, plates: 2, gates: 1, bridges: 1, seed: 1 }, actorName: PREFIX, puzzleFolder: `${DIR}/Puzzle`, keepPlayTest: true };
// more crates, plates and gates than five platforms take: no placement, after a search that takes a while
const CROWDED = { platforms: ROW, start: A, goal: F, generate: { crates: 6, plates: 8, gates: 6, bridges: 0, seed: 1 }, horizon: 60 };
const C_TO_D = { from: C, to: D, kind: 'jump' };
// the hub, x -200..200 and y 5500..6500; H1 (y 5500..5800) and H2 (y 6000..6500) on its +X edge, x 200..600
const HUB = { platforms: [H, H1, H2], start: H, goal: H2 };
const PROBE = `${OWN}/BP_${PREFIX}_Director_Probe`; // the first puzzle's probe, beside its director Blueprint

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: LEVEL, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  platform(A, 0), platform(B, 400), platform(C, 800), platform(D, 1350), platform(F, 2250),
  platform(A2, 0, 1500), platform(B2, 400, 1500), platform(C2, 800, 1500), platform(D2, 1350, 1500),
  platform(H, 0, 6000, 10), platform(H1, 400, 5650, 3), platform(H2, 400, 6250, 5),
  { scenario: 'Setup: the player starts away from the puzzle', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: P('Start'), location: { x: 0, y: 4000, z: 200 } }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'Setup: a Third-Person-like character (falling braking 1500, air control 0.35)', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_ThirdPersonLike', savePath: DIR, parentClass: '/Script/Engine.Character', properties: {
    'CollisionCylinder.CapsuleRadius': 42, 'CollisionCylinder.CapsuleHalfHeight': 96, 'CharacterMovement.JumpZVelocity': 700, 'CharacterMovement.MaxWalkSpeed': 500,
    'CharacterMovement.AirControl': 0.35, 'CharacterMovement.BrakingDecelerationFalling': 1500 } }, expected: 'success', assertions: [
    { path: `${R}.appliedProperties`, length: 6, label: 'every number set' }] },
  { scenario: 'Setup: an Actor Blueprint whose PuzzleGates is a Boolean', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Conflicted', savePath: DIR, parentClass: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: its PuzzleGates variable', toolName: 'manage_blueprint', arguments: { action: 'add_variable', blueprintPath: `${DIR}/BP_Conflicted`, variableName: 'PuzzleGates', variableType: 'Boolean' }, expected: 'success' },

  { scenario: 'AUDIT: a crate, a plate and the gate it opens', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED, crates: [{ platform: A }] }, options: { maxReplyChars: 30000 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.shortest`, equals: true, label: 'shortest' },
    { path: `${R}.replayed`, equals: true, label: 'replayed' },
    { path: `${R}.plan.0`, includes: 'onto plate P1', label: 'the crate onto the plate first' },
    { path: `${R}.plan`, length: 4, label: 'shove, walk, walk, jump' },
    { path: `${R}.moves`, includesObject: { ...C_TO_D, reach: 'proven', input: 'any' }, label: 'C to D a proven jump, with or without input' },
    { path: `${R}.platforms.0.crateSpots`, equals: 2, label: 'A holds a free spot and a plate' },
    { path: `${R}.platforms.0.crateClimbWhy`, includes: 'narrower than the capsule', label: 'a crate too narrow to land the capsule on, said plainly' },
    { path: `${R}.budgetSeconds`, equals: 20, label: 'the default budget' },
    { path: `${R}.wallSeconds`, lte: 22, label: 'the whole search within it' },
    { path: `${R}.placed`, exists: false, label: 'nothing placed' }] },
  { scenario: 'AUDIT: no crate to press the plate', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'unsolvable' },
    { path: `${R}.conflict`, length: 2, label: 'the goal and the gate' },
    { path: `${R}.conflict`, includes: 'gate:G1', label: 'the gate in it' },
    { path: `${R}.minimal`, equals: true, label: 'proven minimal' },
    { path: `${R}.reachableAtMost`, includes: D, label: 'D is reached with the gate open' },
    { path: `${R}.neverReached`, includes: F, label: 'F is never reached' }] },
  { scenario: 'AUDIT: a jump only the strongest bodies make', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { jumpZVelocity: [150, 420] } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'not planned with' },
    { path: `${R}.partialJumps`, includesObject: { from: C, to: D, reach: 'some bodies' }, label: 'reported as partial' },
    { path: `${R}.partialJumps.0.why`, includes: 'short', label: 'with why' }] },
  { scenario: 'AUDIT: a crate in the middle of D stands under the arc from C', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], start: C, goal: D, crates: [{ platform: D }] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.moves`, includesObject: { ...C_TO_D, reach: 'proven' }, label: 'the jump itself proven' },
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'but shut by the crate it would come down past' },
    { path: `${R}.conflict`, length: 1, label: 'the goal alone in conflict' },
    { path: `${R}.conflict.0`, equals: 'goal', label: 'no gate in it' }] },
  { scenario: 'AUDIT: a takeoff tolerance of 1 m is inside C to D\'s 3 m band', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], takeoffToleranceCm: 100 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.moves`, includesObject: { ...C_TO_D, reach: 'proven' }, label: 'proven' },
    { path: `${R}.moves.0.takeoffAtCm`, gte: 100, label: 'the replay takes off a metre inside the band' },
    { path: `${R}.moves.0.takeoffBackCm.1`, gte: 300, label: 'a band 3 m deep' }] },
  { scenario: 'AUDIT: a takeoff tolerance of 1.6 m is not', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], takeoffToleranceCm: 160 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'no plan' },
    { path: `${R}.moves`, notIncludesObject: C_TO_D, label: 'C to D not proven' }] },
  { scenario: 'AUDIT: a body that brakes in the air makes C to D with air control and its input held', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { airControl: 0.35, brakingDecelerationFalling: 1500 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.moves`, includesObject: { ...C_TO_D, reach: 'proven', input: 'forward' }, label: 'proven with the input held forward only' },
    { path: `${R}.character.brakingDecelerationFalling`, equals: 1500, label: 'the braking given' },
    { path: `${R}.character.airControl`, equals: 0.35, label: 'the air control given' }] },
  { scenario: 'AUDIT: the same braking with no air control falls short', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { airControl: 0, brakingDecelerationFalling: 1500 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'no plan' },
    { path: `${R}.moves`, notIncludesObject: C_TO_D, label: 'a held input pushes nothing, so it brakes short' }] },
  { scenario: 'AUDIT: falling friction 3 and braking 200', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { fallingLateralFriction: 3, brakingDecelerationFalling: 200 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.moves`, includesObject: { ...C_TO_D, reach: 'proven', input: 'forward' }, label: 'proven with the input held forward' },
    { path: `${R}.character.fallingLateralFriction`, equals: 3, label: 'the friction given' }] },
  { scenario: 'AUDIT: a Third-Person-like class is read, braking and air control with it', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { classPath: TP } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.character.brakingDecelerationFalling`, equals: 1500, label: 'its falling braking' },
    { path: `${R}.character.airControl`, approximately: 0.35, tolerance: 1e-6, label: 'its air control' },
    { path: `${R}.character.halfHeightCm`, equals: 96, label: 'its capsule' },
    { path: `${R}.moves`, includesObject: { ...C_TO_D, reach: 'proven', input: 'forward' }, label: 'C to D with its input held forward' }] },
  ...[1, 2, 3].map(seed => ({ scenario: `AUDIT: generated, seed ${seed}`, toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, start: A, goal: F, generate: { crates: 1, plates: 2, gates: 1, bridges: 1, seed } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.generated.placed`, equals: true, label: 'placed' },
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.shortest`, equals: true, label: 'its plan proven shortest' },
    { path: `${R}.replayed`, equals: true, label: 'replayed' },
    { path: `${R}.bridges.0.fits`, equals: true, label: 'its bridge fits' }] })),
  { scenario: 'AUDIT: a plank to F, dropped by the plate the crate is shoved onto, 40 cm past the far edge', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...SPANNED, horizon: 12, budgetSeconds: 30 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.replayed`, equals: true, label: 'replayed' },
    { path: `${R}.plan.0`, includes: 'onto plate P1', label: 'the crate onto the plate first' },
    { path: `${R}.bridges.0.fits`, equals: true, label: 'the plank fits' },
    { path: `${R}.bridges.0.lengthCm`, gte: 540, label: 'long enough for the 5 m gap and the overlap' },
    { path: `${R}.bridges.0.overlapCm.0`, gte: 39.9, label: 'proven to reach at least 40 cm past F\'s edge' },
    { path: `${R}.horizon`, equals: 12, label: 'within 12 actions' },
    { path: `${R}.wallSeconds`, lte: 32, label: 'within the 30 s budget' }] },
  { scenario: 'AUDIT: the same puzzle within 3 actions has no plan', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...SPANNED, horizon: 3 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'shove, walk, walk, jump and cross take five' },
    { path: `${R}.horizon`, equals: 3, label: 'the horizon given' }] },
  { scenario: 'AUDIT: a plank 3 m long, half a centimetre either way, does not span the 10 m from C to F', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED, crates: [{ platform: A }], bridges: [{ between: [C, F], plate: 'P1', lengthCm: 300, name: 'Short' }], toleranceCm: 0.5 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.bridges.0.fits`, equals: false, label: 'not proven to fit' },
    { path: `${R}.bridges.0.why`, exists: true, label: 'with why' },
    { path: `${R}.verdict`, equals: 'solvable', label: 'D is still reached without it' }] },
  { scenario: 'ERROR: generate with elements given', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED, generate: { crates: 1 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a generate seed below 0', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, generate: { seed: -1 } }, expected: 'error', assertions: [
    { path: 'structuredContent.message', includes: 'seed', label: 'the seed named' }] },
  { scenario: 'ERROR: a gate between platforms set diagonally apart', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [A, C2], plates: [{ platform: A, name: 'P1' }], gates: [{ between: [A, C2], plates: ['P1'], name: 'Corner' }] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'do not face each other', label: 'refused, not built at the origin' }] },
  { scenario: 'ERROR: a gate between the hub and one room would wall off the other room too', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...HUB, crates: [{ platform: H }], plates: [{ platform: H, name: 'P1' }], gates: [{ between: [H, H1], plates: ['P1'], name: 'Hub' }] }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: H2, label: 'the room it would block named' },
    { path: 'structuredContent.message', includes: 'gate another pair', label: 'and what to do' }] },
  { scenario: 'AUDIT: generated on the hub, no gate is placed where its wall would stand in a room\'s way', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...HUB, generate: { crates: 1, plates: 1, gates: 1, bridges: 0 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unplaceable', label: 'unplaceable' },
    { path: `${R}.generated.why`, includes: 'whose wall comes near no other platform', label: 'the gate\'s rule named' },
    { path: `${R}.generated.conflictingRules`, length: 0, label: 'the counts, not a rule' }] },
  { scenario: 'AUDIT: the gated puzzle with its platforms named by index', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, start: 0, goal: 3, crates: [{ platform: 0 }], plates: [{ platform: 0, name: 'P1' }], gates: [{ between: [1, 2], plates: ['P1'], name: 'G1' }] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable, as by label' },
    { path: `${R}.plan`, length: 4, label: 'shove, walk, walk, jump' },
    { path: `${R}.plan.0`, includes: 'onto plate P1', label: 'the crate onto the plate first' }] },
  { scenario: 'ERROR: a platform index past the list', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, start: 0, goal: 9 }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'not a platform index', label: 'named' }] },
  { scenario: 'AUDIT: a 5 cm/s jump, inside the record\'s range, makes no jump', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { jumpZVelocity: 5 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'taken, and too weak to jump' },
    { path: `${R}.character.jumpZVelocity.0`, equals: 5, label: 'the speed given' }] },
  { scenario: 'AUDIT: a generation that keeps no placement says so, and what the body reaches', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [A, B], start: A, goal: B, generate: { crates: 0, plates: 1, gates: 1, bridges: 0 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unplaceable', label: 'unplaceable, not unsolvable' },
    { path: 'structuredContent.message', includes: 'No puzzle was placed', label: 'said so' },
    { path: `${R}.generated.placed`, equals: false, label: 'nothing placed (no crate presses the plate)' },
    { path: `${R}.generated.conflictingRules`, includes: 'solvable', label: 'the rule that cannot hold' },
    { path: `${R}.generated.minimal`, equals: true, label: 'proven minimal' },
    { path: `${R}.generated.reachableWithoutElements`, includes: B, label: 'B is reached with no elements' },
    { path: `${R}.reachableAtMost`, exists: false, label: 'no plan was searched, so no reach of one' },
    { path: `${R}.neverReached`, exists: false, label: 'and no platform called unreachable' },
    { path: `${R}.conflict`, exists: false, label: 'nor a plan\'s conflict' }] },
  { scenario: 'AUDIT: a gate with no plate to open it has no place at all', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [A, B], start: A, goal: B, generate: { crates: 1, plates: 0, gates: 1, bridges: 0 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unplaceable', label: 'unplaceable' },
    { path: `${R}.generated.why`, includes: 'cannot be placed on these platforms', label: 'the counts named, not a rule' },
    { path: `${R}.generated.conflictingRules`, length: 0, label: 'no rule in conflict' }] },
  { scenario: 'AUDIT: the whole search keeps to budgetSeconds', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...CROWDED, budgetSeconds: 5 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.budgetSeconds`, equals: 5, label: 'the budget given' },
    { path: `${R}.wallSeconds`, lte: 7, label: 'every round and shrink step of it within the one deadline' },
    { path: `${R}.plan`, length: 0, label: 'no plan' }] },

  { scenario: 'COMPILE: a generated puzzle, with a Play test', toolName: 'animation_physics', arguments: FIRST, expected: 'success', timeoutMs: 900000, captureResult: { key: 'puzzleTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.director`, equals: `${PREFIX}_Director`, label: 'the director placed' },
    { path: `${R}.blueprintPath`, equals: `${OWN}/BP_${PREFIX}_Director.BP_${PREFIX}_Director`, label: 'a director Blueprint of its own' },
    { path: `${R}.probeClass`, includes: PROBE, label: 'a probe of its own, beside its director Blueprint' },
    { path: `${R}.saved`, includes: PROBE, label: 'the probe saved' },
    { path: `${R}.placed`, length: 5, label: 'a crate, two plates, a gate and a plank placed' },
    { path: `${R}.saved`, includes: `${OWN}/BP_${PREFIX}_Director`, label: 'the director Blueprint saved' },
    { path: `${R}.undo`, exists: true, label: 'the level\'s change one undo step' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: in the running game the plan replays as proven', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:puzzleTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: a second puzzle, on the second row, for the Third-Person-like character', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...GATED2, character: { classPath: TP }, actorName: `${PREFIX}_TP`, puzzleFolder: `${DIR}/Puzzle`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'thirdPersonTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.blueprintPath`, equals: `${OWN}/BP_${PREFIX}_TP_Director.BP_${PREFIX}_TP_Director`, label: 'its own director Blueprint, not the first puzzle\'s' },
    { path: `${R}.probeClass`, includes: `${OWN}/BP_${PREFIX}_TP_Director_Probe`, label: 'its own probe, not the first puzzle\'s' },
    { path: `${R}.removed`, length: 0, label: 'nothing of the first puzzle removed' },
    { path: `${R}.placed`, length: 3, label: 'a crate, a plate and a gate placed' },
    { path: `${R}.moves`, includesObject: { from: C2, to: D2, kind: 'jump', reach: 'proven', input: 'forward' }, label: 'its jump needs the input held' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: the Third-Person-like probe, braking in the air, lands as proven', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:thirdPersonTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'RUN: the first puzzle still replays as proven after the second was compiled', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:puzzleTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'ERROR: a third puzzle may not take over the first one\'s director Blueprint', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...GATED, crates: [{ platform: A }], actorName: `${PREFIX}_Third`, blueprintPath: `${OWN}/BP_${PREFIX}_Director`, puzzleFolder: `${DIR}/Puzzle` }, expected: 'error|BLUEPRINT_IN_USE', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'refused before any write' }] },
  { scenario: 'ERROR: a bridge not proven to fit is not built', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...GATED, crates: [{ platform: A }], bridges: [{ between: [C, F], plate: 'P1', lengthCm: 300, name: 'Short' }], actorName: `${PREFIX}_Short`, puzzleFolder: `${DIR}/Puzzle` }, expected: 'error|BRIDGE_UNPROVEN', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'refused before any write' }] },
  { scenario: 'Setup: the first puzzle\'s probe placed in the level', toolName: 'control_actor', arguments: { action: 'spawn', classPath: PROBE, actorName: P('ProbeSeen'), location: { x: 0, y: 9000, z: 300 } }, expected: 'success' },
  { scenario: 'ERROR: a recompile of the first puzzle while its probe stands in the level is refused before it writes', toolName: 'animation_physics', arguments: FIRST, expected: 'error|BLUEPRINT_IN_USE', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: P('ProbeSeen'), label: 'the placed probe named' },
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'nothing written' }] },
  { scenario: 'Cleanup: the placed probe', toolName: 'control_actor', arguments: { action: 'delete', actorName: P('ProbeSeen') }, expected: 'success' },
  { scenario: 'ERROR: two of a puzzle\'s actors labelled alike', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...GATED, crates: [{ platform: A }], plates: [{ platform: A, name: 'Director' }], gates: [{ between: [B, C], plates: ['Director'], name: 'G1' }], actorName: `${PREFIX}_Dup`, puzzleFolder: `${DIR}/Puzzle` }, expected: 'error|INVALID_ARGUMENT', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: `${PREFIX}_Dup_Director`, label: 'the plate and the director named alike' },
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'nothing written' }] },
  { scenario: 'ERROR: a recompile of the first puzzle into engine content is refused before it writes', toolName: 'animation_physics', arguments: { ...FIRST, puzzleFolder: `/Engine/EngineWirePuzzle_${ts}` }, expected: 'error|ENGINE_CONTENT', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'nothing written' }] },
  { scenario: 'ERROR: a recompile of the first puzzle that fails half-way, its director Blueprint unable to take the recipe', toolName: 'animation_physics', arguments: { ...FIRST, blueprintPath: `${DIR}/BP_Conflicted` }, expected: 'error|VARIABLE_TYPE_CONFLICT', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.message', includes: 'The level was left as it was', label: 'the level untouched' },
    { path: `${E}.saved`, includes: `${DIR}/BP_Conflicted_Probe`, label: 'and that Blueprint\'s probe, saved before it stopped, named' },
    { path: `${E}.saved`, notIncludes: PROBE, label: 'the first puzzle\'s probe untouched' },
    { path: `${E}.authoring`, exists: true, label: 'the recipe\'s report' }] },
  { scenario: 'VERIFY: the first puzzle\'s director is still in the level', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${PREFIX}_Director` }, expected: 'success' },
  { scenario: 'RUN: the first puzzle still replays as proven after the refused recompiles', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:puzzleTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: a search of a minute or more answers, and the editor answers meanwhile', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...CROWDED, budgetSeconds: 120, actorName: `${PREFIX}_Crowded`, puzzleFolder: `${DIR}/Puzzle` }, expected: 'error|PUZZLE_UNPLACEABLE', timeoutMs: 300000,
    alongside: { afterMs: 1500, toolName: 'control_actor', arguments: { action: 'get_transform', actorName: A }, expected: 'success' }, assertions: [
    { path: `${E}.verdict`, equals: 'unplaceable', label: 'no placement kept' },
    { path: `${E}.wallSeconds`, lte: 125, label: 'within its 120 s, not a multiple of it' },
    { path: 'structuredContent.message', includes: 'Nothing was written', label: 'nothing written' }] },
  { scenario: 'Cleanup: the first puzzle alone, before the plank puzzle is built on its platforms', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWire physics puzzle:${PREFIX}` }, expected: 'success' },
  { scenario: 'COMPILE: the plank puzzle, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...SPANNED, horizon: 12, budgetSeconds: 30, blueprintPath: `${DIR}/BP_PlankDirector`, actorName: `${PREFIX}_Plank`, puzzleFolder: `${DIR}/Puzzle`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'plankTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.director`, equals: `${PREFIX}_Plank_Director`, label: 'the director placed' },
    { path: `${R}.placed`, length: 3, label: 'a crate, a plate and a plank placed' },
    { path: `${R}.bridges.0.fits`, equals: true, label: 'the plank fits' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: in the running game the crate drops the plank, and it rests at its proven pitch', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:plankTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: the plank puzzle rebuilt on its Blueprint keeps its director and removes its own elements, and a test that stops before its replay ends is not kept', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...SPANNED, horizon: 12, budgetSeconds: 30, blueprintPath: `${DIR}/BP_PlankDirector`, actorName: `${PREFIX}_Plank`, puzzleFolder: `${DIR}/Puzzle`, keepPlayTest: true, playTestHoldSeconds: 2 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.removed`, includes: `${PREFIX}_Plank_Plank`, label: 'its earlier plank removed' },
    { path: `${R}.removed`, notIncludes: `${PREFIX}_Plank_Director`, label: 'its director kept' },
    { path: `${R}.director`, equals: `${PREFIX}_Plank_Director`, label: 'and driving the rebuilt puzzle' },
    { path: `${R}.removed`, notIncludes: `${PREFIX}_TP_Director`, label: 'not the other puzzle\'s' },
    { path: `${R}.playTest.kept`, equals: false, label: 'not kept' },
    { path: `${R}.playTest.why`, includes: 'ends before the plan\'s replay', label: 'and why' }] },
  { scenario: 'COMPILE: the plank puzzle rebuilt on another Blueprint replaces its director', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...SPANNED, horizon: 12, budgetSeconds: 30, blueprintPath: `${DIR}/BP_PlankDirector2`, actorName: `${PREFIX}_Plank`, puzzleFolder: `${DIR}/Puzzle` }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.removed`, includes: `${PREFIX}_Plank_Director`, label: 'the director on the old Blueprint taken away' },
    { path: `${R}.director`, equals: `${PREFIX}_Plank_Director`, label: 'one placed under the same name' },
    { path: `${R}.blueprintPath`, equals: `${DIR}/BP_PlankDirector2.BP_PlankDirector2`, label: 'running the new Blueprint' },
    { path: `${R}.probeClass`, includes: `${DIR}/BP_PlankDirector2_Probe`, label: 'with a probe beside it' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...GATED }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:puzzleTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Third-Person-like puzzle\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:thirdPersonTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the plank puzzle\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:plankTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the puzzles', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'EngineWire physics puzzle' }, expected: 'success|not found' },
  ...[...ROW, A2, B2, C2, D2, H, H1, H2, P('Start')].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the puzzles\' own director Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', path: OWN, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('physics-puzzle', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
