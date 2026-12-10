/**
 * Traversal records (2 actions), answered by the EngineWireGameplayAI domain pack
 * (plugins/EngineWire/Source/EngineWireGameplayAI/Private/Traversal/): verify_traversal, build_parkour_course.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const POINT = (description: string): JsonObject => ({ 'x-unreal-reflection-boundary': true, description });

const MOVES = {
  character: { type: 'string', description: 'Whose moves: a Blueprint or class path, or a placed actor\'s label. Read from its CharacterMovementComponent (Jump Z Velocity, Max Walk Speed, Gravity Scale, Max Step Height, walkable floor) or its Mover CharacterMoverComponent (CommonLegacyMovementSettings, gravity override); the capsule from its capsule component. Default a 34 x 88 capsule at 600 cm/s jumping 420 cm/s.' },
  moves: {
    type: 'object', additionalProperties: false, description: 'Moves over the character\'s own.',
    properties: {
      radiusCm: { type: 'number', minimum: 1 }, halfHeightCm: { type: 'number', minimum: 1 },
      speedCmS: { type: 'number', minimum: 0, description: 'The most level speed a jump leaves with.' },
      jumpCmS: { type: 'number', minimum: 0, description: 'The upward speed a jump leaves with.' },
      gravityCmS2: { type: 'number', minimum: 1 }, stepCm: { type: 'number', minimum: 0 },
      walkableDeg: { type: 'number', minimum: 0, maximum: 89, description: 'The steepest walkable slope.' },
      maxDropCm: { type: 'number', minimum: 0, description: 'The highest fall survived (default any).' },
    },
  },
  cellCm: { type: 'number', minimum: 5, description: 'How finely the floors are sampled (default the capsule radius; coarser when the area holds over 400000 cells).' },
};
const PROBLEM_ROWS = ROWS('Each finding: check, count, text, at (each a hop or platform: kind, from, to, problem, shortCm, hit, velocity, seconds, effort, what).');
const VERIFY_OUT = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: every hop asked about is made.' },
  problems: PROBLEM_ROWS,
  reachable: NUM('Platforms reached from from.'),
  unreachedPlatforms: ROWS('Up to 32 platforms not reached, each with the attempt that came nearest (closestFrom, problem, shortCm or hit).'),
  path: ROWS('The hops from from to to.'),
  route: ROWS('Each route hop: hop, kind (walk, jump, drop, none), from, to, velocity, seconds, effort, problem, detourHops.'),
  course: { type: 'string', description: 'The course judged.' }, courseHops: NUM('Its stored hops.'),
  moves: OBJ('The moves used: source (CharacterMovement, Mover or given), radiusCm, halfHeightCm, speedCmS, jumpCmS, gravityCmS2, stepCm, jumpHeightCm.'),
  cellCm: NUM('The sampling used.'), floors: NUM('Floors found.'), platforms: NUM('Platforms they join into.'), hops: NUM('Jumps and drops between platforms.'), ms: NUM('Milliseconds the call took.'),
};

export const AI_TRAVERSAL_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.verify_traversal', action: 'verify_traversal', family: 'ai',
    topics: ['parkour', 'can the player reach', 'jump too far', 'platforming level', 'traversal check', 'mover jump', 'ledge unreachable', 'skippable platform'],
    summary: 'Judge where a character can go by walking, jumping and dropping, from its own movement settings, changing nothing. The area is sampled into floors the capsule stands on, joined into platforms where a step or walkable slope joins them; a hop between platforms is a projectile (the jump\'s upward speed, any level speed up to top speed, the level\'s gravity, landing on the way down; a drop leaves with no upward speed) that counts only when the capsule swept along the arc meets nothing, a jump up blocked by its ledge being tried again with a run-up. From from: reachable platforms (expectAll makes every unreached one a problem: unreachable); with to, the hops there or unreachable_goal with the attempt that came nearest (too_far with shortCm, too_high, blocked with hit, fatal_drop). Along route: each hop (no_hop with its nearest attempt and detourHops), skippable (a jump that cuts past route platforms) and off_floor. With course: the stored parkour course swept again (stale). Refused with CHARACTER_NOT_FOUND, NO_MOVEMENT, NOT_A_PARKOUR_COURSE, NO_FLOOR, ACTOR_NOT_FOUND, INVALID_ARGUMENT (also an area whose survey passes 60 s), TIMEOUT (linking the platforms passed 60 s: narrow marginCm or raise cellCm).',
    whenToUse: ['A platforming or parkour section should be checked against the character\'s jump.', 'After changing jump height, speed or gravity, or moving platforms.'],
    whenNotToUse: ['A course should be made (build_parkour_course).', 'Navmesh walking only (verify_flow_field, analyze_level_layout).'],
    inputProps: {
      ...MOVES,
      from: POINT('Where the character starts: an actor or [x, y, z].'),
      to: POINT('A goal to reach from from: an actor (its top) or [x, y, z].'),
      route: { type: 'array', items: { 'x-unreal-reflection-boundary': true }, description: 'Points or actors to go through in order.' },
      course: { type: 'string', description: 'A course build_parkour_course placed (its name or ParkourCourse_<name>).' },
      expectAll: { type: 'boolean', description: 'Every platform should be reachable from from.' },
      area: OBJ('The area sampled: {min, max}, each [x, y, z] (default round everything named, marginCm wide).'),
      marginCm: { type: 'number', minimum: 0, description: 'How far round the named points the area reaches (default 1500).' },
    },
    required: [],
    outputProps: VERIFY_OUT,
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_traversal', character: '/Game/Characters/BP_Hero', route: ['Ledge_1', 'Ledge_2', 'Roof'] },
    exampleOutput: { success: true, message: '12 platforms, 31 hops between them; no problems.', verdict: 'ok' },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.build_parkour_course', action: 'build_parkour_course', family: 'ai',
    topics: ['generate parkour course', 'jumping puzzle', 'platforming challenge', 'obstacle course', 'parkour level generator'],
    summary: 'Build a parkour course of pillars made for a character\'s own jump at a difficulty, and prove it. Each hop asks difficulty of the top speed (and going up no more of the jump height), its rise drawn up, level or down (seed), its length set by the air time; a jump up keeps the capsule clear of the ledge; every pillar stands higher above the ground than the jump reaches, so a fall cannot climb back in part way, and none is in reach of an earlier pillar but the one before it, so no hop can be skipped, and each stands on the highest floor under its whole top, never inside the level (a first pillar that would is refused NO_ROOM, and a hop with no room says how many tries each reason took); with to, hops are drawn up or down more often by the climb still owed to its height. Pillars are cubes labelled Parkour_<name>_<i> (a rerun replaces them), from from toward to (with no hops, as many as the straight line takes; the pillars only lean toward to, and endsFromToCm says how far the last ends from it) or along yaw. verify_traversal proves them (each hop made, none skippable, the last reached from the first) and its hops are stored on ParkourCourse_<name> (Blueprint at blueprintPath, default /Game/AI/BP_ParkourCourse; pure HopAt(Index) gives a hop\'s start, velocity and landing). runner (a Character Blueprint) gets RunParkourCourse: in Play it is set at each hop\'s take-off and launched with its velocity, the engine\'s movement flies the jump, and where it lands is kept in ParkourLanded; with spawnRunner (default true) one is placed on the first pillar. The whole build is one undo step, taken back when it is refused part way, and a rerun replaces only this course\'s pillars (Parkour_<name>_<digits>). Refused with NO_ROOM, COURSE_NOT_PROVEN (the designed pillars failed verify_traversal; nothing is kept, and the refusal names each problem and carries verify_traversal\'s reply as verify, with where each problem is), CHARACTER_NOT_FOUND, NO_MOVEMENT, NOT_A_CHARACTER, ACTOR_NOT_FOUND, INVALID_ARGUMENT (no from), PATH_NOT_PERMITTED, PIE_ACTIVE.',
    whenToUse: ['A level needs a jumping challenge that is sure to be beatable with the character\'s moves.'],
    whenNotToUse: ['Existing platforms should be checked (verify_traversal).'],
    inputProps: {
      ...MOVES,
      from: POINT('Where the course starts (its first pillar): an actor or [x, y, z].'),
      to: POINT('Where it heads: an actor or [x, y, z] (sets the hop count when hops is not given).'),
      hops: { type: 'integer', minimum: 1, maximum: 64, description: 'Jumps in the course (default 8).' },
      difficulty: { type: 'number', minimum: 0.2, maximum: 0.95, description: 'The share of the character\'s reach each hop needs (default 0.75).' },
      platformCm: { type: 'number', minimum: 20, description: 'Pillar width (default 150, or four capsule radii).' },
      startHeightCm: { type: 'number', minimum: 0, description: 'The first pillar\'s height over the ground (default jump height + 30).' },
      yaw: { type: 'number', description: 'The course\'s heading in degrees when no to is given (default 0).' },
      seed: { type: 'integer', description: 'Draws the rises and turns (default 1).' },
      name: { type: 'string', description: 'The course\'s name (default Course).' },
      blueprintPath: { type: 'string', description: 'The course Blueprint (default /Game/AI/BP_ParkourCourse).' },
      runner: { type: 'string', description: 'A Character Blueprint to run the course in Play.' },
      spawnRunner: { type: 'boolean', description: 'Place a runner on the first pillar (default true).' },
    },
    required: ['from'],
    outputProps: {
      course: { type: 'string', description: 'The course actor.' }, blueprint: { type: 'string', description: 'The course Blueprint.' },
      saved: { type: 'boolean', description: 'The Blueprint saved.' },
      pillars: { type: 'array', items: { type: 'string' }, description: 'The pillars\' labels in order.' },
      tops: ROWS('Each pillar\'s top {x, y, z}.'), hops: NUM('Hops stored.'), difficulty: NUM('The difficulty used.'), endsFromToCm: NUM('With to: how far the last pillar\'s top ends from it, across.'),
      runner: OBJ('The runner Blueprint\'s behaviour report (placed: its label).'),
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'verify_traversal\'s verdict on the course.' },
      verify: OBJ('verify_traversal\'s full reply along the pillars.'),
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'build_parkour_course', from: [0, 0, 0], hops: 8, difficulty: 0.75, runner: '/Game/Characters/BP_Hero' },
  }),
];
