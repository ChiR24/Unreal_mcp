/**
 * Vertical slice records (2 actions, slice family): compile_vertical_slice makes a level of keys, locked doors,
 * treasures and goals into a game run by a director Actor Blueprint, places it with its actors set, and proves it with
 * audit_vertical_slice: the level by verify_lock_and_key, the director's compiled logic against its model.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { BP_PLUGINS, buildRecord } from '../helpers.js';
import { P } from '../properties.js';

const FAMILY = 'slice';
const DOMAIN = 'blueprint';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const LEVEL_INPUT = {
  startActor: { type: 'string', description: 'Where the player starts, for the level check (default the level\'s first PlayerStart).' },
  pawnClass: { type: 'string', description: 'The Character class whose movement the level check uses (default the level game mode\'s pawn).' },
  maxStates: { type: 'number', minimum: 1000, maximum: 4000000, description: 'Most states the level check searches (default 1000000).' },
  budgetMs: { type: 'number', minimum: 500, maximum: 20000, description: 'Milliseconds the level check tries jumps for (default 8000).' },
  maxCells: { type: 'number', minimum: 100, maximum: 100000, description: 'Most grid cells the level check samples (default 20000).' },
} as const;
const AUDIT_OUTPUT = {
  verdict: { type: 'string', description: 'pass; fail; or inconclusive when no director is placed or the level check could not decide (or could not run).' },
  failed: { type: 'integer', description: 'Checks broken.' },
  director: { type: 'string', description: 'The placed director judged.' },
  keys: { type: 'integer', description: 'Keys.' },
  doors: { type: 'integer', description: 'Locked doors.' },
  goals: { type: 'integer', description: 'Goals.' },
  treasures: { type: 'integer', description: 'Treasures.' },
  runs: { type: 'integer', description: 'Orders of play driven through the compiled director.' },
  touches: { type: 'integer', description: 'DirectorStep calls held to the model.' },
  rules: { ...BOUNDARY, description: 'slots, wiring, level, reach, wins, conformance and restored, each {checked, failed}.' },
  level: { ...BOUNDARY, description: 'The level check: verdict (playable, goal_unreachable, soft_lock, inconclusive, or not_run with errorCode), message, states, rooms, play (the witness in words) and softLock when one is found.' },
  violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
} as const;

export const SLICE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    id: 'blueprint.audit_vertical_slice',
    action: 'audit_vertical_slice',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['check a vertical slice', 'is my level beatable', 'door does not open with the key', 'level cannot be finished', 'game director check'],
    summary: 'Prove a vertical slice\'s director as it stands; the level is left as it was. Its keys, doors, goals and treasures come from the class compile_vertical_slice wrote. Rules: slots (the placed director holds each actor), wiring (DirectorStep and its SliceTick timer are compiled), level (verify_lock_and_key on the same actors, treasures as goals: every one reached in every order of play, with the player\'s own movement over the level\'s collision), reach (along that play each key is taken and each door opened from where the player actually stands), wins (the play ends in the win), conformance (the compiled DirectorStep, called on the placed director, holds the model\'s state after every touch: along the play, with each door tried before its key, and in 12 seeded random orders) and restored (every actor shown and colliding as before, the director\'s state put back). Refused: NOT_A_SLICE, ACTOR_NOT_FOUND, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['A vertical slice or lock-and-key game level should be checked: can it be won, do doors open for their keys, is anything out of reach.'],
    whenNotToUse: ['Making one: compile_vertical_slice.', 'Only the level\'s geometry: manage_ai verify_lock_and_key.'],
    inputProps: { blueprintPath: P.blueprintPath, actorName: { type: 'string', description: 'The placed director (default the first of its class).' }, ...LEVEL_INPUT },
    required: ['blueprintPath'],
    outputProps: AUDIT_OUTPUT,
    effect: 'read',
    behavior: { longRunning: true },
    latency: 'long-running',
    resources: 'medium',
    plugins: BP_PLUGINS,
    exampleInput: { action: 'audit_vertical_slice', blueprintPath: '/Game/Slices/BP_Director' },
  }),
  buildRecord({
    id: 'blueprint.compile_vertical_slice',
    action: 'compile_vertical_slice',
    family: FAMILY,
    domain: DOMAIN,
    topics: ['vertical slice', 'make the level playable', 'game loop from a level', 'keys open doors', 'win condition', 'game director', 'level objectives', 'time limit level', 'collect treasures to win'],
    summary: 'Make a level of keys, locked doors, treasures and goals into a game that runs, and prove it. The actors are verify_lock_and_key\'s (locks, keys and goals given, or tagged mcp.lock:<key>[:consumes], mcp.key:<key>, mcp.goal, as generate_dungeon builds them) plus treasures (given, or tagged mcp.treasure). A director Actor Blueprint is written with plain nodes and placed with each actor set: ten times a second it takes the player pawn\'s location and, in this order, takes a key or treasure the pawn touches (hidden, collision off, a line on screen), opens a door the pawn touches holding its key type (hidden, collision off; a consuming door spends the key), marks a goal reached, and wins when every goal (and with requireTreasures every treasure) is reached: "Level complete!", the OnSliceWon dispatcher, and nextLevel after 3 s when set. With timeLimit, running out loses: "Out of time", OnSliceLost, and the level restarts after 3 s. Touching is the pawn\'s location within reach of the actor\'s bounds. The proof is audit_vertical_slice on the placed director. Refused: ACTOR_NOT_FOUND, INVALID_ARGUMENT (no goal, more than 64 actors), NOT_AN_ACTOR_BLUEPRINT, BLUEPRINT_NOT_FOUND.',
    whenToUse: ['A blockout, generated dungeon or lock-and-key level should become playable: pickups, doors that open for their keys, a win and a time limit.'],
    whenNotToUse: ['Checking one: audit_vertical_slice.', 'Making the level itself: manage_level_structure generate_dungeon.', 'A single behaviour on one actor: add_pickup, add_goal, add_countdown.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      locks: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['actor', 'key'], properties: { actor: { type: 'string', description: 'The door actor.' }, key: { type: 'string', description: 'The key type that opens it, such as red.' }, consumesKey: { type: 'boolean', description: 'Opening spends one key of that type (default false: a keycard, only held).' } } }, description: 'Locked doors, besides actors tagged mcp.lock:<key>.' },
      keys: { type: 'array', items: { type: 'object', additionalProperties: false, required: ['actor', 'key'], properties: { actor: { type: 'string', description: 'The key pickup actor.' }, key: { type: 'string', description: 'Its key type.' } } }, description: 'Keys, besides actors tagged mcp.key:<key>.' },
      goals: { type: 'array', items: { type: 'string' }, description: 'Actors the player must reach to win, besides actors tagged mcp.goal (at least one in all).' },
      treasures: { type: 'array', items: { type: 'string' }, description: 'Treasure pickups that add to Score, besides actors tagged mcp.treasure.' },
      requireTreasures: { type: 'boolean', description: 'The win also needs every treasure (default false).' },
      reach: { type: 'number', minimum: 10, maximum: 1000, description: 'Centimetres round an actor\'s bounds within which the pawn touches it (default 100).' },
      timeLimit: { type: 'number', minimum: 0, maximum: 86400, description: 'Seconds of play before the slice is lost (default 0: none).' },
      nextLevel: { type: 'string', description: 'The level opened 3 s after the win (a map name or path; default none).' },
      actorName: { type: 'string', description: 'The placed director, spawned if missing (default the Blueprint\'s name).' },
      location: { type: 'object', additionalProperties: false, properties: { x: { type: 'number' }, y: { type: 'number' }, z: { type: 'number' } }, description: 'Where a new director is placed (default at the first goal).' },
      ...LEVEL_INPUT,
    },
    required: ['blueprintPath'],
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_vertical_slice on the placed director.' },
      director: { type: 'string', description: 'The placed director.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      functions: { type: 'array', items: { type: 'string' }, description: 'Functions it added.' },
      undo: { ...BOUNDARY, description: 'What editor undo takes back of the placement: {undoable, transactionScope}.' },
    },
    effect: 'write',
    behavior: { idempotency: 'idempotent', longRunning: true },
    latency: 'long-running',
    resources: 'medium',
    plugins: BP_PLUGINS,
    exampleInput: { action: 'compile_vertical_slice', blueprintPath: '/Game/Slices/BP_Director', timeLimit: 300, treasures: ['Gem1'] },
  }),
];
