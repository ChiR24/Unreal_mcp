/**
 * Racing line records (2 actions), answered by the EngineWireGameplayAI domain pack
 * (plugins/EngineWire/Source/EngineWireGameplayAI/Private/RacingLine/): verify_racing_line, plan_racing_line, measure_racing_car.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../model.js';
import { buildRecord } from '../helpers.js';

const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });
const NUM = (description: string): JsonObject => ({ type: 'number', description });

const TRACK = {
  track: { type: 'string', description: 'The actor whose spline (a closed loop, in driving order) runs down the middle of the track.' },
  widthCm: { type: 'number', minimum: 50, description: 'The road\'s width in cm, times each spline point\'s scale Y (default 1000).' },
  sampleCm: { type: 'number', minimum: 25, maximum: 2000, description: 'Spacing in cm of the samples along the track (default 200; a track longer than 4000 samples is sampled more coarsely, and sampleCm answers the spacing used).' },
  carWidthCm: { type: 'number', minimum: 0, description: 'The car\'s width in cm (default 200); half of it and marginCm come off each side.' },
  marginCm: { type: 'number', minimum: 0, description: 'Room kept from each edge and wall in cm (default 25).' },
  gripG: { type: 'number', minimum: 0.05, description: 'Sideways grip of the tyres in g (default 1.0).' },
  accelG: { type: 'number', minimum: 0.01, description: 'Most acceleration in g (default 0.5).' },
  brakeG: { type: 'number', minimum: 0.01, description: 'Most braking in g (default 1.0).' },
  topSpeedKmh: { type: 'number', minimum: 5, description: 'Top speed in km/h (default 220).' },
  car: OBJ('The car measure_racing_car measured (its result\'s car): gripG, brakeG, topSpeedKmh and its accel, brake and coast tables ([[km/h, g], ...]: the acceleration, braking and road load at each speed), which replace the figures above; plan_racing_line also gives each vehicle driver its steer map and rearAxleCm.'),
  gripUse: { type: 'number', minimum: 0.1, maximum: 1, description: 'Share of the grip and braking the speed profile may use (default 0.9 with a measured car, whose grip is the most its tyres held before sliding, so a driver has some in hand; 1 otherwise).' },
};
const JUDGE_OUT = {
  verdict: { type: 'string', enum: ['ok', 'problems'], description: 'ok: the car fits everywhere and the line judged stays on the track within tolerance of the best lap.' },
  problems: ROWS('Each finding: check (narrow, off_track, crosses, overspeed, slow), samples (how many), text, at (up to 64 {x, y, z} on the centre).'),
  track: { type: 'string', description: 'The track actor.' }, judged: { type: 'string', description: 'The line actor judged, or best.' },
  lapSeconds: NUM('The judged line\'s lap.'), bestLapSeconds: NUM('The best (minimum-curvature) line\'s lap for this car.'), gapPercent: NUM('How much longer the judged lap is.'),
  lengthCm: NUM('The judged line\'s length.'), centreLengthCm: NUM('The centre line\'s length.'),
  minSpeedKmh: NUM('The slowest speed on the line.'), minSpeedAt: OBJ('Where, {x, y, z}.'), topSpeedKmh: NUM('The fastest.'),
  energy: NUM('The judged line\'s bending energy (curvature squared times length).'), bestEnergy: NUM('The best line\'s.'), iterations: NUM('Solver iterations for the best line.'),
  samples: NUM('Samples along the track.'), sampleCm: NUM('Their spacing.'), walledSamples: NUM('Samples where a wall narrowed a side.'), ms: NUM('Milliseconds the call took.'),
};

export const AI_RACING_LINE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.verify_racing_line', action: 'verify_racing_line', family: 'ai',
    topics: ['racing line', 'vehicle ai', 'ai drivers crash', 'lap time', 'track too narrow', 'racing line off track', 'autopilot line'],
    summary: 'Judge whether a car can drive a racing line round a closed track, changing nothing. The track\'s centre is a closed spline sampled every sampleCm; its width is widthCm times each point\'s scale Y, a wall inside it (a sideways trace at car height) narrows that side, and the car\'s half width and marginCm come off both sides. The best line is the minimum-curvature line inside that space (damped least squares on the curvatures, each sample\'s own spacing) with the friction-circle speed profile for the car (gripG, accelG, brakeG, topSpeedKmh, or car: a measured car whose acceleration and braking vary with speed). The line judged is line (an actor with a spline), else the one plan_racing_line made for the track, else the best line itself. Problems: narrow (the car does not fit between the walls), off_track (the line leaves the space the car\'s centre may use), crosses (the line, or the best line itself when none is stored, crosses itself), overspeed (its stored speeds pass what the tyres hold on its own curves), slow (its lap is more than tolerancePercent over the best). Refused with ACTOR_NOT_FOUND, NO_SPLINE, NOT_A_LOOP, NOT_A_RACING_LINE.',
    whenToUse: ['A race track and its AI line should be checked after the track, its walls or the car changed.', 'An AI car leaves the road or brakes too late.'],
    whenNotToUse: ['A line should be made (plan_racing_line).'],
    inputProps: { ...TRACK, line: { type: 'string', description: 'The line actor to judge (default the one plan_racing_line made for the track, else the best line).' }, tolerancePercent: { type: 'number', minimum: 0, description: 'How much slower than the best a lap may be before slow (default 3).' } },
    required: ['track'],
    outputProps: JUDGE_OUT,
    outputRequired: [],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'verify_racing_line', track: 'Track_Centre', gripG: 1.2 },
    exampleOutput: { success: true, message: 'RacingLine_Track_Centre: a 61.20 s lap (best 61.20 s), 74 to 220 km/h, on the track all the way.', verdict: 'ok' },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.plan_racing_line', action: 'plan_racing_line', family: 'ai',
    topics: ['make a racing line', 'ai car driving', 'autopilot', 'race ai', 'vehicle follows track', 'ai racer'],
    summary: 'Plan the best racing line round a closed track for a car (as verify_racing_line: the minimum-curvature line inside the walls with its friction-circle speeds, from car when measure_racing_car measured it) and put it in the game: an actor labelled RacingLine_<track> of the Blueprint at blueprintPath (made with a RacingSpline component when missing) holds the line in its spline, the speed at each point in RacingSpeeds and the pedal the speed profile asks there in RacingPedals (from the car\'s acceleration, braking and road load), and its pure function RacingTargetAt(Location, LookaheadSeconds) gives the point to steer for, the speed to hold and the pedal. Each Blueprint in drivers gets a behaviour that drives it every tick: a Chaos wheeled vehicle (DriveRacingLine) steers from its rear axle (RacingRearAxle, from car) by pure pursuit, its angle taken off the rear axle\'s direction of travel, turning the arc\'s curvature into a steering input through the car\'s measured steer map (RacingSteerGains; the bicycle model when none) and the inverse of the car\'s own steering input curve (RacingSteerInverse; Chaos squares steering by default), and sets throttle and brake to the line\'s pedal plus a PI correction on its speed error; a Character (FollowRacingLine) sets its walk speed and moves toward the point. Plain Blueprint nodes that run in a packaged game; a rerun replaces the line and the behaviours. The reply carries verify: verify_racing_line on the placed line. Every refusal about the request comes before anything is written; a step that fails later (a behaviour that cannot be authored, the line that cannot be placed or judged) puts back everything this call changed: the line Blueprint it made is deleted, the Blueprints it changed are put back and saved again, and the tuned values restored. Placing the line actor is one undo step. A path-restricted caller needs the open level, the driver Blueprints and their placed cars under its paths (PATH_NOT_PERMITTED). Refused with ACTOR_NOT_FOUND, NO_SPLINE, NOT_A_LOOP, NOT_A_DRIVER, CHAOSVEHICLESPLUGIN_PLUGIN_NOT_ENABLED, PIE_ACTIVE, PATH_NOT_PERMITTED, SPAWN_FAILED.',
    whenToUse: ['A race track needs AI drivers, or an autopilot for a vehicle round a circuit.'],
    whenNotToUse: ['Only a check is wanted (verify_racing_line).'],
    inputProps: {
      ...TRACK,
      drivers: { type: 'array', items: { type: 'string' }, description: 'Blueprints to drive the line: Chaos wheeled vehicles or Characters.' },
      blueprintPath: { type: 'string', description: 'The line Blueprint (default /Game/AI/BP_RacingLine).' },
    },
    required: ['track'],
    outputProps: {
      line: { type: 'string', description: 'The line actor.' }, blueprint: { type: 'string', description: 'The line Blueprint.' },
      compiled: { type: 'boolean', description: 'The line Blueprint compiled with the RacingLine behaviour.' }, saved: { type: 'boolean', description: 'It was saved.' },
      drivers: ROWS('Each driver Blueprint: driver, behaviour, compiled, saved; a vehicle also rearAxleCm and steerGainBins.'),
      points: NUM('Points on the line.'), lapSeconds: NUM('The planned lap.'),
      changedAssets: { type: 'array', items: { type: 'string' }, description: 'The line Blueprint and each driver Blueprint.' }, affectedActors: { type: 'array', items: { type: 'string' }, description: 'The line actor placed or replaced.' },
      verdict: { type: 'string', enum: ['ok', 'problems'], description: 'verify_racing_line\'s verdict.' },
      verify: OBJ('verify_racing_line\'s full reply on the placed line.'),
    },
    outputRequired: [],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'plan_racing_line', track: 'Track_Centre', drivers: ['/Game/Vehicles/BP_RaceCar'] },
  }),
  buildRecord({
    parentTool: 'manage_ai', id: 'manage_ai.measure_racing_car', action: 'measure_racing_car', family: 'ai',
    topics: ['measure vehicle', 'car grip', 'vehicle acceleration', 'top speed', 'braking distance', 'steering response', 'vehicle tuning'],
    summary: 'Measure a Chaos wheeled vehicle\'s own limits by driving it in Play, for plan_racing_line and verify_racing_line (their car). The car is lifted onto a flat 3 km pad far above the level, with the physical material of the ground it stood on, its own driver paused, and driven by its inputs: full throttle to its top speed (the acceleration it reaches at each speed), a coast-down with neither pedal to half that speed (the road load, fitted as c0 + c2 v^2 after SAE J2263), a full stop (braking at each speed, extended above by the road load), a fixed half lock with a slowly rising speed until its lateral acceleration (ground speed times the turn rate of its path) stops rising or it slides (the cornering grip it sustains, the best one-second mean), and a speed sweep holding half that grip that learns the path curvature each unit of shaped steering gives at each speed (after the car\'s own steering input curve; the steering curve, Ackermann and understeer in one map). Its wheels give the rear axle and wheelbase. It is then put back where it was and the pad removed. About three minutes of Play: the reply comes as a task. Refused with NOT_PLAYING, ACTOR_NOT_FOUND, NOT_A_VEHICLE, SPAWN_FAILED, MEASURE_FAILED (fell off the pad, Play stopped, or the car never moved: no torque curve or driven wheels), CHAOSVEHICLESPLUGIN_PLUGIN_NOT_ENABLED.',
    whenToUse: ['Before plan_racing_line for a Chaos vehicle, so the line\'s speeds and lap time are the car\'s own.', 'A vehicle\'s handling, acceleration or top speed should be known after tuning it.'],
    whenNotToUse: ['The car is a Character (plan_racing_line takes its figures directly).'],
    inputProps: {
      actorName: { type: 'string', description: 'The Chaos vehicle in the Play world.' },
      timeoutSeconds: { type: 'number', minimum: 60, maximum: 3600, description: 'Wall-clock limit (default 600).' },
    },
    required: ['actorName'], plugins: ['ChaosVehiclesPlugin'],
    outputProps: {
      car: OBJ('The car, for plan_racing_line\'s car: gripG, accelG (its best), brakeG (median), topSpeedKmh, topSpeedReached, accel, brake and coast ([[km/h, g], ...] every 9 km/h), steer ([[km/h, path curvature in 1/m per unit of shaped steering]]), steerInput (linear, squared or curve: the car\'s steering input shaping), rearAxleCm (along the car\'s forward axis from its origin), wheelbaseCm.'),
      runs: OBJ('How each run ended: accelEnded (top speed, end of the pad, time), coastEnded, gripEnded (peak, slide, speed, end of the pad), steerMapEnded, surface (the physical material used), samples.'),
    },
    outputRequired: ['car'],
    effect: 'write', behavior: { longRunning: true }, latency: 'long-running', resources: 'high', editorStates: ['pie'],
    exampleInput: { action: 'measure_racing_car', actorName: 'RaceCar1' },
    exampleOutput: { success: true, message: 'RaceCar1 measured: grip 1.03 g, up to 0.54 g of acceleration, 1.14 g of braking, top speed 176 km/h.', car: { gripG: 1.03, accelG: 0.54, brakeG: 1.14, topSpeedKmh: 176.3, topSpeedReached: true, accel: [[13.5, 0.54], [58.5, 0.26]], brake: [[13.5, 1.04]], coast: [[13.5, 0.06]], steer: [[13.5, 0.21]], steerInput: 'squared', rearAxleCm: -130, wheelbaseCm: 260 } },
  }),
];
