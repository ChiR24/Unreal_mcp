/**
 * 6-DOF flight records (2 actions), answered by the EngineWirePhysics domain pack
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Flight/): compile_flight, audit_flight.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'flight';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });
const STR = (description: string): JsonObject => ({ type: 'string', description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const DIRECTOR_IN: Record<string, JsonObject> = {
  blueprintPath: STR('The flight director Actor Blueprint. An aircraft\'s numbers are written as its class defaults, so each director has a Blueprint of its own: compile_flight defaults to the one the placed director already runs when it serves that director alone, else /Game/Flight/<level>/BP_<director> (numbered _2, _3... when that one serves another actor), makes it when nothing is there, and refuses one that already serves another actor (BLUEPRINT_IN_USE). A placed flight director of actorName running another Blueprint is replaced by one running this, under its name, at the aircraft, in the aircraft\'s level, in the compile\'s one undo step. audit_flight reads the director of this Blueprint.'),
  actorName: STR('The placed director, by label. compile_flight: default <aircraft>_Flight. The director stands in the aircraft\'s level, since the engine will not save a level whose actor refers to an actor of another: a new one is placed there at the aircraft, and a flight director of that name running another Blueprint than blueprintPath, or standing in another level, is replaced there by one running blueprintPath, under that name, at the aircraft, in the compile\'s one undo step. Refused: another actor answers to the name, or one outside the caller\'s paths (ACTOR_NAME_TAKEN); the director of that name flies another aircraft (DIRECTOR_IN_USE). audit_flight: default the only flight director the caller may see (AMBIGUOUS_DIRECTOR when there are more).'),
};

const PROOF_IN: Record<string, JsonObject> = {
  category: { type: 'string', enum: ['A', 'B', 'C'], description: 'MIL-F-8785C flight phase the modes are judged for: A (combat, precise tracking), B (cruise, climb; default), C (take-off, approach, landing).' },
  gustCms: { type: 'number', minimum: 0, description: 'Prove every sharp-edged vertical gust up to this speed (cm/s) keeps the angle of attack below the stall for all time (default 0: no gust proof). The proof runs off the game thread, so the editor keeps working while it does.' },
  proofSeconds: { type: 'number', minimum: 1, maximum: 600, description: 'Wall-clock budget of the gust proof, seconds (default 60): when it runs out the proof stops and is unproved, saying so.' },
};

const DERIVATIVES: JsonObject = {
  type: 'object', additionalProperties: false,
  description: 'Nondimensional stability and control derivatives over the defaults (a Navion-like light aircraft): lift CL0, CLa, CLq, CLde; drag polar CD0, K (CD = CD0 + K CL^2); pitch Cm0, Cma, Cmq, Cmde; side force CYb, CYdr; roll Clb, Clp, Clr, Clda, Cldr; yaw Cnb, Cnp, Cnr, Cnda, Cndr (per radian).',
  properties: Object.fromEntries(['CL0', 'CLa', 'CLq', 'CLde', 'CD0', 'K', 'Cm0', 'Cma', 'Cmq', 'Cmde', 'CYb', 'CYdr', 'Clb', 'Clp', 'Clr', 'Clda', 'Cldr', 'Cnb', 'Cnp', 'Cnr', 'Cnda', 'Cndr'].map((Key) => [Key, NUM(`${Key}.`)])),
};

const AUDIT_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'unproved'], description: 'ok: the aircraft trims, every mode meets Level 1 and (with gustCms) the gust proof holds; problems: a rule fails; unproved: nothing fails, but the gust proof found no certificate.' },
  problems: ROWS('Each problem: check (trim, flying_qualities, gust, principal_axes, frame_rate), count, text, at (up to 10).'),
  notes: ROWS('An unproved gust proof (gust), or a frame past half the frame step bound, where the game overshoots what the model decays smoothly (frame_rate): check, count, text.'),
  trim: OBJ('trimmed, speedCms, alphaDeg, elevatorDeg, throttle.'),
  modes: ROWS('Per mode, named by what its eigenvector moves: order 2 (short_period, phugoid, dutch_roll, roll_spiral: a pair, or two real roots once it splits, judged by its equivalent damping) or 1 (roll, always the fastest real lateral root; spiral; directional, the split Dutch roll root left when roll and spiral join into a roll_spiral pair). real and imag (a root), real2 (order 2: the other root), damping and frequency (rad/s; left out for an order 2 mode with a root at or past zero, judged unstable), met, and checks (measure, value, min or max or why, met) against MIL-F-8785C Level 1 (a roll_spiral is not permitted in categories A and C).'),
  frame: OBJ('stepBoundSeconds: the longest frame at which the director\'s forces, applied once a frame, keep every decaying mode decaying, and mode, the one that sets it; frameSeconds: the frame judged against it, the step the Play tests run at (1/20 s, or the physics clock\'s when finer).'),
  gust: OBJ('verdict (proved, violated, unproved), gustCms, flownWorstAlphaDeg and flownAtSeconds (the worst gust flown), patches, seconds (wall clock); when proved, alphaHiDeg and alphaLoDeg (the proved bounds for all time), speedBandCms, level, decayMargin; why when not proved.'),
  mass: OBJ('massKg, inertiaKgCm2 (about the body\'s x, y, z, from the physics body), productOfInertiaRatio.'),
  category: STR('The flight phase judged.'), director: STR('The director read.'),
};

export const FLIGHT_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_flight`, action: 'compile_flight', family: F,
    topics: ['flight model', 'airplane physics', '6dof flight', 'flight simulator', 'aircraft handling', 'stability derivatives', 'flying qualities', 'trim an aircraft', 'plane flies', 'aerodynamics'],
    summary: 'Make an actor fly as a rigid aircraft under Chaos physics with a 6-DOF stability-derivative aerodynamic model (body axes, Etkin and Nelson): lift, a parabolic drag polar, side force, thrust and roll, pitch and yaw moments from the nondimensional derivatives, applied to the actor\'s physics body every tick by a director Actor Blueprint of plain engine nodes (made at blueprintPath when absent); Chaos adds gravity and integrates the body, whose mass and inertia (massKg, inertiaKgCm2 when given) the model reads back. The aircraft is trimmed for steady level flight at speedCms by Newton on dual numbers (angle of attack, elevator, throttle), pitched to its trim attitude and started at the trim speed in Play; elevator, aileron, rudder and throttle are director variables a game can drive. The modes (short period, phugoid, Dutch roll, roll, spiral, or a coupled roll-spiral) are the eigenvalues of the exact Jacobian, named by what their eigenvectors move; with tune, Levenberg-Marquardt on each mode\'s exact sensitivities moves Cmq, Clp, Cnr, Cnb and Clb until every mode meets MIL-F-8785C Level 1 for the category. The result is proved by audit_flight\'s rules on what the director holds (proof, verdict); with keepPlayTest, steady level flight at game seconds 1, 2 and 3 is kept as a Play test. Each aircraft gets a director of its own (<aircraft>_Flight) and a Blueprint of its own, so compiling a second aircraft leaves the first one flying as it was compiled; an aircraft another placed flight director already flies is refused (AIRCRAFT_FLOWN, naming that director when the caller may see it), since both would apply their forces to it every frame; on 5.4 and later that includes a director in a part of a World Partition level the editor has not loaded (a region or data layer), read from the descriptor World Partition keeps of it (its class and the actors it refers to), and one whose deletion is not saved yet does not count (before 5.4 only loaded directors are seen). The director holds the aircraft, not its body: when Play begins it takes the primitive at the aircraft\'s root, so an aircraft whose root a Blueprint adds keeps flying after its construction script reruns (moved in the editor, the level reopened). One undo step for the level, taken back when a step fails; the Blueprint is compiled and saved before it, and a Blueprint that held a recipe before gets it back when a later step fails, so a placed director keeps flying what it flew. An undo cannot take the saved Blueprint back, so the director keeps the id of the build its class was trimmed for (FlightBuild) and the level\'s (FlightLevelBuild, set in the undo step): when they differ (a recompile undone, or the level not saved after it) it prints so when Play begins and applies no force, and audit_flight refuses it (BUILD_MISMATCH), until compiled again. The proof runs off the game thread. Refused before anything is written, the body left as it was: ACTOR_NOT_FOUND, NO_PHYSICS_BODY, NO_TRIM (with why: past the stall, throttle or elevator out of range), INVALID_ARGUMENT, NOT_AN_ACTOR_BLUEPRINT, BLUEPRINT_IN_USE, ACTOR_NAME_TAKEN, DIRECTOR_IN_USE, AIRCRAFT_FLOWN, ENGINE_CONTENT, PATH_NOT_PERMITTED (also: the aircraft\'s level, where the director stands, is outside the caller\'s paths), INVALID_PATH, ASSET_ALREADY_EXISTS, PACKAGE_ERROR, CREATE_FAILED, PIE_ACTIVE, EDITOR_NOT_READY. After the director Blueprint was written (the reply names it) the level is left as it was and the Blueprint\'s earlier recipe put back: SAVE_FAILED (the Blueprint written but not saved), SPAWN_FAILED, NO_PHYSICS_BODY, READBACK_FAILED, ACTOR_NOT_FOUND (the aircraft left the level while the Blueprint compiled); and ACTOR_NOT_FOUND when the aircraft or its director (found again by name) left the level, or the director no longer flies it, while the proof ran, or BUILD_MISMATCH when this compile was undone or replaced by then.',
    whenToUse: ['An aircraft (plane, glider, drone with wings) should fly with real flight dynamics in the game, trimmed and with flying qualities shown to meet a standard.'],
    whenNotToUse: ['Only an existing flight setup is checked (audit_flight).', 'The craft should move on orbits in space (compile_orbits).', 'A wheeled vehicle should drive (Chaos vehicles).'],
    inputProps: {
      aircraft: STR('The actor to fly, by label or name: its root must be a primitive with collision that counts toward mass (the actor\'s own, or one its Blueprint adds).'),
      speedCms: { type: 'number', minimum: 1, description: 'The trim speed, cm/s.' },
      wingAreaCm2: { type: 'number', minimum: 1, description: 'Wing reference area, cm^2.' },
      chordCm: { type: 'number', minimum: 1, description: 'Mean aerodynamic chord, cm.' },
      spanCm: { type: 'number', minimum: 1, description: 'Wing span, cm.' },
      maxThrustN: { type: 'number', minimum: 0, description: 'Thrust at full throttle, newtons (along the body\'s x axis).' },
      airDensityKgM3: { type: 'number', minimum: 0.000001, description: 'Air density, kg/m^3 (default 1.225, sea level).' },
      derivatives: DERIVATIVES,
      massKg: { type: 'number', minimum: 0, description: 'Set the body\'s mass (default the mass Chaos gives its shapes).' },
      inertiaKgCm2: { type: 'array', items: { type: 'number' }, minItems: 3, maxItems: 3, description: 'Set the body\'s moments of inertia about its x, y and z, kg cm^2 (scales Chaos\'s inertia).' },
      stallAlphaDeg: { type: 'number', minimum: 0.1, description: 'The angle of attack the linear lift holds to (default 15.5).' },
      maxElevatorDeg: NUM('Elevator travel (default 20).'), maxAileronDeg: NUM('Aileron travel (default 20).'), maxRudderDeg: NUM('Rudder travel (default 20).'),
      tune: { type: 'boolean', description: 'Move Cmq, Clp, Cnr, Cnb and Clb (within physical bounds) until every mode meets Level 1 (default false).' },
      toleranceCm: { type: 'number', minimum: 1, description: 'The kept Play test: how far the height may drift (default 10; the distance flown also allows two frames of flight).' },
      ...PROOF_IN, ...DIRECTOR_IN, ...PLAY_TEST_IN,
    },
    required: ['aircraft', 'speedCms', 'wingAreaCm2', 'chordCm', 'spanCm'],
    outputProps: {
      verdict: AUDIT_OUT.verdict, proof: OBJ('audit_flight\'s report on the director just written.'),
      blueprintPath: STR('The director Blueprint.'), director: STR('The placed director (reused, or new in place of one that ran another Blueprint).'),
      tuned: { type: 'array', items: { type: 'string' }, description: 'With tune: each derivative moved, as "Cmq -14.3 -> -18.2".' },
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict', 'blueprintPath', 'director'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_flight', aircraft: 'Plane', speedCms: 5364, wingAreaCm2: 170940, chordCm: 173.7, spanCm: 1018, maxThrustN: 3000, massKg: 1247, inertiaKgCm2: [14209000, 40675000, 47860000], tune: true },
    exampleOutput: { success: true, message: 'Flight compiled: Plane trimmed at 5364 cm/s (0.05 degrees angle of attack, throttle 0.47) by Plane_Flight; proof ok. Press Play to fly it.', verdict: 'ok', blueprintPath: '/Game/Flight/Airfield/BP_Plane_Flight.BP_Plane_Flight', director: 'Plane_Flight' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_flight`, action: 'audit_flight', family: F,
    topics: ['audit flight model', 'flying qualities check', 'aircraft stability check', 'gust response proof', 'stall check', 'mil-f-8785c'],
    summary: 'Prove the flight a placed flight director runs, changing nothing: the aircraft is read back from the director\'s variables and the mass and inertia of the physics body at its aircraft\'s root (what the game will fly). trim: steady level flight exists at the director\'s trim speed (or speedCms), below the stall with throttle and elevator in range. flying_qualities: the short period, phugoid, Dutch roll, roll and spiral modes, the eigenvalues of the exact Jacobian (dual numbers), named by what their eigenvectors move (an overdamped pair judged by its equivalent damping, the roll mode always the fastest real lateral root), meet MIL-F-8785C Level 1 for the category. frame_rate: the director applies its forces once a frame, so every decaying mode must stay decaying at the frame the game steps at. gust (with gustCms, within proofSeconds, off the game thread): every sharp-edged vertical gust up to gustCms keeps the angle of attack below the stall for all time, proved by a Lyapunov invariant ellipsoid of the linearization shaped for the tightest bound, its decrease checked on the full nonlinear model by Taylor models over patches of its surface (branch and bound): proved with the bounds, violated with the flown gust that stalls, or unproved. principal_axes: the body\'s products of inertia about its own axes are small. The director is the one named (actorName, of blueprintPath when given), else the only flight director the caller may see (hidden sublevels included). Refused: BLUEPRINT_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, ACTOR_NOT_FOUND (also when the director or its aircraft, found again by name, left the level, or the director no longer flies it, while the audit ran), AMBIGUOUS_DIRECTOR, NOT_A_FLIGHT_DIRECTOR, BUILD_MISMATCH (the level holds another compile than the director\'s Blueprint, as after undoing a recompile: in Play it applies no force; also when it was compiled again, or its compile undone, while the audit ran), INVALID_ARGUMENT, EDITOR_NOT_READY.',
    whenToUse: ['A flight setup (from compile_flight) should be shown to trim, meet flying qualities and survive gusts before Play, or rechecked after edits.'],
    whenNotToUse: ['No flight setup exists yet (compile_flight).'],
    inputProps: { ...DIRECTOR_IN, ...PROOF_IN, speedCms: { type: 'number', minimum: 1, description: 'Judge at this speed instead of the director\'s trim speed.' } },
    required: [],
    outputProps: AUDIT_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'audit_flight', gustCms: 300 },
    exampleOutput: { success: true, message: 'Flight audited: ok.', verdict: 'ok' },
  }),
];
