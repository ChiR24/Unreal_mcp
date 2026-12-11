#!/usr/bin/env node
/**
 * audit_physics_puzzle and compile_physics_puzzle on platforms built from EngineWire's own tools, in a level of their
 * own: A, B and C in a row (4 m squares, edge to edge, walked between), D 1.5 m past C (a jump every body of the range
 * makes) and F 5 m past D (too far to jump: only a bridge reaches it).
 *   A crate and a plate on A and a gate between B and C opened by the plate: solvable, and the shortest plan shoves the
 *   crate onto the plate first. With no crate the goal and the gate are the conflict, and C and beyond are never reached.
 *   A jump only the strongest bodies of a wider range make is reported as partial and not planned with.
 *   Generated puzzles (a crate, two plates, a gate and a bridge to F) are solvable for each seed tried.
 *   compile writes the elements, the director and a Play test that replays the plan with probe characters: each jump's
 *   probe lands on its platform, the gate stands as the plan leaves it, and the dropped bridge rests at its proven
 *   pitch in the running game. A plank from D across the 5 m gap to F, dropped once the crate is shoved onto the plate
 *   on A (60 cm crates, 40 cm past F's edge, at most 12 actions and 30 s), is planned, written and replayed the same
 *   way; within 3 actions it has no plan. Play and a generate given with elements are refused.
 *   Platforms are named by label or by their index in platforms (an index past the list is refused); a jump speed
 *   as low as the record allows is taken; a generation that places nothing still names what the body reaches.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/PhysicsPuzzle_${ts}`;
const P = (n) => `PZ${n}_${ts}`;
const [A, B, C, D, F] = ['A', 'B', 'C', 'D', 'F'].map(P);
const PREFIX = `PZ_${ts}`;
const R = 'structuredContent.result';
const CUBE = '/Engine/BasicShapes/Cube';
const platform = (name, x) => ({ scenario: `Setup: platform ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: name, location: { x, y: 0, z: -50 }, scale: [4, 4, 1] }, options: { generateTest: false }, expected: 'success' });
const ROW = [A, B, C, D, F];
// a plank across the 5 m gap from D to F, dropped once a crate is shoved onto the plate beside it on A
const SPANNED = { platforms: ROW, start: A, goal: F, crates: [{ platform: A }], plates: [{ platform: A, name: 'P1' }], bridges: [{ between: [D, F], plate: 'P1', name: 'Plank' }], minOverlapCm: 40, crateCm: 60 };
const GATED = { platforms: ROW, start: A, goal: D, plates: [{ platform: A, name: 'P1' }], gates: [{ between: [B, C], plates: ['P1'], name: 'G1' }] };

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `PhysicsPuzzle_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  platform(A, 0), platform(B, 400), platform(C, 800), platform(D, 1350), platform(F, 2250),
  { scenario: 'Setup: the player starts away from the puzzle', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: P('Start'), location: { x: 0, y: 4000, z: 200 } }, options: { generateTest: false }, expected: 'success' },

  { scenario: 'AUDIT: a crate, a plate and the gate it opens', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED, crates: [{ platform: A }] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.shortest`, equals: true, label: 'shortest' },
    { path: `${R}.replayed`, equals: true, label: 'replayed' },
    { path: `${R}.plan.0`, includes: 'onto plate P1', label: 'the crate onto the plate first' },
    { path: `${R}.plan`, length: 4, label: 'shove, walk, walk, jump' },
    { path: `${R}.moves`, includesObject: { from: C, to: D, kind: 'jump', reach: 'proven' }, label: 'C to D a proven jump' },
    { path: `${R}.platforms.0.crateSpots`, equals: 2, label: 'A holds a free spot and a plate' },
    { path: `${R}.placed`, exists: false, label: 'nothing placed' }] },
  { scenario: 'AUDIT: no crate to press the plate', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'unsolvable' },
    { path: `${R}.conflict`, length: 2, label: 'a minimal conflict' },
    { path: `${R}.conflict`, includes: 'gate:G1', label: 'the gate in it' },
    { path: `${R}.neverReached`, includes: F, label: 'F is never reached' }] },
  { scenario: 'AUDIT: a jump only the strongest bodies make', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { jumpZVelocity: [150, 420] } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'not planned with' },
    { path: `${R}.partialJumps`, includesObject: { from: C, to: D, reach: 'some bodies' }, label: 'reported as partial' }] },
  ...[1, 2, 3].map(seed => ({ scenario: `AUDIT: generated, seed ${seed}`, toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, start: A, goal: F, generate: { crates: 1, plates: 2, gates: 1, bridges: 1, seed } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.generated.placed`, equals: true, label: 'placed' },
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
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
    { path: `${R}.solveSeconds`, lte: 30, label: 'within the 30 s budget' }] },
  { scenario: 'AUDIT: the same puzzle within 3 actions has no plan', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...SPANNED, horizon: 3 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'shove, walk, walk, jump and cross take five' },
    { path: `${R}.horizon`, equals: 3, label: 'the horizon given' }] },
  { scenario: 'ERROR: generate with elements given', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', ...GATED, generate: { crates: 1 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'AUDIT: the gated puzzle with its platforms named by index', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, start: 0, goal: 3, crates: [{ platform: 0 }], plates: [{ platform: 0, name: 'P1' }], gates: [{ between: [1, 2], plates: ['P1'], name: 'G1' }] }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable, as by label' },
    { path: `${R}.plan`, length: 4, label: 'shove, walk, walk, jump' },
    { path: `${R}.plan.0`, includes: 'onto plate P1', label: 'the crate onto the plate first' }] },
  { scenario: 'ERROR: a platform index past the list', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: ROW, start: 0, goal: 9 }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'not a platform index', label: 'named' }] },
  { scenario: 'AUDIT: a 5 cm/s jump, inside the record\'s range, makes no jump', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [C, D], character: { jumpZVelocity: 5 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'unsolvable', label: 'taken, and too weak to jump' },
    { path: `${R}.character.jumpZVelocity.0`, equals: 5, label: 'the speed given' }] },
  { scenario: 'AUDIT: a generation that places nothing still names what the body reaches', toolName: 'animation_physics', arguments: { action: 'audit_physics_puzzle', platforms: [A, B], start: A, goal: B, generate: { crates: 0, plates: 1, gates: 1, bridges: 0 } }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.generated.placed`, equals: false, label: 'nothing placed (no crate presses the plate)' },
    { path: `${R}.reachableAtMost`, includes: A, label: 'the start is reached' },
    { path: `${R}.neverReached`, length: 0, label: 'no platform called unreachable' }] },

  { scenario: 'COMPILE: a generated puzzle, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', platforms: ROW, start: A, goal: F, generate: { crates: 1, plates: 2, gates: 1, bridges: 1, seed: 1 }, blueprintPath: `${DIR}/BP_PuzzleDirector`, actorName: PREFIX, puzzleFolder: `${DIR}/Puzzle`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'puzzleTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.director`, equals: `${PREFIX}_Director`, label: 'the director placed' },
    { path: `${R}.placed`, length: 5, label: 'a crate, two plates, a gate and a plank placed' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: in the running game the plan replays as proven', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:puzzleTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Cleanup: the generated puzzle, before the next is built on the same platforms', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'EngineWire physics puzzle' }, expected: 'success' },
  { scenario: 'COMPILE: the plank puzzle, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...SPANNED, horizon: 12, budgetSeconds: 30, blueprintPath: `${DIR}/BP_PuzzleDirector`, actorName: `${PREFIX}_Plank`, puzzleFolder: `${DIR}/Puzzle`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'plankTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'solvable', label: 'solvable' },
    { path: `${R}.director`, equals: `${PREFIX}_Plank_Director`, label: 'the director placed' },
    { path: `${R}.placed`, length: 3, label: 'a crate, a plate and a plank placed' },
    { path: `${R}.bridges.0.fits`, equals: true, label: 'the plank fits' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: in the running game the crate drops the plank, and it rests at its proven pitch', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:plankTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_physics_puzzle', ...GATED }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:puzzleTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the plank puzzle\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:plankTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the puzzle', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'EngineWire physics puzzle' }, expected: 'success|not found' },
  ...[...ROW, P('Start')].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('physics-puzzle', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
