/**
 * Squad tactics records (2 actions): compile_squad_tactics writes a squad's fire and maneuver as the engine's own
 * tactical stack beside a Pawn Blueprint (a Behavior Tree run by orders, EQS cover and advance queries, its Blackboard,
 * two EQS context Blueprints, and an HTN squad planner in the soldier's graphs) and proves it with audit_squad_tactics,
 * which runs the compiled queries in the engine soldier by soldier and holds them to their model, compares the squad's
 * own choices with its best assignment, and holds the compiled planner to the HTN planner's model.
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
  planStates: { type: 'integer', minimum: 0, maximum: 2000, description: 'Seeded squads the compiled planner is held to the HTN planner on (default 200).' },
  fireFrames: { type: 'integer', minimum: 0, maximum: 20000, description: 'Drawn frames the suppressing soldier\'s trigger is held to the burst model on (default 600).' },
} as const;
const RULES = 'wiring (the query, tree, Blackboard, contexts and the soldier\'s BeginPlay are the compiled ones and name each other), navigation (a nav mesh under every soldier), grid (the generated points sit on the grid around the soldier), conformance (each soldier in turn, its squadmates\' claims on their Blackboards, runs the compiled query in the engine: every passing point and its score, and the single point a run picks, as the model of the engine\'s scoring gives them), assignment (the leader\'s own cover search, run on the soldiers\' options and their path lengths, picks what the model\'s branch and bound picks at the same budget, on the staged squad and 100 drawn ones), cover (each assigned point hidden from the threat\'s eye at crouch height), spacing, reach (a full nav path to each), capacity (the best assignment, searched exactly, covers every soldier, and the leader\'s covers as many), gap (the squad\'s total path within maxGap of the best), planner (the soldier carries the planner, and its TacticsGather, run by the first soldier, measures every soldier as the model does: hidden and peeking from the threat\'s eye, distance, order, on its way to cover), orders (TacticsDecide orders each seeded squad and the staged one as the HTN planner does), recover (every free soldier seen at crouch height is sent to cover), overwatch (a soldier is sent to advance only while overwatch squadmates in cover that see the threat suppress it), fire (the first soldier\'s TacticsFireAt, driven through fireFrames drawn frames of orders and times on its Blackboard, holds TacticsFiring, and an armed soldier\'s weapon trigger, as the burst model does frame for frame) and restored';

export const AI_SQUAD_TACTICS_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_squad_tactics`, action: 'compile_squad_tactics', family: F,
    topics: ['squad ai', 'take cover', 'htn planner', 'bounding overwatch', 'fire and maneuver', 'suppressing fire', 'cover system', 'tactical ai', 'eqs cover query', 'flanking', 'enemy squad', 'cover from the player', 'squad spacing', 'ai hides behind walls'],
    summary: 'Write a squad that takes cover from a threat and advances on it by fire and maneuver onto a Pawn or Character Blueprint, as the engine\'s own tactical stack beside it: BB_<name> (TacticsCover, TacticsThreat, TacticsOrder), EQ_<name>_Cover, EQ_<name>_Advance, BT_<name> and two EQS context Blueprints. The soldier is possessed by an AI controller when placed or spawned, and its BeginPlay runs the tree and puts its TacticsThreat (an instance-editable actor) on the Blackboard. The tree runs the soldier\'s TacticsOrder: cover, once TacticsCover is set, moves there and holds (holdSeconds); advance waits a moment (holdJitter, so the squad does not choose at once), asks the advance query into TacticsCover, moves there and holds (the cover query from minBoundMove to boundMove away and within 60 degrees of the line to the threat, scored for closing on it by advanceWeight); suppress keeps the controller\'s focus on the threat (so its aim tracks it), turns to it and holds, and fires: from the moment the order comes the soldier holds its trigger suppressBurst seconds of every suppressBurst + suppressPause (TacticsFiring, checked each weapon frame); a soldier with compile_weapon_handling\'s weapon (compiled before this) holds that weapon\'s trigger, so its rate, spread, magazine and reload are the weapon\'s; else it holds. A new order aborts the running branch. The squad planner (planner, default on) is an HTN planner in the soldier\'s graphs: every planPeriod seconds the leader (the first soldier of the squad an AI still runs) measures the squad (hidden from the threat\'s eye at crouch height, seeing it standing, distance, on its way to cover) and decomposes Engage: a free soldier that is seen is sent to cover; else, while fewer than maxBounders advance, the overwatch soldiers nearest the threat that can fire from cover suppress and the soldier farthest beyond engageDistance advances; either way, soldiers already advancing go on only while overwatch squadmates suppress, else they are recalled to cover; every other free soldier suppresses when it can, else holds. A squad is the soldiers of the class with the same TacticsSquadName (instance-editable, default Squad; each takes it as an actor tag at BeginPlay), so one class can field several squads, each with its own leader, plan and cover. With planner false each soldier orders itself to cover. Cover is one assignment for the squad: each planPeriod the first soldier runs the cover query for every soldier ordered to cover that has none, or is seen where it holds (its claim dropped), takes each point it reaches in full with its nav path length, and searches out the points that cover the most soldiers with the least total path, pairwise at least spacing apart (exact branch and bound in its graphs, a slice a frame, within 200,000 nodes, TacticsCoverBudget), then puts each soldier\'s point in its TacticsCover. The query rates points on a grid around the soldier (gridSize, gridSpacing) projected on the nav mesh: filters keep points within maxMove, between minThreatDistance and maxThreatDistance from the threat, at least spacing from every other soldier\'s claimed TacticsCover, and hidden from the threat\'s eye (threatEyeHeight) at crouchHeight; scores prefer a short move (moveWeight), a flank off the threat\'s facing (flankWeight) and a spot that sees the threat when standing at peekHeight (peekWeight). The threat context answers the Blackboard\'s TacticsThreat, else the first player\'s pawn; the claims context every other soldier\'s TacticsCover. Run again to retune. With squad and threat the reply carries audit_squad_tactics\'s proof. With keepPlayTest each placed soldier is also kept as a Play test of the level: in the running game it stays within maxThreatDistance (or the distance it was placed at, when farther) of its threat, its TacticsThreat or else the player at the level\'s one Player Start, since every cover it walks to lies inside that range. Refused: NOT_A_PAWN_BLUEPRINT, BLUEPRINT_NOT_FOUND, INVALID_ARGUMENT (planStates or fireFrames out of range, refused before anything is written), ASSET_ALREADY_EXISTS, SAVE_FAILED (an asset written could not be saved).',
    whenToUse: ['Enemies or allies should move to cover from the player or another threat, keep apart, prefer flanks and spots they can shoot from, re-evaluate as the fight moves, and close in by bounding overwatch (some suppress while others advance).'],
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
      planner: { type: 'boolean', description: 'Plan the squad\'s fire and maneuver (default true); false: each soldier orders itself to cover, and the leader still assigns the squad\'s cover.' },
      overwatch: { type: 'integer', minimum: 0, maximum: 11, description: 'Squadmates in cover suppressing the threat while one advances (default 1).' },
      maxBounders: { type: 'integer', minimum: 1, maximum: 12, description: 'Soldiers advancing at once (default 1).' },
      engageDistance: { type: 'number', minimum: 0, maximum: 100000, description: 'A soldier farther than this from the threat advances, cm (default 1500).' },
      boundMove: { type: 'number', minimum: 50, maximum: 20000, description: 'Farthest straight-line move of one advance, cm (default 600).' },
      minBoundMove: { type: 'number', minimum: 0, maximum: 20000, description: 'Least straight-line move of one advance, below boundMove, cm (default 300).' },
      advanceWeight: { type: 'number', minimum: 0, maximum: 10, description: 'The advance query\'s weight for closing on the threat (default 1).' },
      planPeriod: { type: 'number', minimum: 0.1, maximum: 30, description: 'Seconds between the squad\'s plans (default 1).' },
      suppressBurst: { type: 'number', minimum: 0.05, maximum: 30, description: 'Seconds a suppressing soldier holds its trigger in each burst (default 0.6).' },
      suppressPause: { type: 'number', minimum: 0, maximum: 30, description: 'Seconds between its bursts (default 0.9; 0 fires without pause).' },
      crouchInCover: { type: 'boolean', description: 'A Character soldier at rest under an order (cover, advance, suppress) crouches behind its cover and stands up only to fire, peeking over it for each burst (default true; needs manage_character configure_crouch canCrouch).' },
      restSpeed: { type: 'number', minimum: 0.1, maximum: 1000, description: 'Slower than this a soldier is at rest and may crouch, cm/s (default 20).' },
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
      advanceQuery: { type: 'string', description: 'The advance query.' },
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
    summary: `Prove a compiled squad as its assets stand now (edited queries, tree and planner included) on a scenario: probes of the soldier class at the squad's points, each with the squad's Blackboard, and the threat. The level is left as it was. Rules: ${RULES}. The reply gives each soldier's points, passing points, cover and whether it can fire from it, the squad's path total against the best, and the plan for the staged squad (each soldier's order and the methods taken). Refused: NOT_COMPILED, INVALID_ARGUMENT, ACTOR_NOT_FOUND, NOT_A_PAWN_BLUEPRINT.`,
    whenToUse: ['A squad\'s cover behaviour should be checked where it will fight: do they all find cover, is it really hidden, do they keep apart, do they choose close to the best.'],
    whenNotToUse: ['Making one: compile_squad_tactics.'],
    inputProps: { blueprintPath: P.blueprintPath, ...SCENARIO }, required: ['blueprintPath', 'squad', 'threat'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when no soldier found cover.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      soldiers: { type: 'array', items: { ...BOUNDARY }, description: '{soldier, points, passing, cover, peek}: cover is the point the leader assigns it.' },
      points: { type: 'integer', description: 'Grid points generated over the squad.' },
      covered: { type: 'integer', description: 'Soldiers that found cover.' },
      peeking: { type: 'integer', description: 'Of them, those that see the threat standing up.' },
      pathTotal: { type: 'number', description: 'The squad\'s total nav path to its cover, cm.' },
      bestPathTotal: { type: 'number', description: 'The best assignment\'s total, cm.' },
      gap: { type: 'number', description: 'pathTotal over bestPathTotal.' },
      bestProved: { type: 'boolean', description: 'The search for the best finished: none is better.' },
      plan: { ...BOUNDARY, description: '{planner, orders: [{soldier, actor, order, hidden, peek, distance}], methods, backtracks}: the planner on the staged squad.' },
      planStates: { type: 'integer', description: 'Seeded squads the planner was held to.' },
      planAgreed: { type: 'integer', description: 'Of them, those TacticsDecide ordered as the model.' },
      assignAgreed: { type: 'integer', description: 'Of 100 drawn squads, those the leader\'s cover search assigned as the model\'s.' },
      fireFrames: { type: 'integer', description: 'Drawn frames the fire rule drove TacticsFireAt through (fireFrames, default 600).' },
      fireAgreed: { type: 'integer', description: 'Of them, those whose trigger agreed with the burst model.' },
      fireFiring: { type: 'integer', description: 'Of them, those the model fires in.' },
      fireBursts: { type: 'integer', description: 'Times the drawn orders turned to suppress.' },
      armed: { type: 'boolean', description: 'The soldier has a weapon trigger (WeaponFireDown) that suppression holds.' },
      crouchFrames: { type: 'integer', description: 'Drawn frames in which the model crouches the soldier; TacticsFireAt crouched it in the same ones (the fire rule).' },
      canCrouch: { type: 'boolean', description: 'The soldier is a Character that can crouch; false leaves the pose to TacticsCrouching only (manage_character configure_crouch canCrouch true turns it on).' },
      assignNodes: { type: 'integer', description: 'Nodes the leader\'s cover search took on the staged squad.' },
      assignProved: { type: 'boolean', description: 'That search finished within its budget: no assignment is better.' },
      rules: { ...BOUNDARY, description: 'wiring, navigation, grid, conformance, assignment, cover, spacing, reach, capacity, gap, planner, orders, recover, overwatch, fire and restored, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_squad_tactics', blueprintPath: '/Game/AI/BP_Soldier', squad: [[0, 0, 0], [200, 0, 0]], threat: [2000, 0, 0], threatYaw: 180 } }),
];
