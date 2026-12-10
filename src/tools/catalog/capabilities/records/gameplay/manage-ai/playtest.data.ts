/**
 * Playtest records (2 actions), answered by the EngineWireGameplayAI domain pack
 * (plugins/EngineWire/Source/EngineWireGameplayAI/Private/Playtest/): run_bot_playtest, verify_nne_model.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const POINT = (description: string): JsonObject => ({ 'x-unreal-reflection-boundary': true, description });
const PROBLEM_ROWS = ROWS('Each finding: check, count, text, at.');

export const AI_PLAYTEST_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.run_bot_playtest', action: 'run_bot_playtest', family: 'ai',
    topics: ['bot playtest', 'automated playtest', 'go-explore', 'can a player reach', 'fall out of the world', 'exploration bot', 'level coverage'],
    summary: 'Playtest the running Play session with a Go-Explore bot. A Character of bot\'s class starts at from (else the first Player Start); the places it stands are binned into cells (cellCm), and an archive keeps the shortest way found to each and the bot\'s state there. Each round picks a cell (the less often picked and seen the likelier), returns there a fresh bot (as a checkpoint would: whatever the game did to the last one, such as killing it or turning its collision off, does not carry over) and plays random actions (walk one of eight ways or stand, with or without a jump, held 0.2-1 s, repeated half the time). The play world is stepped by hand at 30 steps a second, so the engine\'s own movement and collision decide every step, faster than real time, for seconds of game time or until every goal is reached. Each goal reached is replayed from the start by its actions alone (replayed). Problems: goal_unreached (with nearestCm), out_of_bounds (the last floor stood on before the bot left area or fell below KillZ). compareTraversal sets the floors stood on against verify_traversal\'s platforms from the same start: missed (reachable by the jump analysis, never stood on) and beyond (stood on with no way there by the analysis). Refused with NOT_PLAYING, NOT_A_CHARACTER, ACTOR_NOT_FOUND, NO_FLOOR, SPAWN_FAILED (the bot class would not spawn), INVALID_ARGUMENT.',
    whenToUse: ['Check that a level can be completed, or find where a player falls out of it, with the real movement code.', 'Cross-check verify_traversal\'s analysis against play.'],
    whenNotToUse: ['A quick analysis without Play is enough (verify_traversal).', 'A scripted replay of known inputs.'],
    inputProps: {
      bot: { type: 'string', description: 'The Character Blueprint or class the bot is (default a plain Character).' },
      from: POINT('Where the bot starts: an actor (its top, as for goals; a Player Start, the feet of the capsule it marks) or [x, y, z] of the feet (default the first Player Start).'),
      goals: { type: 'array', items: { 'x-unreal-reflection-boundary': true }, description: 'Places to reach: actors (their tops; where they are when nothing of them collides, as a Target Point) or [x, y, z].' },
      seconds: { type: 'number', minimum: 1, maximum: 36000, description: 'Game seconds to play (default 600).' },
      maxWallSeconds: { type: 'number', minimum: 1, maximum: 600, description: 'Real seconds the run may hold the editor (default 120): it stops there with stoppedByWallTime, whatever game time is left.' },
      cellCm: { type: 'number', minimum: 10, description: 'Cell size across (default 100; 50 cm high).' },
      actionsPerRound: { type: 'integer', minimum: 1, maximum: 200, description: 'Actions per round (default 10).' },
      goalRadiusCm: { type: 'number', minimum: 1, description: 'How near a goal counts (default 100).' },
      stopAtGoals: { type: 'boolean', description: 'Stop once every goal is reached (default true).' },
      seed: { type: 'integer', description: 'The random seed (default 1).' },
      area: OBJ('Leaving {min, max} (each [x, y, z]) is out of bounds (default only falling below KillZ is).'),
      compareTraversal: { type: 'boolean', description: 'Set the floors stood on against verify_traversal (default false).' },
    },
    required: [],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every goal reached, nothing out of bounds.' },
      problems: PROBLEM_ROWS,
      goals: ROWS('Each goal: x, y, z, reached, atSeconds, replayed, actions [{yaw (-1: stand), jump, seconds}] or nearestCm.'),
      cells: NUM('Cells stood in.'), rounds: NUM('Rounds played.'), simulatedSeconds: NUM('Game seconds played.'),
      botLost: { type: 'boolean', description: 'The bot could not be placed again.' },
      stoppedByWallTime: { type: 'boolean', description: 'maxWallSeconds ran out before seconds did.' },
      traversal: OBJ('With compareTraversal: platforms, reachable, stoodOn, missed, beyond.'),
      ms: NUM('Milliseconds the call took.'),
    },
    outputRequired: [],
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high', editorStates: ['pie'],
    exampleInput: { action: 'run_bot_playtest', goals: ['Exit_Door'], seconds: 300 },
    exampleOutput: { success: true, message: '412 cells in 87 simulated seconds (61 rounds); 1 of 1 goals reached; 0 places out of bounds.', verdict: 'ok' },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.verify_nne_model', action: 'verify_nne_model', family: 'ai',
    topics: ['nne', 'neural network engine', 'onnx model', 'ml inference', 'onnx runtime', 'model runs on cpu gpu'],
    summary: 'Judge an NNE model asset (an imported .onnx file) on the registered Neural Network Engine runtimes, changing nothing. Each CPU and GPU runtime that takes the model makes an instance, sets each variable input dimension to batch, and runs it runs times on the same inputs (input repeated to fill, else a fixed ramp); RDG and NPU runtimes report whether they take it. Each runtime row gives its inputs and outputs (shapes, first values, min, max) and msPerRun. Problems: no_runtime, run_failed, non_finite (NaN or infinity out), runtimes_disagree (outputs further than tolerance from the first runtime\'s, relative), not_cooked (a runtime that runs it is not among the model\'s target runtimes, so a packaged game has no data for it). Refused with NOT_AN_NNE_MODEL.',
    whenToUse: ['Before shipping a neural network in a game: does it run, on which runtimes, how fast, and do they agree.'],
    whenNotToUse: ['Importing a model (import an .onnx file as an asset).'],
    inputProps: {
      modelPath: { type: 'string', description: 'The NNE model data asset.' },
      runtimes: { type: 'array', items: { type: 'string' }, description: 'Runtimes to try (default every registered one).' },
      batch: { type: 'integer', minimum: 1, maximum: 4096, description: 'The size given to variable dimensions (default 1).' },
      runs: { type: 'integer', minimum: 1, maximum: 1000, description: 'Runs to time (default 10).' },
      input: { type: 'array', items: { type: 'number' }, description: 'Float input values, repeated to fill each float input.' },
      tolerance: { type: 'number', minimum: 0, description: 'Largest relative difference between runtimes (default 0.001).' },
    },
    required: ['modelPath'],
    outputProps: {
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: it runs, finite, the runtimes agree.' },
      problems: PROBLEM_ROWS,
      runtimes: ROWS('Each runtime: runtime, kind (cpu, gpu, rdg, npu), takesModel, ran, msPerRun, inputs, outputs, comparedWith, largestDifference, error.'),
      targetRuntimes: { type: 'array', items: { type: 'string' }, description: 'The runtimes the model is cooked for (empty: all).' },
    },
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_nne_model', modelPath: '/Game/ML/NN_Policy' },
    exampleOutput: { success: true, message: 'NN_Policy: 1 of 3 runtimes ran it; no problems.', verdict: 'ok' },
  }),
];
