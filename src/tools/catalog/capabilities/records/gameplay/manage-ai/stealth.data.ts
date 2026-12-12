/**
 * Stealth records (2 actions): compile_stealth writes a stealth guard onto a Pawn Blueprint (a patrol, a sight cone
 * with range, posture and light, hearing, alertness with states, run at 10 Hz) and proves it with audit_stealth, which holds the
 * compiled functions to their model and searches the level for a hidden route past the placed guards.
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
  start: { ...POINT, description: 'Where the player starts: a point [x, y, z] on the ground, or an actor\'s name or label.' },
  goal: { ...POINT, description: 'Where the player must reach: a point [x, y, z] on the ground, or an actor\'s name or label.' },
  sneakSpeed: { type: 'number', minimum: 10, maximum: 5000, description: 'The crouching player\'s speed for the hidden route, cm/s (default 300).' },
  walkSpeed: { type: 'number', minimum: 10, maximum: 5000, description: 'The upright player\'s speed for the careless walk, cm/s (default 600).' },
  standHeight: { type: 'number', minimum: 0, maximum: 500, description: 'Height above the ground of the standing player\'s location, which the guards look at and half the body their light is averaged over, cm (default 88).' },
  crouchHeight: { type: 'number', minimum: 0, maximum: 500, description: 'The same crouched, cm (default 40).' },
  cell: { type: 'number', minimum: 10, maximum: 1000, description: 'Grid cell of the route search, cm (default 50; grown to keep the grid within 40,000 cells).' },
  horizon: { type: 'number', minimum: 1, maximum: 600, description: 'Longest hidden route searched, seconds (default 90); an area of too many cells for it is searched shorter, as hiddenRoute.horizonSeconds says.' },
  budgetSeconds: { type: 'number', minimum: 0.1, maximum: 120, description: 'Wall time the hidden-route search may take, seconds (default 10); when it runs out the sneak rule is inconclusive.' },
  requireChallenge: { type: 'boolean', description: 'Fail when walking straight to the goal upright is never caught (default true).' },
} as const;
const RULES = 'data (each guard\'s ranges, cones, light and hearing thresholds in order, and a route whose legs have length), wiring (StealthPose, StealthSee, StealthStep, StealthGatherLights, StealthLight, StealthRectLight, StealthListen, StealthHearing, StealthHear, OnStealthStateChanged and the BeginPlay that starts the 10 Hz StealthTick), conformance (a probe of the class: its compiled StealthStep against the model after every step of scripted and seeded sight and sound; then, as each placed guard, its StealthPose at times over two patrol cycles, and of a standing or crouched target near and far, in and out of its cones, behind the level\'s geometry and in its light and shadow, its StealthSee (lit sight), its StealthHearing of the target\'s footfalls at a seeded speed and point in its stride and its StealthHear of a seeded noise, and of a noise raised off the nav mesh behind the most walls about it; and its StealthLight\'s lux and sight factor at seeded spots inside each light\'s reach), sneak (with start and goal: a crouching player has a route out of every guard\'s sight and hearing, found by searching space and time with the cones widened by a margin, and replayed at 10 Hz through the guards it leaves them all unaware), challenge (walking straight to the goal upright along the nav path is caught) and restored';

export const AI_STEALTH_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({ parentTool: T, id: `${T}.compile_stealth`, action: 'compile_stealth', family: F,
    topics: ['stealth', 'guard ai', 'patrol route', 'sight cone', 'vision cone', 'detection meter', 'alertness', 'sneak past guards', 'enemy awareness', 'crouch to hide'],
    summary: 'Write a stealth guard onto a Pawn or Character Blueprint, run by a 10 Hz StealthTick timer started at BeginPlay. While unaware it walks its patrol (route: a closed loop of ground points; at each it waits waitSeconds scanning scanAngle to either side, then walks to the next at patrolSpeed; phase staggers guards) or, with no route, stands and scans about where it was placed; once alerted in any way it stops and faces where it last saw or heard its target. Sight of the target (StealthTarget, else the first player\'s pawn) from its eye (eyeHeight): full within nearRange, falling to none at farRange; full inside focusAngle, peripheralFactor out to peripheralAngle, none beyond; times crouchFactor when the target crouches; none when a Visibility trace hits anything between; and (lightAware) times the light the target stands in: its illuminance in lux from every light component in the level (directional lights their intensity, point and spot lights their candela over the distance squared inside their attenuation window and a spot\'s cone, in the engine\'s units, rect lights on what is in front of them their luminance times the cosine-weighted solid angle of the part of the rect their barn doors leave in view, inside the same window, each unless a trace from that point toward it is blocked, plus ambientLux) averaged over the target\'s body: lightSamples points spaced evenly up it, from bodySpan of its capsule\'s half height below its centre to as far above, so a body half in shadow is half lit; none at darkLux and below (darkFactor), in full from litLux, by the log of the lux between. Hearing (hearing): the target\'s footfalls, one each strideLength it walks faster than quietSpeed (the rest of a stride carried over), are stepLoudness dB at 1 m at stepSpeed, 20 dB less a tenfold slower, crouchLoudness added crouched and surfaceLoudness[its physical surface] on that floor; any Blueprint can make a noise with StealthHear(Location, Loudness); a sound falls 20 log10 of the distance in metres, loses wallLoss for each wall it crosses (each actor a Visibility trace meets between counts every surface of its blocking parts the line enters, traced on their complex collision, so a building crossed in and out counts both walls; up to 8 in all) unless it comes round louder along the nav path, and is heard from hearThreshold dB, in full hearSpan above it. Alertness rises by gain a second at full sight to alertAt and by hearGain a second at full hearing (a footfall by the seconds of walking it stands for, so footfalls raise it as fast as steady sound would) up to hearCap (sound alone makes it suspicious, never alerted), and after forgetSeconds of neither falls by decay a second; the state (StealthState: 0 unaware, 1 suspicious from suspiciousAt, 2 alerted at alertAt and held until alertness falls to calmAt, 3 searching until it is gone) is broadcast by OnStealthStateChanged(State, Alertness) when it changes. Every value is an instance-editable variable, so placed guards take their own route and tuning. Run again to retune. The reply carries audit_stealth\'s proof. With keepPlayTest each placed guard is also kept as a Play test of the level: in the running game its StealthTick timer runs, its alertness stays in 0..alertAt, its state is one of the four and it keeps to its patrol\'s bounds. Refused: NOT_A_PAWN_BLUEPRINT, BLUEPRINT_NOT_FOUND, INVALID_ARGUMENT.',
    whenToUse: ['Guards should patrol, see the player by distance, angle, cover and posture, grow suspicious before they raise the alarm, and calm down after; and a level designer wants to know the section can be sneaked through and cannot be walked through.'],
    whenNotToUse: ['Checking guards already placed: audit_stealth.', 'Taking cover in a fight: compile_squad_tactics.', 'The engine\'s perception component: add_ai_perception_component and setup_perception.'],
    inputProps: {
      blueprintPath: P.blueprintPath,
      eyeHeight: { type: 'number', minimum: -200, maximum: 500, description: 'The eye above the guard\'s location, cm (default 70).' },
      nearRange: { type: 'number', minimum: 0, maximum: 50000, description: 'Seen in full within it, cm (default 600).' },
      farRange: { type: 'number', minimum: 10, maximum: 100000, description: 'Not seen past it, cm (default 2000).' },
      focusAngle: { type: 'number', minimum: 0, maximum: 180, description: 'Half-angle seen in full, degrees (default 30).' },
      peripheralAngle: { type: 'number', minimum: 0, maximum: 180, description: 'Half-angle seen at all, degrees (default 70).' },
      peripheralFactor: { type: 'number', minimum: 0, maximum: 1, description: 'Sight between the two angles (default 0.35).' },
      crouchFactor: { type: 'number', minimum: 0, maximum: 1, description: 'Sight of a crouching target (default 0.5).' },
      gain: { type: 'number', minimum: 0.1, maximum: 10000, description: 'Alertness a second at full sight (default 60).' },
      decay: { type: 'number', minimum: 0, maximum: 10000, description: 'Alertness lost a second once forgotten (default 15).' },
      forgetSeconds: { type: 'number', minimum: 0, maximum: 600, description: 'Unseen this long before alertness falls (default 2).' },
      suspiciousAt: { type: 'number', minimum: 0.1, maximum: 1000, description: 'Suspicious from this alertness (default 30).' },
      alertAt: { type: 'number', minimum: 1, maximum: 1000, description: 'Alerted at this alertness, its top (default 100).' },
      calmAt: { type: 'number', minimum: 0, maximum: 1000, description: 'An alert ends once alertness falls to it (default 50).' },
      route: { type: 'array', items: POINT, description: 'Ground points of the patrol loop, up to 64 ([x, y, z] or {x, y, z}); none: the guard stands.' },
      patrolSpeed: { type: 'number', minimum: 1, maximum: 5000, description: 'Walking speed on the route, cm/s (default 150).' },
      waitSeconds: { type: 'number', minimum: 0, maximum: 600, description: 'Wait at each route point, scanning (default 2).' },
      scanAngle: { type: 'number', minimum: 0, maximum: 180, description: 'How far it looks to either side while waiting or standing, degrees (default 45).' },
      scanPeriod: { type: 'number', minimum: 0.1, maximum: 600, description: 'A standing guard\'s scan, seconds a sweep (default 4).' },
      phase: { type: 'number', minimum: 0, maximum: 100000, description: 'Seconds into its patrol the guard starts (default 0).' },
      lightAware: { type: 'boolean', description: 'Sight depends on the light the target stands in (default true; a level with no lights then hides everyone).' },
      darkLux: { type: 'number', minimum: 0.0001, maximum: 100000, description: 'At or below this illuminance the target is seen at darkFactor, lux (default 0.5).' },
      litLux: { type: 'number', minimum: 0.0001, maximum: 1000000, description: 'From this illuminance the target is seen in full, lux (default 10).' },
      darkFactor: { type: 'number', minimum: 0, maximum: 1, description: 'Sight of a target in the dark (default 0: unseen).' },
      lightSamples: { type: 'integer', minimum: 1, maximum: 9, description: 'Points up the target\'s body the light on it is averaged over, each with its own distances and shadows (default 3; 1: its centre alone).' },
      bodySpan: { type: 'number', minimum: 0, maximum: 1, description: 'How far up and down the body those points reach, as a share of the target\'s half height from its centre (default 0.8).' },
      ambientLux: { type: 'number', minimum: 0, maximum: 1000000, description: 'Illuminance everywhere besides the lights (sky light, bounce), lux (default 0).' },
      hearing: { type: 'boolean', description: 'The guard hears footsteps and noises (default true).' },
      stepLoudness: { type: 'number', minimum: -60, maximum: 200, description: 'Footsteps at stepSpeed, dB at 1 m (default 60).' },
      stepSpeed: { type: 'number', minimum: 1, maximum: 5000, description: 'Speed whose footsteps are stepLoudness, cm/s (default 600).' },
      quietSpeed: { type: 'number', minimum: 1, maximum: 5000, description: 'At or below this speed footsteps are silent, cm/s (default 10).' },
      crouchLoudness: { type: 'number', minimum: -120, maximum: 60, description: 'Added to footsteps while crouched, dB (default -20).' },
      surfaceLoudness: { type: 'object', additionalProperties: { type: 'number', minimum: -60, maximum: 60 }, description: 'dB added to footsteps on a physical surface: keys Default, SurfaceType1..62, an index, or the project\'s name for it (default 0 for all).' },
      hearThreshold: { type: 'number', minimum: -60, maximum: 200, description: 'Quietest sound heard at the guard, dB (default 30).' },
      hearSpan: { type: 'number', minimum: 0.1, maximum: 200, description: 'dB above the threshold heard in full (default 15).' },
      wallLoss: { type: 'number', minimum: 0, maximum: 200, description: 'dB a sound loses through each thing between (default 20).' },
      hearGain: { type: 'number', minimum: 0, maximum: 10000, description: 'Alertness a second at full hearing (default 40).' },
      hearCap: { type: 'number', minimum: 0, maximum: 1000, description: 'Highest alertness sound alone raises, at most alertAt (default 70).' },
      strideLength: { type: 'number', minimum: 1, maximum: 1000, description: 'Distance between the target\'s footfalls, cm (default 75).' },
      ...SCENARIO,
      ...PLAY_TEST_IN,
    },
    required: ['blueprintPath'],
    effect: 'write', behavior: { idempotency: 'idempotent', longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'The proof\'s verdict: pass, fail or inconclusive.' },
      proof: { ...BOUNDARY, description: 'audit_stealth on the guards placed from the class (start and goal for the route rules).' },
      groundOffset: { type: 'number', description: 'Height of the guard\'s location above its route (a Character\'s capsule half height).' },
      routePoints: { type: 'integer', description: 'Points of the default route.' },
      compiled: { type: 'boolean', description: 'The Blueprint compiled with it.' },
      saved: { type: 'boolean', description: 'The Blueprint was saved.' },
      variables: { type: 'array', items: { ...BOUNDARY }, description: 'The variables it uses: {name, status}.' },
      ...PLAY_TEST_OUT,
    },
    exampleInput: { action: 'compile_stealth', blueprintPath: '/Game/AI/BP_Guard', route: [[0, 0, 0], [1500, 0, 0]], farRange: 2500 } }),
  buildRecord({ parentTool: T, id: `${T}.audit_stealth`, action: 'audit_stealth', family: F,
    topics: ['check stealth', 'can the player sneak past', 'guards see too much', 'stealth section too easy', 'detection check'],
    summary: `Prove a compiled stealth guard as its class and its placed guards stand now (instance routes and tuning included), leaving the level as it was. Rules: ${RULES}. The reply gives the hidden route (found, seconds, length, its turns, the replay's highest alertness, walkable cells and those seen at the start) and the careless walk (caught, when, by which guard). Refused: NOT_COMPILED, INVALID_ARGUMENT, ACTOR_NOT_FOUND, NOT_A_PAWN_BLUEPRINT.`,
    whenToUse: ['A stealth section should be checked where it stands: can it be sneaked through, does walking through get caught, and do the guards do what their tuning says.'],
    whenNotToUse: ['Making one: compile_stealth.'],
    inputProps: { blueprintPath: P.blueprintPath, ...SCENARIO }, required: ['blueprintPath'],
    effect: 'read', behavior: { longRunning: true }, latency: 'long-running', resources: 'medium',
    outputProps: {
      verdict: { type: 'string', description: 'pass, fail, or inconclusive when nothing was checked.' },
      failed: { type: 'integer', description: 'Checks broken.' },
      guards: { type: 'integer', description: 'Guards placed from the class (for a caller held to path prefixes, those in levels inside them; the rest are not judged).' },
      runs: { type: 'integer', description: 'Step runs held to the model.' },
      steps: { type: 'integer', description: 'Steps held to the model.' },
      checks: { type: 'integer', description: 'Poses, sightings and hearings held to the model.' },
      lights: { type: 'integer', description: 'Light components in the level the guards\' light is summed over.' },
      wallsHeardThrough: { type: 'integer', description: 'Most walls a noise the conformance rule judged came through.' },
      unreadLights: { type: 'array', items: { type: 'object', properties: { light: { type: 'string' }, why: { type: 'string' } }, required: ['light', 'why'], additionalProperties: false }, description: 'Lights whose brightness a Blueprint cannot read, so the guard leaves that part out: an IES profile (taken as the light\'s own intensity in every direction), a rect light\'s source texture (taken as evenly bright), a rect light on the engine\'s legacy EV formula.' },
      footstepSurfaces: { type: 'array', items: { type: 'string' }, description: 'The surface types (by the project\'s name, else SurfaceTypeN or Default; none over no floor) the floors under the judged footsteps carry, from their physical materials (create_physical_material surfaceType).' },
      hiddenRoute: { ...BOUNDARY, description: '{found, timedOut, horizonSeconds (the horizon searched), horizonCut (an area of too many cells left room for less than horizon: no route found within it makes the sneak rule inconclusive), note, seconds, length, peakAlertness, cell, walkableCells, cellsSeenAtStart, points}; with no route, reachedCells (cells a hidden walk from the start reached), closest (the one of them nearest the goal) and closestCm.' },
      carelessWalk: { ...BOUNDARY, description: '{path, caught, seconds, caughtAt, suspectedAt, heardAt, peakAlertness, by}.' },
      rules: { ...BOUNDARY, description: 'data, wiring, conformance, sneak, challenge and restored, each {checked, failed}.' },
      violations: { type: 'array', items: { ...BOUNDARY, description: '{rule, where}.' }, description: 'At most 50.' },
    },
    exampleInput: { action: 'audit_stealth', blueprintPath: '/Game/AI/BP_Guard', start: 'PlayerStart', goal: [3000, 0, 0] } }),
];
