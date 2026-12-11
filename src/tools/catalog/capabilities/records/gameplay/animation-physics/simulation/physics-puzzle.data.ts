/**
 * animation_physics puzzle records
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Puzzle/): compile_physics_puzzle, audit_physics_puzzle.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'physics_puzzle';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NAMES = (description: string): JsonObject => ({ type: 'array', items: { type: 'string' }, description });
const PLATFORM: JsonObject = { type: ['string', 'integer'], description: 'A platform: its actor label, or its index in platforms.' };
const RANGE = (description: string, minimum: number, maximum: number): JsonObject => ({
  type: ['number', 'array'], items: { type: 'number', minimum, maximum }, minItems: 2, maxItems: 2, minimum, maximum,
  description: `${description} A number, or [low, high]: every move is proven for every value in the range.`,
});

const PUZZLE_IN: Record<string, JsonObject> = {
  platforms: { type: 'array', minItems: 2, maxItems: 24, items: { type: ['string', 'object'], properties: { actorName: { type: 'string' } }, additionalProperties: false }, description: 'The actors whose tops are walked on (labels), 2 to 24; each one\'s footprint and top come from its colliding bounds.' },
  start: PLATFORM,
  goal: PLATFORM,
  character: {
    type: 'object', additionalProperties: false,
    properties: {
      classPath: { type: 'string', description: 'A Character class (or Blueprint) whose movement and capsule are read: JumpZVelocity, MaxWalkSpeed, MaxAcceleration, gravity times GravityScale, capsule, MaxStepHeight, walkable floor angle. The fields below override it.' },
      jumpZVelocity: RANGE('Jump speed up, cm/s (default 420).', 1, 5000),
      gravity: RANGE('Gravity down, cm/s^2 (default 980).', 1, 20000),
      runSpeed: RANGE('Run speed, cm/s (default 600).', 1, 10000),
      acceleration: RANGE('Run acceleration, cm/s^2 (default 2048).', 1, 100000),
      radiusCm: { type: 'number', minimum: 1, maximum: 500 },
      halfHeightCm: { type: 'number', minimum: 1, maximum: 1000 },
      stepCm: { type: 'number', minimum: 0, maximum: 500, description: 'The highest ledge walked up without a jump (MaxStepHeight).' },
      walkableDeg: { type: 'number', minimum: 1, maximum: 89 },
      marginCm: { type: 'number', minimum: 0, maximum: 200, description: 'Kept clear beyond the capsule at every edge a jump clears or lands by (default 10).' },
    },
    description: 'The body that solves the puzzle (default the engine Character\'s).',
  },
  crates: { type: 'array', maxItems: 6, items: { type: 'object', properties: { platform: PLATFORM, name: { type: 'string' } }, required: ['platform'], additionalProperties: false }, description: 'Pushable crates, each where it starts.' },
  plates: { type: 'array', maxItems: 8, items: { type: 'object', properties: { platform: PLATFORM, name: { type: 'string' } }, required: ['platform'], additionalProperties: false }, description: 'Pressure plates, pressed while a crate stands on one.' },
  gates: { type: 'array', maxItems: 6, items: { type: 'object', properties: { between: { type: 'array', items: PLATFORM, minItems: 2, maxItems: 2 }, plates: { type: 'array', items: { type: 'string' } }, name: { type: 'string' } }, required: ['between', 'plates'], additionalProperties: false }, description: 'Gates shutting the passage between two platforms while any of their plates is up.' },
  bridges: { type: 'array', maxItems: 4, items: { type: 'object', properties: { between: { type: 'array', items: PLATFORM, minItems: 2, maxItems: 2 }, plate: { type: 'string' }, lengthCm: { type: 'number', minimum: 0 }, name: { type: 'string' } }, required: ['between', 'plate'], additionalProperties: false }, description: 'Hinged planks standing at the first platform\'s edge, dropped across the gap for good once their plate is pressed (lengthCm 0 or absent: long enough for the overlap).' },
  generate: { type: 'object', properties: { crates: { type: 'integer', minimum: 0, maximum: 6 }, plates: { type: 'integer', minimum: 0, maximum: 8 }, gates: { type: 'integer', minimum: 0, maximum: 6 }, bridges: { type: 'integer', minimum: 0, maximum: 4 }, seed: { type: 'integer' } }, additionalProperties: false, description: 'Place the elements instead of giving them: these counts (default 1 crate, 1 plate, 1 gate, 0 bridges) placed by clingo so the puzzle is solvable, its goal not reachable without them, every plate pressed, every gate passed, every bridge crossed and every crate moved; seed picks among such puzzles. Not with crates, plates, gates or bridges.' },
  horizon: { type: 'integer', minimum: 2, maximum: 60, description: 'The most actions a plan may take (default 20).' },
  crateCm: { type: 'number', minimum: 30, maximum: 300, description: 'A crate\'s side (default 80).' },
  toleranceCm: { type: 'number', minimum: 0, maximum: 50, description: 'How far a plank\'s length and hinge may be off and the bridge still proven (default 2).' },
  minOverlapCm: { type: 'number', minimum: 5, maximum: 500, description: 'How far a dropped plank must reach past the far edge (default 30).' },
  budgetSeconds: { type: 'number', minimum: 1, maximum: 120, description: 'The solver\'s time budget (default 20).' },
};

const PUZZLE_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['solvable', 'unsolvable', 'timeout', 'error'] },
  plan: NAMES('The shortest plan, one action per step (walk, jump, climb a crate and jump, cross a bridge, shove a crate).'),
  shortest: { type: 'boolean', description: 'The plan is proven shortest.' },
  replayed: { type: 'boolean', description: 'An independent replay of the plan against the same moves agreed with every step.' },
  replayFault: { type: 'string' },
  conflict: NAMES('On unsolvable: the elements that cannot all hold (goal, gate:<name>), a minimal set.'),
  reachableAtMost: NAMES('On unsolvable: the platforms the body can reach with every gate open.'),
  neverReached: NAMES('On unsolvable: the platforms it can never reach.'),
  platforms: ROWS('Per platform: name, topCm, crateSpots, crateClimbable.'),
  character: OBJ('The body proven for: its ranges and capsule.'),
  moves: ROWS('Every move proven for every body: from, to, kind (walk, jump, step), reach, gapCm, riseCm, launchSpeed and takeoffBackCm (the run speed and the takeoff points behind the edge that work for all).'),
  partialJumps: ROWS('Jumps that hold for some bodies of the range only (the planner does not use them).'),
  bridges: ROWS('Per bridge: name, fits, lengthCm, restPitchDeg and overlapCm (proven intervals), why.'),
  elements: ROWS('kind, name, where.'),
  generated: OBJ('With generate: placed, seed, rounds (placements tried until one\'s shortest plan needed every element), why and conflictingRules when nothing satisfies the rules.'),
  blockedJumps: ROWS('Jumps the body could make but for a platform in the way that the lowest arc does not clear (counted with a crate on it when it has room for one): from, to, kind, over.'),
  horizon: { type: 'integer' },
  solveSeconds: { type: 'number' },
};

const SUMMARY_MODEL = 'Each jump between platforms is proven, not sampled: over the ballistic arc in outward-rounded interval arithmetic, one run speed and one takeoff point make every body in the character\'s ranges clear the far edge rising and land its whole capsule on the far top, neither short nor past it, after a run-up that fits. A platform under the jump must lie below the lowest arc (with a crate\'s height on it when it has room for one), and a gate\'s wall the jump passes through shuts it while the gate is shut. A crate is a step (climbed, then jumped from at the edge). A dropped bridge plank is proven to rest on the far platform at a walkable pitch with its overlap, for every length and hinge place in toleranceCm, with no other platform under it and no gate wall in the plane it falls through. The proven moves are facts of an answer set program solved by clingo: the shortest plan (shoves between a platform\'s free spot and its plates or over an edge, plates pressed by crates, gates shut while a plate is up, bridges dropped for good), replayed independently before it is trusted; when there is none within the horizon, a minimal unsatisfiable core names the goal and gates in conflict.';

export const PHYSICS_PUZZLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_physics_puzzle`, action: 'compile_physics_puzzle', family: F,
    topics: ['physics puzzle', 'push block puzzle', 'crate puzzle', 'gate and switch', 'drawbridge', 'platforming puzzle', 'sokoban', 'generate puzzle', 'solvable level'],
    summary: `Make a traversal puzzle on a level's platforms, crates, pressure plates, gates and falling bridges, proven solvable for the character. ${SUMMARY_MODEL} With generate, clingo places the elements under named rules, and a placement is kept only when its own shortest plan, replayed, shoves every crate, presses every plate, passes every gate and crosses every bridge (others are cut off and the search goes on), so every generated puzzle is solvable and needs each element. Refuses (nothing written) a puzzle with no replayed plan: PUZZLE_UNSOLVABLE, PUZZLE_TIMEOUT, PROOF_FAULT (the plan failed its replay), PUZZLE_ERROR (the planner failed). Places the elements (actorName_<name>: simulating crates, plates, gates that sink while their plates are pressed, planks hinged by a physics constraint at the first platform's edge) with plain materials in puzzleFolder, and a director Actor Blueprint of plain engine nodes (blueprintPath) that runs them in game. With keepPlayTest, a Play test replays the plan: probe characters (a child of the character class falling at its heaviest gravity) are spawned, and at each jump one is set on the takeoff point and launched at the proven speed; the test checks that each probe lands on its platform's top with its whole capsule on it, that each gate stands open or shut as the plan leaves it, and that each dropped bridge rests within its proven pitch. Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT, PIE_ACTIVE, EDITOR_NOT_READY, SPAWN_FAILED, PROBE_FAILED, PUZZLE_LOOK_FAILED (the elements' materials), NOT_AN_ACTOR_BLUEPRINT and CREATE_FAILED (blueprintPath), SAVE_FAILED (the probe Blueprint).`,
    whenToUse: ['A puzzle of crates, pressure plates, gates and bridges should be built on platforms already in the level and be known solvable for the player character.', 'Generating varied puzzles that are each guaranteed solvable and need every element.'],
    whenNotToUse: ['Only the analysis, nothing written (audit_physics_puzzle).', 'Logic puzzles with no traversal (manage_blueprint graphs).', 'Navigation for AI (manage_navigation).'],
    inputProps: {
      ...PUZZLE_IN,
      blueprintPath: { type: 'string', description: 'The director Actor Blueprint (default /Game/Puzzle/BP_PuzzleDirector, made when absent).' },
      actorName: { type: 'string', description: 'The prefix of every placed element\'s label (default Puzzle); the director is <prefix>_Director. A rebuild removes what the last build with this prefix placed.' },
      puzzleFolder: { type: 'string', description: 'Content folder for the materials and the probe Blueprint (default /Game/Puzzle/<level name>).' },
      ...PLAY_TEST_IN,
    },
    required: ['platforms'],
    outputProps: {
      ...PUZZLE_OUT,
      blueprintPath: { type: 'string' },
      director: { type: 'string', description: 'The placed director\'s label.' },
      probeClass: { type: 'string', description: 'The probe character class the Play test spawns.' },
      replayStepSeconds: { type: 'number', description: 'Game seconds between the plan\'s steps in the replay.' },
      placed: NAMES('The labels of the placed crates, plates, gates and planks.'),
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_physics_puzzle', platforms: ['Ledge_A', 'Ledge_B', 'Ledge_C', 'Tower'], goal: 'Tower', generate: { crates: 1, plates: 2, gates: 1, bridges: 1, seed: 3 }, keepPlayTest: true },
    exampleOutput: { success: true, message: 'Puzzle compiled: 7 steps to Tower over 4 platforms, 1 crates, 2 plates, 1 gates and 1 bridges, driven by Puzzle_Director.', verdict: 'solvable' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_physics_puzzle`, action: 'audit_physics_puzzle', family: F,
    topics: ['is the puzzle solvable', 'can the player reach', 'jump distance check', 'puzzle conflict', 'unreachable platform', 'bridge fit'],
    summary: `Work out, changing nothing, whether a traversal puzzle on a level's platforms can be solved by the character, and how. ${SUMMARY_MODEL} With generate, the elements are placed by clingo first and reported. Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT, PIE_ACTIVE, EDITOR_NOT_READY.`,
    whenToUse: ['Checking which platforms the character can jump between and whether a puzzle has a solution, or why not, before building it.'],
    whenNotToUse: ['Building the puzzle in the level (compile_physics_puzzle).'],
    inputProps: PUZZLE_IN,
    required: ['platforms'],
    outputProps: PUZZLE_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_physics_puzzle', platforms: ['Start', 'Middle', 'End'], crates: [{ platform: 'Start' }], plates: [{ platform: 'Start', name: 'P1' }], gates: [{ between: ['Middle', 'End'], plates: ['P1'] }] },
    exampleOutput: { success: true, message: 'Puzzle on 3 platforms is solvable in 3 steps (nothing written).', verdict: 'solvable' },
  }),
];
