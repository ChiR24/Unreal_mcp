/**
 * Companion records (2 actions): compile_companion writes a companion, pet or mount onto a Character Blueprint (a
 * slot beside its leader kept at 10 Hz on the nav mesh: walk, run, step aside, wander when idle, teleport unseen; a
 * mount is also ridden) and proves it with audit_companion, which holds the compiled functions to their model and
 * plays the companion behind a leader walking the level's nav mesh.
 */
import type { CapabilityRecordSource } from '../../../model.js';
import { buildRecord } from '../helpers.js';
import { P } from '../properties.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../shared/play-test-props.js';

const T = 'manage_ai';
const F = 'ai';
const BOUNDARY = { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true } as const;
const SCENARIO = {
  start: { 'x-unreal-reflection-boundary': true, description: 'Where the leader starts walking: a point [x, y, z] or an actor\'s name or label (default the first companion placed).' },
  leaderSpeed: { type: 'number', minimum: 1, maximum: 5000, description: 'The leader\'s walking speed, cm/s (default 450).' },
  leaderHalfHeight: { type: 'number', minimum: 0, maximum: 500, description: 'Height of the leader\'s location above the nav mesh, cm (default 88).' },
  routeRadius: { type: 'number', minimum: 100, maximum: 100000, description: 'How far each of the leader\'s stops may be from the last, cm (default 2500).' },
  stops: { type: 'integer', minimum: 1, maximum: 20, description: 'Stops the leader walks to, pausing at each long enough to idle and wander (default 5).' },
  seed: { type: 'integer', description: 'Seed of the leader\'s stops and the wander points (default 1).' },
  settleSeconds: { type: 'number', minimum: 0.1, maximum: 600, description: 'Longest a companion may take to settle at the leader\'s stop (default 6).' },
} as const;
const RULES = 'data (each companion\'s distances and speeds in order: arrive below run below leash, walk at most run, its slot outside the arrive distance), wiring (CompanionSlot, CompanionSeen, CompanionDecide, OnCompanionModeChanged, OnCompanionTeleported and the BeginPlay that starts the 10 Hz CompanionThink; a mount\'s CompanionMount, CompanionDismount, its dispatchers and the Tick that polls its key), conformance (a probe of the class: its compiled CompanionDecide against the model after every step of scripted and seeded leaders walking and standing, CompanionSlot against the model\'s slot, and CompanionSeen of points about each placed companion against the camera\'s cone and the level\'s geometry; each placed companion\'s own tuning too), follow (a leader walked over the nav mesh to seeded stops, the companion played behind it as its Blueprint acts: it outruns the leader and settles at every stop within settleSeconds), block (it never stands in the walking leader\'s way for more than a second), teleport (each unseen teleport lands on the nav mesh), mount (with no rider in reach, mounting and dismounting change nothing) and restored';

export const AI_COMPANION_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_companion`, action: 'compile_companion', family: F,
    topics: ['companion', 'follower', 'pet', 'mount', 'ride a horse', 'sidekick follows the player', 'buddy ai', 'follow the player', 'teleport when far behind', 'escort'],
    summary: 'Write a companion, pet or mount onto a Character Blueprint, run by a 10 Hz CompanionThink timer started at BeginPlay and walked on the nav mesh by its AI controller (set to possess it placed or spawned). Its leader is CompanionLeader, else the first player\'s pawn. Each step it decides, in this order: past leashDistance from the leader, where the player\'s camera (else the leader\'s eyes) sees neither it nor its slot within viewAngle and sightRange through the level, it is teleported onto the nav mesh at its slot; ahead of a walking leader and within clearance of its line it steps aside, running; after the leader has stood still idleAfterSeconds, unless it is farther than runDistance from its slot, it wanders to reachable points within wanderRadius of the leader, a new one every wanderSeconds; otherwise it walks to its slot (followForward ahead and followRight beside the leader, in the leader\'s frame), runs when farther than runDistance, and settles within arriveDistance (holding until twice that, so it does not stutter). It moves again when its goal moves past repathDistance. OnCompanionModeChanged(Mode: 0 settled, 1 walk, 2 run, 3 wander, 4 teleport, 5 yield) and OnCompanionTeleported(Location) announce it. With mount true it can be ridden: mountKey (polled every frame on the first player\'s controller, whoever it controls) within mountReach seats the first player on it (seatHeight above its origin) and hands it the player\'s control, again sets the player down dismountSide to its right and hands the companion back to its AI controller; OnCompanionMounted and OnCompanionDismounted(Rider). A mount without walk and look controls gets them (add_controls). Every value is an instance-editable variable. Run again to retune. The reply carries audit_companion\'s proof. With keepPlayTest each placed companion is also kept as a Play test of the level: in the running game its mode is one of the six, its speed at most its run speed, it is not mounted, and one following the player from within its leash of the Player Start keeps within its leash of the player. Refused: NOT_A_CHARACTER_BLUEPRINT, BLUEPRINT_NOT_FOUND, INVALID_ARGUMENT, CONTROLS_FAILED.',
    whenToUse: ['A companion, pet, sidekick or mount should follow the player, keep out of their way, idle naturally, never get lost, and (for a mount) be ridden; and the designer wants to know it keeps up in this level.'],
    whenNotToUse: ['Checking a companion already written: audit_companion.', 'An enemy that chases the player: manage_blueprint add_behaviour chase.', 'Squadmates taking cover in a fight: compile_squad_tactics.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      followForward: { type: 'number', minimum: -5000, maximum: 5000, description: 'The slot ahead of the leader in its frame, cm; negative is behind (default -200).' },
      followRight: { type: 'number', minimum: -5000, maximum: 5000, description: 'The slot to the leader\'s right, cm; negative is left (default 150).' },
      arriveDistance: { type: 'number', minimum: 1, maximum: 5000, description: 'Settled within this of its slot, cm (default 75).' },
      runDistance: { type: 'number', minimum: 1, maximum: 50000, description: 'Runs when farther than this from its slot, cm (default 600).' },
      leashDistance: { type: 'number', minimum: 1, maximum: 100000, description: 'Teleported to its slot, unseen, when farther than this from the leader, cm (default 2500).' },
      walkSpeed: { type: 'number', minimum: 1, maximum: 5000, description: 'Walking speed, cm/s (default 300).' },
      runSpeed: { type: 'number', minimum: 1, maximum: 10000, description: 'Running speed, cm/s (default 700).' },
      clearance: { type: 'number', minimum: 0, maximum: 2000, description: 'Half-width of a walking leader\'s way it steps out of, cm (default 120; 0 never).' },
      idleAfterSeconds: { type: 'number', minimum: 0, maximum: 600, description: 'The leader stands still this long before it wanders (default 3).' },
      wanderRadius: { type: 'number', minimum: 0, maximum: 10000, description: 'It wanders within this of the leader, cm (default 400; 0 never).' },
      wanderSeconds: { type: 'number', minimum: 0.1, maximum: 600, description: 'Seconds between wander points (default 4).' },
      viewAngle: { type: 'number', minimum: 1, maximum: 360, description: 'The camera\'s full view angle that must not see a teleport, degrees (default 90).' },
      sightRange: { type: 'number', minimum: 1, maximum: 1000000, description: 'How far that camera sees, cm (default 20000).' },
      repathDistance: { type: 'number', minimum: 1, maximum: 10000, description: 'Its goal moves this far before it is sent again, cm (default 100).' },
      mount: { type: 'boolean', description: 'It can be ridden (default false).' },
      mountKey: { type: 'string', description: 'With mount: the key that mounts and dismounts (default E).' },
      mappingContextPath: { type: 'string', description: 'With mount, when it has no walk and look controls yet: the Input Mapping Context they go in (default /Game/Input/IMC_MCP).' },
      mountReach: { type: 'number', minimum: 1, maximum: 5000, description: 'With mount: the player mounts within this, cm (default 250).' },
      seatHeight: { type: 'number', minimum: -1000, maximum: 1000, description: 'With mount: the rider above the mount\'s origin, cm (default 110).' },
      dismountSide: { type: 'number', minimum: -2000, maximum: 2000, description: 'With mount: the rider is set down this far to its right, cm; negative is left (default 150).' },
      ...SCENARIO,
      ...PLAY_TEST_IN,
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_companion on the class and the companions placed from it.' },
      proofWhy: { type: 'string', description: 'When the proof could not be staged (verdict inconclusive): why, with its code.' },
      ...PLAY_TEST_OUT,
      halfHeight: { type: 'number', description: 'Its location above the nav mesh (its capsule half height).' },
      mount: { type: 'boolean', description: 'It can be ridden.' },
      mountKey: { type: 'string', description: 'The key that mounts it.' },
      mappingContextPath: { type: 'string', description: 'The mapping context of its riding controls, when written now or given.' },
      controlsAdded: { type: 'boolean', description: 'Walk and look controls were written for riding it.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
    },
    exampleInput: { action: 'compile_companion', blueprintPath: '/Game/AI/BP_Wolf', followRight: -150, mount: true } }),
  buildRecord({ parentTool: T, id: `${T}.audit_companion`, action: 'audit_companion', family: F,
    topics: ['check companion', 'does the companion keep up', 'companion gets lost', 'follower blocks the player', 'pet follow check'],
    summary: `Prove a compiled companion as its class and its placed companions stand now (instance tuning included), leaving the level as it was. Rules: ${RULES}. The reply gives the follow (stops, settled stops, the worst settle, the largest lag behind the slot, teleports, yields, wanders and the longest block). Refused: NOT_COMPILED, INVALID_ARGUMENT, ACTOR_NOT_FOUND, NOT_A_CHARACTER_BLUEPRINT.`,
    whenToUse: ['A companion should be checked where it stands: does it keep up with the player through this level, stay out of the way, and never get lost.'],
    whenNotToUse: ['Making one: compile_companion.'],
    inputProps: { blueprintPath: P.blueprintPath, ...SCENARIO }, required: ['blueprintPath'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when nothing was checked.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      companions: { type: 'integer', description: 'Companions placed from the class.' },
      mount: { type: 'boolean', description: 'The class can be ridden.' },
      runs: { type: 'integer', description: 'Decision runs held to the model.' },
      steps: { type: 'integer', description: 'Decisions held to the model.' },
      checks: { type: 'integer', description: 'Slots, sightings and mount checks held to the model.' },
      follow: { ...BOUNDARY, description: '{ran, note, seconds, stops, settledStops, worstSettleSeconds, maxLag, teleports, yields, wanders, longestBlockSeconds}.' },
      rules: { ...BOUNDARY, description: 'data, wiring, conformance, follow, block, teleport, mount and restored, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_companion', blueprintPath: '/Game/AI/BP_Wolf', start: 'PlayerStart', stops: 8 } }),
];
