/**
 * Squad tactics records (2 actions): compile_squad_tactics writes a squad's cover behaviour as the engine's own
 * tactical stack beside a Pawn Blueprint (a Behavior Tree asking an EQS cover query, its Blackboard and two EQS context
 * Blueprints) and proves it with audit_squad_tactics, which runs the compiled query in the engine soldier by soldier
 * and holds it to its model, and compares the squad's own choices with its best assignment.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const T = 'manage_ai';
const F = 'ai';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const POINT = { 'x-unreal-reflection-boundary': true } as const;
const SCENARIO = {
  squad: { type: 'array', items: POINT, description: 'Where each soldier stands for the proof, 1 to 12 feet points ([x, y, z] or {x, y, z}).' },
  threat: { ...POINT, description: 'What the squad hides from: an actor\'s name or label, or where a threat stands ([x, y, z] or {x, y, z}).' },
  threatYaw: { type: 'number', minimum: -360, maximum: 360, description: 'Facing of a threat given as a point, degrees (default 0).' },
  maxGap: { type: 'number', minimum: 1, maximum: 100, description: 'Most the squad\'s own total path to cover may exceed its best assignment\'s, as a ratio (default 1.5).' },
} as const;
const RULES = 'wiring (the query, tree, Blackboard, contexts and the soldier\'s BeginPlay are the compiled ones and name each other), navigation (a nav mesh under every soldier), grid (the generated points sit on the grid around the soldier), conformance (each soldier in turn, its squadmates\' claims on their Blackboards, runs the compiled query in the engine: every passing point and its score, and the single point a run picks, as the model of the engine\'s scoring gives them), cover (each pick hidden from the threat\'s eye at crouch height), spacing, reach (a full nav path to each pick), capacity (the best assignment, searched exactly, covers every soldier, and the squad\'s own choices cover as many), gap (the squad\'s total path within maxGap of the best) and restored';

export const AI_SQUAD_TACTICS_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_squad_tactics`, action: 'compile_squad_tactics', family: F,
    topics: ['squad ai', 'take cover', 'cover system', 'tactical ai', 'eqs cover query', 'flanking', 'enemy squad', 'cover from the player', 'squad spacing', 'ai hides behind walls'],
    summary: 'Write a squad that takes cover from a threat onto a Pawn or Character Blueprint, as the engine\'s own tactical stack beside it: BB_<name> (TacticsCover, TacticsThreat), EQ_<name>_Cover, BT_<name> and two EQS context Blueprints. The soldier is possessed by an AI controller when placed or spawned, and its BeginPlay runs the tree and puts its TacticsThreat (an instance-editable actor) on the Blackboard. The tree waits a moment (holdJitter, so the squad does not choose at once), asks the cover query into TacticsCover, moves there and holds (holdSeconds), then chooses again. The query rates points on a grid around the soldier (gridSize, gridSpacing) projected on the nav mesh: filters keep points within maxMove, between minThreatDistance and maxThreatDistance from the threat, at least spacing from every other soldier\'s claimed TacticsCover, and hidden from the threat\'s eye (threatEyeHeight) at crouchHeight; scores prefer a short move (moveWeight), a flank off the threat\'s facing (flankWeight) and a spot that sees the threat when standing at peekHeight (peekWeight). The threat context answers the Blackboard\'s TacticsThreat, else the first player\'s pawn; the claims context every other soldier\'s TacticsCover. Run again to retune. With squad and threat the reply carries audit_squad_tactics\'s proof. With keepPlayTest each placed soldier is also kept as a Play test of the level: in the running game it stays within maxThreatDistance (or the distance it was placed at, when farther) of its threat, its TacticsThreat or else the player at the level\'s one Player Start, since every cover it walks to lies inside that range. Refused: NOT_A_PAWN_BLUEPRINT, BLUEPRINT_NOT_FOUND, INVALID_ARGUMENT, ASSET_ALREADY_EXISTS.',
    whenToUse: ['Enemies or allies should move to cover from the player or another threat, keep apart, prefer flanks and spots they can shoot from, and re-evaluate as the fight moves.'],
    whenNotToUse: ['Checking one: audit_squad_tactics.', 'A single hand-made EQS query: create_eqs_query.', 'Whether a place is reachable at all: prove_reachable.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      gridSize: { type: 'number', minimum: 100, maximum: 5000, description: 'Half width of the grid of candidate points around the soldier, cm (default 1200).' },
      gridSpacing: { type: 'number', minimum: 25, maximum: 2000, description: 'Between grid points, cm (default 150; at most 61 points a side).' },
      maxMove: { type: 'number', minimum: 50, maximum: 20000, description: 'Farthest straight-line move to cover, cm (default 1500).' },
      minThreatDistance: { type: 'number', minimum: 0, maximum: 50000, description: 'Cover no closer to the threat, cm (default 400).' },
      maxThreatDistance: { type: 'number', minimum: 50, maximum: 100000, description: 'Cover no farther from the threat (the fighting range), cm (default 3000).' },
      spacing: { type: 'number', minimum: 0, maximum: 5000, description: 'Least distance from a squadmate\'s claimed cover, cm (default 250).' },
      crouchHeight: { type: 'number', minimum: 0, maximum: 500, description: 'Eye height above the point that must be hidden, cm (default 60).' },
      peekHeight: { type: 'number', minimum: 0, maximum: 500, description: 'Eye height standing up to fire, above crouchHeight, cm (default 150).' },
      threatEyeHeight: { type: 'number', minimum: -200, maximum: 500, description: 'The threat\'s eye above its location, cm (default 60).' },
      moveWeight: { type: 'number', minimum: 0, maximum: 10, description: 'Weight of a short move (default 1).' },
      peekWeight: { type: 'number', minimum: 0, maximum: 10, description: 'Weight of seeing the threat when standing (default 0.6).' },
      flankWeight: { type: 'number', minimum: 0, maximum: 10, description: 'Weight of being off the threat\'s facing (default 0.4).' },
      holdSeconds: { type: 'number', minimum: 0.1, maximum: 60, description: 'Time in cover before choosing again, seconds (default 3).' },
      holdJitter: { type: 'number', minimum: 0, maximum: 30, description: 'Random deviation of the hold and of the first wait, below holdSeconds (default 1).' },
      acceptRadius: { type: 'number', minimum: 5, maximum: 1000, description: 'How near the soldier must get to its cover, cm (default 50).' },
      ...SCENARIO,
      ...PLAY_TEST_IN,
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive; unproved without squad and threat.' },
      proof: { ...BOUNDARY, description: 'audit_squad_tactics on the scenario.' },
      behaviorTree: { type: 'string', description: 'The tree the soldier runs.' },
      query: { type: 'string', description: 'The cover query.' },
      blackboard: { type: 'string', description: 'The Blackboard.' },
      createdAssets: { type: 'array', items: { type: 'string' }, description: 'Assets this run made (the rest were rewritten).' },
      compiled: { type: 'boolean', description: 'The soldier Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The soldier Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      ...PLAY_TEST_OUT,
    },
    exampleInput: { action: 'compile_squad_tactics', blueprintPath: '/Game/AI/BP_Soldier', spacing: 300, squad: [[0, 0, 0], [200, 0, 0], [400, 0, 0]], threat: 'PlayerStart' } }),
  buildRecord({ parentTool: T, id: `${T}.audit_squad_tactics`, action: 'audit_squad_tactics', family: F,
    topics: ['check squad ai', 'ai does not take cover', 'ai cover is visible', 'squad bunches up', 'cover query check'],
    summary: `Prove a compiled squad as its assets stand now (edited query and tree included) on a scenario: probes of the soldier class at the squad's points, each with the squad's Blackboard, and the threat. The level is left as it was. Rules: ${RULES}. The reply gives each soldier's points, passing points, cover and whether it can fire from it, and the squad's path total against the best. Refused: NOT_COMPILED, INVALID_ARGUMENT, ACTOR_NOT_FOUND, NOT_A_PAWN_BLUEPRINT.`,
    whenToUse: ['A squad\'s cover behaviour should be checked where it will fight: do they all find cover, is it really hidden, do they keep apart, do they choose close to the best.'],
    whenNotToUse: ['Making one: compile_squad_tactics.'],
    inputProps: { blueprintPath: P.blueprintPath, ...SCENARIO }, required: ['blueprintPath', 'squad', 'threat'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when no soldier found cover.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      soldiers: { type: 'array', items: { ...BOUNDARY }, description: '{soldier, points, passing, cover, peek} in the order they chose.' },
      points: { type: 'integer', description: 'Grid points generated over the squad.' },
      covered: { type: 'integer', description: 'Soldiers that found cover.' },
      peeking: { type: 'integer', description: 'Of them, those that see the threat standing up.' },
      pathTotal: { type: 'number', description: 'The squad\'s total nav path to its cover, cm.' },
      bestPathTotal: { type: 'number', description: 'The best assignment\'s total, cm.' },
      gap: { type: 'number', description: 'pathTotal over bestPathTotal.' },
      bestProved: { type: 'boolean', description: 'The search for the best finished: none is better.' },
      rules: { ...BOUNDARY, description: 'wiring, navigation, grid, conformance, cover, spacing, reach, capacity, gap and restored, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_squad_tactics', blueprintPath: '/Game/AI/BP_Soldier', squad: [[0, 0, 0], [200, 0, 0]], threat: [2000, 0, 0], threatYaw: 180 } }),
];
