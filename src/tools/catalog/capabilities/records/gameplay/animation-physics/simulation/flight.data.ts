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
  blueprintPath: STR('The flight director Actor Blueprint (default /Game/Flight/BP_FlightDirector; compile_flight makes it when nothing is there).'),
  actorName: STR('The placed director, by label (default the first of the Blueprint in the level; compile_flight places one when none is).'),
};

const PROOF_IN: Record<string, JsonObject> = {
  category: { type: 'string', enum: ['A', 'B', 'C'], description: 'MIL-F-8785C flight phase the modes are judged for: A (combat, precise tracking), B (cruise, climb; default), C (take-off, approach, landing).' },
  gustCms: { type: 'number', minimum: 0, description: 'Prove every sharp-edged vertical gust up to this speed (cm/s) keeps the angle of attack below the stall for all time (default 0: no gust proof; a proof can take a minute).' },
};

const DERIVATIVES: JsonObject = {
  type: 'object', additionalProperties: false,
  description: 'Nondimensional stability and control derivatives over the defaults (a Navion-like light aircraft): lift CL0, CLa, CLq, CLde; drag polar CD0, K (CD = CD0 + K CL^2); pitch Cm0, Cma, Cmq, Cmde; side force CYb, CYdr; roll Clb, Clp, Clr, Clda, Cldr; yaw Cnb, Cnp, Cnr, Cnda, Cndr (per radian).',
  properties: Object.fromEntries(['CL0', 'CLa', 'CLq', 'CLde', 'CD0', 'K', 'Cm0', 'Cma', 'Cmq', 'Cmde', 'CYb', 'CYdr', 'Clb', 'Clp', 'Clr', 'Clda', 'Cldr', 'Cnb', 'Cnp', 'Cnr', 'Cnda', 'Cndr'].map((Key) => [Key, NUM(`${Key}.`)])),
};

const AUDIT_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'unproved'], description: 'ok: the aircraft trims, every mode meets Level 1 and (with gustCms) the gust proof holds; problems: a rule fails; unproved: nothing fails, but the gust proof found no certificate.' },
  problems: ROWS('Each problem: check (trim, flying_qualities, gust, principal_axes), count, text, at (up to 10).'),
  notes: ROWS('An unproved gust proof: check, count, text.'),
  trim: OBJ('trimmed, speedCms, alphaDeg, elevatorDeg, throttle.'),
  modes: ROWS('Per mode (short_period, phugoid, dutch_roll, roll, spiral): real, imag, damping, frequency (rad/s), met, and checks (measure, value, min or max, met) against MIL-F-8785C Level 1.'),
  gust: OBJ('verdict (proved, violated, unproved), gustCms, flownWorstAlphaDeg and flownAtSeconds (the worst gust flown), patches; when proved, alphaHiDeg and alphaLoDeg (the proved bounds for all time), speedBandCms, level, decayMargin; why when not proved.'),
  mass: OBJ('massKg, inertiaKgCm2 (about the body\'s x, y, z, from the physics body), productOfInertiaRatio.'),
  category: STR('The flight phase judged.'), director: STR('The director read.'),
};

export const FLIGHT_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_flight`, action: 'compile_flight', family: F,
    topics: ['flight model', 'airplane physics', '6dof flight', 'flight simulator', 'aircraft handling', 'stability derivatives', 'flying qualities', 'trim an aircraft', 'plane flies', 'aerodynamics'],
    summary: 'Make an actor fly as a rigid aircraft under Chaos physics with a 6-DOF stability-derivative aerodynamic model (body axes, Etkin and Nelson): lift, a parabolic drag polar, side force, thrust and roll, pitch and yaw moments from the nondimensional derivatives, applied to the actor\'s physics body every tick by a director Actor Blueprint of plain engine nodes (made at blueprintPath when absent); Chaos adds gravity and integrates the body, whose mass and inertia (massKg, inertiaKgCm2 when given) the model reads back. The aircraft is trimmed for steady level flight at speedCms by Newton on dual numbers (angle of attack, elevator, throttle), pitched to its trim attitude and started at the trim speed in Play; elevator, aileron, rudder and throttle are director variables a game can drive. The modes (short period, phugoid, Dutch roll, roll, spiral) are the eigenvalues of the exact Jacobian; with tune, Levenberg-Marquardt on each mode\'s exact sensitivities moves Cmq, Clp, Cnr, Cnb and Clb until every mode meets MIL-F-8785C Level 1 for the category. The result is proved by audit_flight\'s rules on what the director holds (proof, verdict); with keepPlayTest, steady level flight at game seconds 1, 2 and 3 is kept as a Play test. One undo step for the level; the Blueprint is compiled and saved. Refused, the body left as it was: ACTOR_NOT_FOUND, NO_PHYSICS_BODY, NO_TRIM (with why: past the stall, throttle or elevator out of range), INVALID_ARGUMENT, NOT_AN_ACTOR_BLUEPRINT, CREATE_FAILED, PIE_ACTIVE, EDITOR_NOT_READY. SPAWN_FAILED and READBACK_FAILED come after the director Blueprint was written.',
    whenToUse: ['An aircraft (plane, glider, drone with wings) should fly with real flight dynamics in the game, trimmed and with flying qualities shown to meet a standard.'],
    whenNotToUse: ['Only an existing flight setup is checked (audit_flight).', 'The craft should move on orbits in space (compile_orbits).', 'A wheeled vehicle should drive (Chaos vehicles).'],
    inputProps: {
      aircraft: STR('The actor to fly, by label or name: its root must be a primitive with collision that counts toward mass.'),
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
      blueprintPath: STR('The director Blueprint.'), director: STR('The placed director.'),
      tuned: { type: 'array', items: { type: 'string' }, description: 'With tune: each derivative moved, as "Cmq -14.3 -> -18.2".' },
      ...PLAY_TEST_OUT,
    },
    outputRequired: ['verdict', 'blueprintPath', 'director'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_flight', aircraft: 'Plane', speedCms: 5364, wingAreaCm2: 170940, chordCm: 173.7, spanCm: 1018, maxThrustN: 3000, massKg: 1247, inertiaKgCm2: [14209000, 40675000, 47860000], tune: true },
    exampleOutput: { success: true, message: 'Flight compiled: Plane trimmed at 5364 cm/s (0.05 degrees angle of attack, throttle 0.47) by BP_FlightDirector; proof ok. Press Play to fly it.', verdict: 'ok', blueprintPath: '/Game/Flight/BP_FlightDirector.BP_FlightDirector', director: 'BP_FlightDirector' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_flight`, action: 'audit_flight', family: F,
    topics: ['audit flight model', 'flying qualities check', 'aircraft stability check', 'gust response proof', 'stall check', 'mil-f-8785c'],
    summary: 'Prove the flight a placed flight director runs, changing nothing: the aircraft is read back from the director\'s variables and its physics body\'s mass and inertia (what the game will fly). trim: steady level flight exists at the director\'s trim speed (or speedCms), below the stall with throttle and elevator in range. flying_qualities: the short period, phugoid, Dutch roll, roll and spiral modes, the eigenvalues of the exact Jacobian (dual numbers), meet MIL-F-8785C Level 1 for the category. gust (with gustCms): every sharp-edged vertical gust up to gustCms keeps the angle of attack below the stall for all time, proved by a Lyapunov invariant ellipsoid of the linearization shaped for the tightest bound, its decrease checked on the full nonlinear model by Taylor models over patches of its surface (branch and bound): proved with the bounds, violated with the flown gust that stalls, or unproved. principal_axes: the body\'s products of inertia about its own axes are small. Refused: BLUEPRINT_NOT_FOUND, NOT_AN_ACTOR_BLUEPRINT, ACTOR_NOT_FOUND, NOT_A_FLIGHT_DIRECTOR, INVALID_ARGUMENT, EDITOR_NOT_READY.',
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
