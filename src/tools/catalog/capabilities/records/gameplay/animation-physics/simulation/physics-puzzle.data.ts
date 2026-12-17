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
      classPath: { type: 'string', description: 'A Character class (or Blueprint) whose movement and capsule are read: JumpZVelocity, MaxWalkSpeed, MaxAcceleration, gravity times GravityScale, capsule, MaxStepHeight, walkable floor angle, and in the air AirControl (and its boost threshold), BrakingDecelerationFalling, the falling friction (FallingLateralFriction, or BrakingFriction when kept separate, times BrakingFrictionFactor) and the longest step it is moved in (MaxSimulationTimeStep and iterations, the world\'s longest frame). A jump is a tap: JumpMaxHoldTime adds nothing to it. The fields below override it.' },
      jumpZVelocity: RANGE('Jump speed up, cm/s (default 420).', 1, 5000),
      gravity: RANGE('Gravity down, cm/s^2 (default 980).', 1, 20000),
      runSpeed: RANGE('Run speed, cm/s (default 600).', 1, 10000),
      acceleration: RANGE('Run acceleration, cm/s^2 (default 2048).', 1, 100000),
      radiusCm: { type: 'number', minimum: 1, maximum: 500 },
      halfHeightCm: { type: 'number', minimum: 1, maximum: 1000 },
      stepCm: { type: 'number', minimum: 0, maximum: 500, description: 'The highest ledge walked up without a jump (MaxStepHeight).' },
      walkableDeg: { type: 'number', minimum: 1, maximum: 89 },
      marginCm: { type: 'number', minimum: 0, maximum: 200, description: 'Kept clear beyond the capsule at every edge a jump clears or lands by (default 10).' },
      airControl: { type: 'number', minimum: 0, maximum: 10, description: 'AirControl: the share of the run acceleration a held input pushes with in the air (default 0.05). The engine clamps the push to the run acceleration, so above 1 counts as 1; at 0 a held input pushes nothing and the body brakes as with none.' },
      brakingDecelerationFalling: { type: 'number', minimum: 0, maximum: 100000, description: 'BrakingDecelerationFalling: how hard the body slows in the air with no push, cm/s^2 (default 0). A body that brakes is proven only with its input held forward when it falls short let go.' },
      fallingLateralFriction: { type: 'number', minimum: 0, maximum: 100, description: 'The friction braking in the air uses: FallingLateralFriction, or BrakingFriction when kept separate, times BrakingFrictionFactor (default 0).' },
    },
    description: 'The body that solves the puzzle (default the engine Character\'s).',
  },
  crates: { type: 'array', maxItems: 6, items: { type: 'object', properties: { platform: PLATFORM, name: { type: 'string' } }, required: ['platform'], additionalProperties: false }, description: 'Pushable crates, each where it starts.' },
  plates: { type: 'array', maxItems: 8, items: { type: 'object', properties: { platform: PLATFORM, name: { type: 'string' } }, required: ['platform'], additionalProperties: false }, description: 'Pressure plates, pressed while a crate stands on one.' },
  gates: { type: 'array', maxItems: 6, items: { type: 'object', properties: { between: { type: 'array', items: PLATFORM, minItems: 2, maxItems: 2 }, plates: { type: 'array', items: { type: 'string' } }, name: { type: 'string' } }, required: ['between', 'plates'], additionalProperties: false }, description: 'Gates shutting the passage between two platforms while any of their plates is up. The two must face each other, across a shared edge or a gap, and no other platform may come within a capsule with its margin of the wall (INVALID_ARGUMENT, naming that platform): the wall spans both platforms\' whole extent across their gap and a capsule beyond each end, so it would block that platform\'s moves too.' },
  bridges: { type: 'array', maxItems: 4, items: { type: 'object', properties: { between: { type: 'array', items: PLATFORM, minItems: 2, maxItems: 2 }, plate: { type: 'string' }, lengthCm: { type: 'number', minimum: 0 }, name: { type: 'string' } }, required: ['between', 'plate'], additionalProperties: false }, description: 'Hinged planks standing at the first platform\'s edge, dropped across the gap for good once their plate is pressed (lengthCm 0 or absent: long enough for the overlap).' },
  generate: { type: 'object', properties: { crates: { type: 'integer', minimum: 0, maximum: 6 }, plates: { type: 'integer', minimum: 0, maximum: 8 }, gates: { type: 'integer', minimum: 0, maximum: 6 }, bridges: { type: 'integer', minimum: 0, maximum: 4 }, seed: { type: 'integer', minimum: 0, maximum: 2147483647, description: 'Picks among the placements (default 1).' } }, additionalProperties: false, description: 'Place the elements instead of giving them: these counts (default 1 crate, 1 plate, 1 gate, 0 bridges), placed by clingo under named rules (solvable, the goal out of reach without them, every plate pressed, every gate passed, every bridge crossed, every crate moved; a gate only between platforms facing each other whose wall comes near no other platform) and kept only when the proven-shortest plan found for the placement, replayed, uses every element; seed picks among such puzzles. When none is kept the verdict says why: unplaceable (no placement satisfies the rules), exhausted (every placement tried was dropped), timeout or error. Not with crates, plates, gates or bridges.' },
  horizon: { type: 'integer', minimum: 2, maximum: 60, description: 'The most actions a plan may take (default 20).' },
  crateCm: { type: 'number', minimum: 30, maximum: 300, description: 'A crate\'s side (default 80).' },
  toleranceCm: { type: 'number', minimum: 0, maximum: 50, description: 'How far a plank\'s length and hinge may be off and the bridge still proven (default 2).' },
  takeoffToleranceCm: { type: 'number', minimum: 1, maximum: 1000, description: 'How far a jump\'s takeoff point may be off and the jump still proven: its band of takeoff points must be at least twice this wide, and the replay takes off this far inside the band (default 5).' },
  minOverlapCm: { type: 'number', minimum: 5, maximum: 500, description: 'How far a dropped plank must reach past the far edge (default 30).' },
  budgetSeconds: { type: 'number', minimum: 1, maximum: 120, description: 'The whole search\'s time, shared by every clingo call of it: each generation round, the plan, and the shrinking of a conflict (default 20). The search runs off the game thread, so the editor keeps answering meanwhile.' },
};

const PUZZLE_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['solvable', 'unsolvable', 'timeout', 'error', 'unplaceable', 'exhausted'], description: 'solvable, unsolvable (no plan within the horizon), timeout (the deadline passed first), error (the planner failed); with generate and no placement kept, unplaceable (none satisfies the rules) or exhausted (every one tried was dropped).' },
  plan: NAMES('The shortest plan, one action per step (walk, jump, climb a crate and jump, cross a bridge, shove a crate).'),
  shortest: { type: 'boolean', description: 'The plan is proven shortest (false when the deadline cut the proof short).' },
  replayed: { type: 'boolean', description: 'An independent replay of the plan against the same moves agreed with every step.' },
  replayFault: { type: 'string' },
  conflict: NAMES('On unsolvable, when a plan was searched: the elements that cannot all hold (goal, gate:<name>).'),
  minimal: { type: 'boolean', description: 'With conflict: it was shrunk to a minimal set (false when the deadline cut the shrinking short).' },
  reachableAtMost: NAMES('With conflict: the platforms the body can reach with every gate open.'),
  neverReached: NAMES('With conflict: the platforms it can never reach.'),
  platforms: ROWS('Per platform: name, topCm, crateSpots, crateClimbable and, when not, crateClimbWhy.'),
  character: OBJ('The body proven for: jumpZVelocity, gravity, runSpeed and acceleration ([low, high]), radiusCm, halfHeightCm, stepCm, marginCm, airControl, brakingDecelerationFalling, fallingLateralFriction, airControlBoostBelow, stepSeconds (the longest step it is moved in the air), terminalVelocity, classPath.'),
  moves: ROWS('Every move proven for every body: from, to, kind (walk, jump, step), reach, gapCm, riseCm; for a jump or step: input (any: proven with no input as well as with it held forward; forward: only held), launchSpeed (the speed whose band of takeoff points is widest), takeoffBackCm (that band, behind the edge), takeoffAtCm (where the replay takes off), landingCm (past the far edge), runUpCm, flightSeconds.'),
  partialJumps: ROWS('Jumps that hold for some bodies of the range only, with why (the planner does not use them).'),
  bridges: ROWS('Per bridge: name, fits, lengthCm, restPitchDeg and overlapCm (proven intervals), why.'),
  elements: ROWS('kind, name, where.'),
  generated: OBJ('With generate: placed, seed, rounds (placements tried), rejected (each dropped placement and why); when none was kept: why, conflictingRules and minimal (unplaceable: the named rules that cannot all hold) and reachableWithoutElements (the platforms the body reaches with none).'),
  blockedJumps: ROWS('Jumps the body could make but for a platform in the way that the lowest arc does not clear (counted with a crate on it when it has room for one): from, to, kind, over.'),
  horizon: { type: 'integer' },
  budgetSeconds: { type: 'number' },
  solveSeconds: { type: 'number', description: 'clingo\'s own time, grounding and solving.' },
  wallSeconds: { type: 'number', description: 'The whole search, wall clock: at most budgetSeconds and the last grounding, which is not interrupted.' },
  error: { type: 'string', description: 'The planner\'s failure (verdict error) or why the deadline cut it short.' },
};

const SUMMARY_MODEL = 'Each jump between platforms is proven, not sampled: over the arc CharacterMovement flies (gravity, the air control\'s push with the input held forward, falling braking and friction with none, at its longest step) in outward-rounded interval arithmetic, the run speed with the widest band of takeoff points (at least twice takeoffToleranceCm) makes every body in the character\'s ranges taking off anywhere in that band clear the far edge rising and land its whole capsule with its margin on the far top (across a corner, clear of both its near edges), neither short nor past it, after a run-up that fits; a jump proven with no input is replayed with none, one proven only with the input held forward is replayed holding it. A platform under the jump must lie below the lowest arc (with a crate\'s height on it when it has room for one), as must a crate on the far top between its near edge and where the body comes down, and a gate\'s wall the jump passes through shuts it while the gate is shut. A gate\'s wall fills the gap between its two platforms and spans both platforms\' whole extent across it and a capsule with its margin beyond each end, so no hop gets around it; it stands from below the lowest platform top to above the highest any body jumps from the highest top with a crate on it, and sinks below every top while its plates are pressed. A crate is a step (climbed, then jumped from at the edge) only for a body that lands its whole capsule with its margins on the crate\'s top, at least 2 x (radiusCm + marginCm) wide, after clearing its edge rising: the engine Character\'s defaults climb no crate (one wide enough for its capsule, 88 cm, is too tall for its 420 cm/s jump), so for it a crate is only shoved; platforms[].crateClimbable and crateClimbWhy say which. A dropped bridge plank is proven to rest on the far platform at a walkable pitch with its overlap, for every length and hinge place in toleranceCm, with no other platform under it and no gate wall in the plane it falls through. The proven moves are facts of an answer set program solved by clingo off the game thread, every call of it under one deadline of budgetSeconds: the shortest plan (shoves between a platform\'s free spot and its plates or over an edge, plates pressed by crates, gates shut while a plate is up, bridges dropped for good), replayed independently before it is trusted; when there is none within the horizon, an unsatisfiable core, shrunk to a minimal one while time is left, names the goal and gates in conflict.';

export const PHYSICS_PUZZLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_physics_puzzle`, action: 'compile_physics_puzzle', family: F,
    topics: ['physics puzzle', 'push block puzzle', 'crate puzzle', 'gate and switch', 'drawbridge', 'platforming puzzle', 'sokoban', 'generate puzzle', 'solvable level'],
    summary: `Make a traversal puzzle on a level's platforms, crates, pressure plates, gates and falling bridges, proven solvable for the character. ${SUMMARY_MODEL} With generate, clingo places the elements under named rules, and a placement is kept only when the proven-shortest plan found for it, replayed, shoves every crate, presses every plate, passes every gate and crosses every bridge (others are cut off and the search goes on), so every generated puzzle is solvable and that plan uses each element. Before anything is written the level is read again (LEVEL_CHANGED when its platforms or the character changed during the search) and every check is made: a puzzle with no replayed plan is refused as PUZZLE_UNSOLVABLE, PUZZLE_TIMEOUT, PROOF_FAULT (the plan failed its replay) or PUZZLE_ERROR (the planner failed), one whose generation kept no placement as PUZZLE_UNPLACEABLE, PUZZLE_EXHAUSTED, PUZZLE_TIMEOUT or PUZZLE_ERROR, a bridge not proven to fit as BRIDGE_UNPROVEN. The director is planned: a placed <actorName>_Director that this compiler placed is reused when it runs the director Blueprint, and replaced in the undo step when it runs another (blueprintPath changed, or a level saved as a copy); any other actor answering to that name, or one the caller may not see, is ACTOR_NAME_TAKEN; a director Blueprint whose class already serves an actor this puzzle did not place, in a loaded level (hidden ones too) or a saved one, is BLUEPRINT_IN_USE. The editor's current level, where the elements go, and every level holding this puzzle's earlier actors must lie inside the caller's paths (PATH_NOT_PERMITTED). Two of the puzzle's labels alike are INVALID_ARGUMENT, and a label another actor answers to is ACTOR_NAME_TAKEN. Every asset path is checked (ENGINE_CONTENT, PATH_NOT_PERMITTED, INVALID_PATH, ASSET_ALREADY_EXISTS, ASSET_TYPE_MISMATCH, NOT_AN_ACTOR_BLUEPRINT), and the director's probe is claimed as the director is: one placed in a level, or used by an asset other than its own director's Blueprint, is BLUEPRINT_IN_USE. Then the assets are made and saved: plain materials in puzzleFolder, the director's probe character <director Blueprint>_Probe beside its Blueprint (one per director; a child of the character class falling at its heaviest gravity with its air control and braking, written only when it differs), and the director Actor Blueprint of plain engine nodes (blueprintPath). Last, in one undo step, the puzzle's own earlier elements (by its tag, whatever their labels) are removed, its elements (actorName_<name>: simulating crates, plates, gates whose wall closes the passage between their platforms, planks hinged by a physics constraint at the first platform's edge) placed, and its director reused or placed. An undo cannot take the saved Blueprint back, so the director keeps the id of the build its class was compiled for (PuzzleBuild) and the level's (PuzzleLevelBuild, set in the undo step): when they differ (a recompile undone, or the level not saved after it) it prints so when Play begins and moves nothing until compiled again. A refusal after the probe or the director's recipe was rewritten puts them back as they were and says so; every refusal says which assets were already saved and that the level was left as it was. With keepPlayTest, a Play test replays the plan: each jump's probe is set on its takeoff point and launched at the proven speed, the input held forward when the jump needs it; the test checks that each probe lands on its platform's top with its whole capsule on it, that each gate stands open or shut as the plan leaves it, and that each dropped bridge rests within its proven pitch. A replay longer than the 60 s a Play test holds (or than playTestHoldSeconds) is not kept: playTest says why. Refused also: ACTOR_NOT_FOUND, INVALID_ARGUMENT, PIE_ACTIVE, EDITOR_NOT_READY, PACKAGE_ERROR, CREATE_FAILED, PUZZLE_LOOK_FAILED (the elements' materials), PROBE_FAILED, SAVE_FAILED (the probe or director Blueprint, or an element's material, written but not saved), the director recipe's own codes (the director Blueprint not written), SPAWN_FAILED (the level's undo step taken back).`,
    whenToUse: ['A puzzle of crates, pressure plates, gates and bridges should be built on platforms already in the level and be known solvable for the player character.', 'Generating varied puzzles that are each guaranteed solvable and need every element.'],
    whenNotToUse: ['Only the analysis, nothing written (audit_physics_puzzle).', 'Logic puzzles with no traversal (manage_blueprint graphs).', 'Navigation for AI (manage_navigation).'],
    inputProps: {
      ...PUZZLE_IN,
      blueprintPath: { type: 'string', description: 'The director Actor Blueprint, made when absent. By default the one the placed <actorName>_Director runs when it serves that director alone, else /Game/Puzzle/<level name>/BP_<actorName>_Director (numbered _2, _3 and on while an earlier one serves another actor). One whose class serves an actor this puzzle did not place is refused (BLUEPRINT_IN_USE); a placed director running another Blueprint is replaced. The director\'s probe character is kept beside it, <blueprintPath>_Probe.' },
      actorName: { type: 'string', maxLength: 200, description: 'The puzzle\'s name, 1 to 200 characters, and the prefix of every placed element\'s label (default Puzzle); the director is <actorName>_Director. A rebuild removes exactly what the last build of this puzzle placed (its tag), never another puzzle\'s.' },
      puzzleFolder: { type: 'string', description: 'Content folder for the elements\' materials, shared by the puzzles kept there (default /Game/Puzzle/<level name>).' },
      ...PLAY_TEST_IN,
    },
    required: ['platforms'],
    outputProps: {
      ...PUZZLE_OUT,
      blueprintPath: { type: 'string' },
      director: { type: 'string', description: 'The placed director\'s label.' },
      probeClass: { type: 'string', description: 'The probe character class the Play test spawns: the director Blueprint\'s <path>_Probe, one per director.' },
      replaySeconds: { type: 'number', description: 'Game seconds the replay of the plan takes in Play.' },
      placed: NAMES('The labels of the placed crates, plates, gates and planks.'),
      removed: NAMES('The labels of this puzzle\'s earlier actors the rebuild removed: its earlier elements, and its director when one running another Blueprint was replaced (a reused director stays).'),
      saved: NAMES('The assets saved: the materials made, the probe when it was made or changed, and the director Blueprint (on a refusal, those saved before it stopped).'),
      authoring: OBJ('When the director Blueprint was not written: its recipe\'s report.'),
      undo: OBJ('What editor undo takes back: {undoable, transactionScope}; the level\'s change is one step (the saved assets are not in it).'),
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
    summary: `Work out, changing nothing, whether a traversal puzzle on a level's platforms can be solved by the character, and how. ${SUMMARY_MODEL} With generate, the elements are placed by clingo first and reported, or the verdict says why none was kept. Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT, PIE_ACTIVE, EDITOR_NOT_READY.`,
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
