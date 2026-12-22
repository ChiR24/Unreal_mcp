/**
 * animation_physics Chaos wheeled vehicle handling records
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Vehicle/): compile_vehicle, audit_vehicle.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
import { PLAY_TEST_IN, PLAY_TEST_OUT } from '../../../shared/play-test-props.js';
import { buildRecord } from '../../helpers.js';

const T = 'animation_physics';
const F = 'vehicle';
const ROWS = (description: string): JsonObject => ({ type: 'array', items: { type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true }, description });
const OBJ = (description: string): JsonObject => ({ type: 'object', additionalProperties: true, 'x-unreal-reflection-boundary': true, description });

const AUDIT_OUT: Record<string, JsonObject> = {
  verdict: { type: 'string', enum: ['ok', 'problems', 'unproved'], description: 'ok: no rule fails (and with proveKmh the spin proof holds); problems: a rule fails; unproved: nothing fails, but the spin proof found no certificate for some inputs.' },
  problems: ROWS('Each problem: check (stability, steering, spin, limit_balance), count, text, at (the speeds, up to 10).'),
  notes: ROWS('Each note: check (frame_rate, loads, limit_balance, spin, unmodelled), count, text, at.'),
  speeds: ROWS('Per audited speed: speedKmh, stable, damping and frequencyHz of the yaw and sideslip mode, understeerDegPerG, balance (understeer, oversteer, or neutral within 0.01 deg/g), characteristicKmh (understeer) or criticalKmh (oversteer), yawGain (steady yaw rate per radian of steer), limitG (the largest steady lateral acceleration over held inputs), limitInput, limitSideSlipDeg, firstToClip (front, rear, none: the axle whose wheels pass their grip first), stoppingCapped.'),
  spin: OBJ('With proveKmh: verdict (proved, violated, unproved), speedKmh, sideSlipMaxDeg, steerMax, boxes and unprovedBoxes (input boxes), provedSideSlipDeg (the bound proved for all time), flownSideSlipDeg and worstInput (the worst held input flown), settledBySeconds, why.'),
  car: OBJ('What was read: massKg, yawInertiaKgM2, comHeightCm, wheelbaseCm, physicsStepSeconds, surfaceFriction, stoppingCapKmh, loads (statics or measured in Play), staticLoadsN (per wheel, for compile_vehicle), steeringInputFunction (linear, squared or customCurve: how SteeringInputRate shapes a held input before it steers; every input here is the SetSteeringInput value), wheels (bone, wheelClass, axle, xCm and yCm from the centre of mass, staticLoadN, restingForceN, corneringStiffness, frictionForceMultiplier, slipStiffnessNPerDeg (what Chaos runs at small slip), lateralSlipGraph, maxSteerDeg).'),
  wheelStates: ROWS('In Play: each wheel\'s state as Chaos reports it now (GetWheelState): inContact, springForceN, slipAngleDeg, slipping, slipMagnitude, skidding, driveTorque, brakeTorque. Absent when the car\'s body does not simulate (Chaos then runs none of its wheels) or Chaos holds fewer wheel states than the car has wheels (it never created the car\'s physics vehicle): loadsNotMeasured says which.'),
  actor: { type: 'string', description: 'The vehicle audited.' },
  world: { type: 'string', enum: ['editor', 'play'], description: 'The world it was read in.' },
  loadsNotMeasured: { type: 'string', description: 'In Play, why the spring forces were taken from statics: the car moving, a wheel off the ground, the car\'s body not simulating physics (Chaos runs no wheel of a body that does not simulate), or Chaos holding no wheel state for some wheel (it did not create the car\'s physics vehicle in this Play session: it makes none when a wheel setup lacks a wheel class or a bone name, or when the movement component\'s updated component is not a primitive component); in the last two no wheel state is read.' },
};

const SIDE_SLIP_MAX: JsonObject = { type: 'number', minimum: 0.5, maximum: 60, description: 'The sideslip angle past which the car counts as spinning out (default 10).' };

const STEER_MAX: JsonObject = { type: 'number', minimum: 0.01, maximum: 1, description: 'The spin proof covers held steering inputs (SetSteeringInput values) up to this magnitude (default 1; the car\'s SteeringInputRate shaping, squared by default, applies before they steer; a game that limits steering at speed proves its own range).' };

const TYRE: (description: string) => JsonObject = (description) => ({
  type: 'object',
  additionalProperties: false,
  description,
  properties: {
    B: { type: 'number', minimum: 0, description: 'Stiffness factor (default 10; or the fit\'s start).' },
    C: { type: 'number', minimum: 0, description: 'Shape factor (default 1.3).' },
    D: { type: 'number', minimum: 0, description: 'Peak Fy / Fz, the friction at the peak (default 1).' },
    E: { type: 'number', maximum: 1, description: 'Curvature factor, at most 1 (default 0.97).' },
    samples: { type: 'array', minItems: 4, items: { type: 'array', minItems: 2, maxItems: 2, items: { type: 'number' } }, description: 'Measured [slip angle in degrees, Fy / Fz] pairs (from a tyre test or a target curve): B, C, D and E are fitted to them by Levenberg-Marquardt on dual numbers, from any given.' },
  },
});

const SCENE_IN: Record<string, JsonObject> = {
  physicsFps: { type: 'number', minimum: 1, description: 'The frame rate Chaos steps the vehicle at when physics does not tick async (default 60; with async physics its fixed step is used).' },
  surfaceFriction: { type: 'number', minimum: 0, description: 'The ground\'s friction (default: the physical material under the wheels, as Chaos traces it).' },
};

export const VEHICLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_vehicle`, action: 'compile_vehicle', family: F,
    topics: ['tune car handling', 'vehicle tuning', 'make the car understeer', 'stop the car spinning', 'chaos vehicle setup', 'cornering stiffness', 'car balance', 'tyre grip tuning'],
    summary: 'Tune a placed Chaos wheeled vehicle to a handling target: an understeer gradient (deg of steer per g) at speedKmh, and a grip limit the front axle reaches first so the car runs wide at its limit rather than spins. With tyre (or frontTyre, rearTyre) each axle first gets a Pacejka Magic Formula, given or fitted to measured samples by Levenberg-Marquardt on dual-number Jacobians, written as the LateralSlipGraph Chaos runs (the formula at each wheel\'s resting load, at Chaos\'s own sample points to graphMaxDeg) with its peak D as the friction; the tuning then moves the formula\'s B (stiffness) and D (peak). A LateralSlipGraph the wheel already has is moved the same way, at Chaos\'s own sample points: its slip axis stretched by the stiffness scale (its slope at no slip moves, its peak does not) and its force by the friction scale over a stretch undoing it (its peak moves, its slope does not), so an axle whose grip the graph\'s peak caps keeps the limit the friction gave it; the peak moves along the slip axis by the friction over the stiffness, so where it would pass the graph\'s last sample the graph is written over a slip range stretched as far (in steps of 20/64 degree, so Chaos samples it at its keys; the wheel row\'s graphMaxDeg) and its peak stays in reach. The front and rear cornering stiffness are found by Levenberg-Marquardt on dual numbers over Chaos\'s own steady-turn equations (every wheel\'s force exactly as Chaos makes it) with the mean stiffness kept; the friction by each axle\'s lateral capacity (loads x surface x FrictionForceMultiplier) against its share of the weight: the front kept (or set to limitG), the rear raised until its limit is rearMarginPct above, each axle\'s limit read again from the graphs as written and the friction pass run again until both are what was asked (tuning.frictionPasses; NO_TUNING when no friction reaches them). Chaos keeps those settings on wheel classes other vehicles may share, so each tuned wheel gets a child Blueprint of its class (BPW_..._C<stiffness>_F<friction>, or _G<graph tag>_F<friction> with a graph, everything else inherited, made once and then reused as it is, never written again since other cars may run it, only saved when the disk does not hold it as it is (an earlier compile could not save it); a tuned wheel is re-tuned from the class it came from, with the tyre an earlier compile gave it and, without limitG, the grip it holds) and the vehicle\'s wheel setups point at them. The car is then read back from what was written and judged by audit_vehicle\'s rules (proof), with the spin proof when proveKmh is given. With keepPlayTest a driver Actor Blueprint of plain engine nodes is placed that drives the car through its own movement component (speed held by throttle and brake, the steering stepped through held inputs; the driver holds the car, not its body or movement: when Play begins it takes the primitive at the car\'s root and its wheeled movement, so a car whose Blueprint\'s construction script adds them keeps driving after it reruns, moved in the editor or the level reopened) and records its yaw rate and lateral acceleration, and a Play test is kept that in each step these match the steady turn the model predicts for that input at the Play test\'s own physics step: the fitted car\'s handling curve, checked in the running game. The driver\'s schedule is its Blueprint\'s class defaults, so each car\'s driver gets a Blueprint of its own (/Game/Vehicles/<level>/BP_<driver>, numbered past one that serves another actor): the driver stands in the car\'s level, since the engine will not save a level whose actor refers to an actor of another: a new one is placed there at the car, and the placed driver of that name is replaced (under its name, at its place, in the car\'s level, in the compile\'s one undo step) when it runs another Blueprint than the one this compile writes (a driverBlueprintPath naming another, or by default when its own also serves other actors, as one placed on a Blueprint shared between cars, which is left as it was) or stands in another level than the car\'s, and compiling a second car leaves the first car\'s kept Play test driving it as it was compiled. All or nothing: where every wheel Blueprint and the driver\'s go, and which driver, are settled before anything is written; the Blueprints are then made and saved (a driver Blueprint that was there before is put back as it was when a later step fails, and the reply says so), and the car\'s change (its wheel setups pointed at them, the driver placed) is one undo step after them, taken back when a step fails, so the car is all tuned or left as it was. The proof runs off the game thread (a proof can take minutes). Refused before anything is written, the car left as it was: ACTOR_NOT_FOUND, NOT_A_VEHICLE (among them a root body whose collision has no physics, a skeletal mesh component\'s own default), NO_TUNING (with why: no steering, a gradient past the critical speed, no balance reaching it), PIE_ACTIVE, EDITOR_NOT_READY, INVALID_ARGUMENT (staticLoadsN not one per wheel, or with keepPlayTest a driver name, <car>_Driver by default, past the 1023 characters a name holds, among them), CREATE_FAILED (a wheel class that is not loaded), ENGINE_CONTENT, PATH_NOT_PERMITTED, INVALID_PATH (a name the engine takes as no package name, such as one holding //: refused before anything there is looked up), ASSET_ALREADY_EXISTS (where a wheel or the driver Blueprint would go holds something else, or the tuned wheel there was changed after it was made), and with keepPlayTest NOT_AN_ACTOR_BLUEPRINT (driverBlueprintPath), BLUEPRINT_IN_USE (the driver Blueprint already serves another actor), ACTOR_NAME_TAKEN (driverName answers to an actor that is not a vehicle driver, or to one outside the caller\'s paths), PATH_NOT_PERMITTED (the car\'s level, where the driver stands, outside the caller\'s paths), DIRECTOR_IN_USE (driverName drives another car), CAR_ALREADY_DRIVEN (another driver drives this car: named when the caller may see it). Once writing starts, the car left as it was and writtenBlueprints listing what was saved before the failure: PACKAGE_ERROR, CREATE_FAILED, SAVE_FAILED (a wheel made now, or one an earlier compile made but could not save, or the driver Blueprint), the driver Blueprint\'s authoring code (BLUEPRINT_NOT_FOUND, TYPE_RESOLUTION_FAILED, STEP_FAILED or the failing step\'s own), READBACK_FAILED, SPAWN_FAILED; and ACTOR_NOT_FOUND when the car or its driver left the level, or another level was opened, while the proof ran (each found again by its class and name in the level compiled, so a Blueprint compile that replaced it meanwhile is not taken for leaving, and a namesake in a level opened since is not taken for it).',
    whenToUse: ['A car or other Chaos wheeled vehicle should understeer by a set amount, keep a set grip, or stop spinning out at its limit.'],
    whenNotToUse: ['Only checking how it handles (audit_vehicle).', 'Setting up wheels, bones, radius or drive in the first place (configure_vehicle).'],
    inputProps: {
      actorName: { type: 'string', description: 'The vehicle, by label or name, in the editor level.' },
      understeerDegPerG: { type: 'number', minimum: -5, maximum: 20, description: 'The understeer gradient to reach: degrees of steer beyond the Ackermann angle per g of lateral acceleration (road cars about 1 to 3; 0 neutral; below 0 oversteer).' },
      speedKmh: { type: 'number', minimum: 1, description: 'The speed the gradient is reached at, km/h (default 80).' },
      limitG: { type: 'number', minimum: 0, description: 'The front axle\'s grip limit, g (default: kept as it is).' },
      rearMarginPct: { type: 'number', minimum: 0, maximum: 100, description: 'How much longer the rear axle holds out than the front, percent of its limit (default 10).' },
      wheelClassPath: { type: 'string', description: 'The folder for the tuned wheel Blueprints (default: each wheel class\'s own folder).' },
      proveKmh: { type: 'number', minimum: 0, description: 'Prove the spin rule on the tuned car at this speed (default 0: no proof).' },
      proofSeconds: { type: 'number', minimum: 1, maximum: 3600, description: 'The spin proof\'s time budget, seconds (default 300), shared by all its work, off the game thread: input boxes left when it runs out are unproved.' },
      steerMax: STEER_MAX,
      sideSlipMaxDeg: { ...SIDE_SLIP_MAX, description: 'With proveKmh: the sideslip angle past which the car counts as spinning out (default 10).' },
      tyre: TYRE('A Magic Formula tyre for both axles, Fy / Fz = D sin(C atan(B a - E (B a - atan(B a)))), a the slip angle in radians: given as B, C, D, E or fitted to samples.'),
      frontTyre: TYRE('The front axle\'s Magic Formula tyre (in place of tyre).'),
      rearTyre: TYRE('The rear axle\'s Magic Formula tyre (in place of tyre).'),
      graphMaxDeg: { type: 'number', minimum: 5, maximum: 90, description: 'The slip angle the written LateralSlipGraph reaches, degrees (default 30; Chaos holds the last value past it and samples 20 steps to it; a tuning that moves the graph\'s peak past it writes the graph further: the wheel row\'s graphMaxDeg).' },
      playTestSteer: { type: 'array', items: { type: 'number', minimum: -1, maximum: 1 }, minItems: 1, maxItems: 8, description: 'With keepPlayTest: the held steering inputs the driver steps through, one per 4 s step (default a quarter, a half and three quarters of the input at the grip limit).' },
      playTestTolerancePct: { type: 'number', minimum: 1, maximum: 100, description: 'With keepPlayTest: how far the measured lateral acceleration and yaw rate may stray from the model\'s steady turn, percent (default 10; at least 0.02 g and 0.5 deg/s).' },
      driverBlueprintPath: { type: 'string', description: 'With keepPlayTest: the driver Actor Blueprint, made when absent (default: the one the driver already runs when it serves that driver alone, else one of its own, /Game/Vehicles/<level>/BP_<driver>). Refused BLUEPRINT_IN_USE when it already serves another actor: its class defaults are the driver\'s schedule. A placed driver of driverName running another Blueprint is replaced by one running this, under its name, at its place, in the car\'s level, in the compile\'s one undo step.' },
      driverName: { type: 'string', description: 'With keepPlayTest: the placed driver\'s label (default: the car\'s driver, else <car>_Driver). A car takes one driver, standing in the car\'s level: a new one goes there at the car, and a placed one standing in another level is replaced there, at its place.' },
      ...PLAY_TEST_IN,
      staticLoadsN: { type: 'array', items: { type: 'number', minimum: 0 }, minItems: 3, description: 'Each wheel\'s spring force at rest, N, in wheel order: audit_vehicle\'s car.staticLoadsN read in Play, in place of statics (Chaos\'s suspension carries part of the weight, so statics overstate the grip).' },
      ...SCENE_IN,
    },
    required: ['actorName', 'understeerDegPerG'],
    outputProps: {
      verdict: AUDIT_OUT.verdict,
      tuning: OBJ('frontStiffnessScale, rearStiffnessScale, frontFrictionScale, rearFrictionScale (each axle\'s factor on what it had), frontLimitG and rearLimitG (each axle\'s limit on the wheels as written, their friction to the precision the class names carry), iterations (Levenberg-Marquardt\'s, over every pass), frictionPasses.'),
      wheels: ROWS('Per wheel: bone, wheelClass (its tuned Blueprint\'s class), wheelClassCreated, wheelClassUnsaved (the Blueprint, made before, holds edits nobody saved; compile_vehicle leaves them so), corneringStiffness, frictionForceMultiplier, lateralSlipGraph, and with a graph graphMaxDeg (the slip angle it is written to).'),
      writtenBlueprints: { type: 'array', items: { type: 'string' }, description: 'The Blueprint packages written and saved: the tuned wheels this compile made, or reused and saved because no file held them yet (one on disk is reused unwritten), and, with keepPlayTest, the driver\'s. On a failure after writing started, what was written before it (the car itself left as it was).' },
      drive: OBJ('With keepPlayTest: driver, blueprintPath, speedKmh, physicsStepSeconds (the Play test\'s step the prediction is made at), steps (input, steady, lateralG, yawRateDegS, sideSlipDeg: the steady turn the model predicts; fromSeconds and toSeconds: the window it is judged in).'),
      ...PLAY_TEST_OUT,
      tyres: OBJ('With a tyre: graphMaxDeg, graphPoints, and front and rear: B, C, D, E, corneringStiffnessPerDeg (B C D per degree), and from samples fitRms, fitIterations, samples.'),
      proof: OBJ('audit_vehicle\'s report on the car as written.'),
      actor: { type: 'string', description: 'The vehicle tuned.' },
    },
    outputRequired: ['verdict'],
    effect: 'write', latency: 'interactive', resources: 'medium', editorStates: ['edit'],
    exampleInput: { action: 'compile_vehicle', actorName: 'Buggy', understeerDegPerG: 1.5, speedKmh: 80 },
    exampleOutput: { success: true, message: 'Vehicle compiled: Buggy tuned to 1.5 deg/g at 80 km/h; proof ok.', verdict: 'ok' },
  }),
  buildRecord({
    parentTool: T, id: `${T}.audit_vehicle`, action: 'audit_vehicle', family: F,
    topics: ['vehicle handling', 'car handling check', 'chaos vehicle tuning', 'understeer oversteer', 'car spins out', 'car stability', 'grip limit', 'wheeled vehicle physics', 'drift', 'tyre forces'],
    summary: 'Prove how a placed Chaos wheeled vehicle handles, changing nothing. The car is read from its own ChaosWheeledVehicleMovementComponent and wheel classes (mass, yaw inertia with InertiaTensorScale, centre of mass and its override, wheel positions as Chaos locates them, CorneringStiffness, FrictionForceMultiplier, SideSlipModifier, WheelLoadRatio, springs and rollbars, steering with its speed curve, downforce), and each tyre\'s lateral force is exactly Chaos\'s: slip angle times cornering stiffness, or the wheel\'s LateralSlipGraph as Chaos samples and interpolates it, capped by the force that stops the wheel sliding in one physics step, clipped to the friction circle of its load times the ground\'s physical material friction, with loads from Chaos\'s sprung masses and roll statics (or, in Play with the car at rest, the spring forces Chaos itself reports: its PBD suspension carries part of the weight, so they read below statics and the grip is lower; only the wheel states Chaos holds are read, none for a car whose physics vehicle it never created or whose body does not simulate). Per speed: the yaw and sideslip mode\'s stability, damping and frequency from the exact Jacobian (dual numbers), the understeer gradient with its characteristic or critical speed, and the steady-turn grip limit by Newton continuation over held inputs, with the axle that clips first. frame_rate: the speed below which Chaos\'s per-step stopping cap, not the tyre, sets the handling, so it changes with the frame rate. spin (with proveKmh): every steering input held from straight running keeps the sideslip inside sideSlipMaxDeg for all time, proved per box of inputs by a validated Taylor-model flow and an invariant Lyapunov ellipse whose boundary is shown inward by branch and bound: proved, violated (a flown input spins), or unproved. Not modelled: longitudinal slip under drive and braking, and arcade torque controls (listed in notes when the car has them on). Refused: ACTOR_NOT_FOUND, NOT_A_VEHICLE (among them a root body whose collision has no physics), INVALID_ARGUMENT, EDITOR_NOT_READY.',
    whenToUse: ['A car or other Chaos wheeled vehicle should be checked for stable handling, its grip limit, its balance at the limit, frame-rate dependence or spinning out, before Play or after its wheels or mass were changed.'],
    whenNotToUse: ['It should be tuned to a handling target (compile_vehicle).', 'Its lap or acceleration should be measured in the running game (manage_ai measure_racing_car).', 'An aircraft (audit_flight).'],
    inputProps: {
      actorName: { type: 'string', description: 'The vehicle, by label or name: a pawn with a ChaosWheeledVehicleMovementComponent and a simulating skeletal mesh at its root. Read in the Play world while Play runs.' },
      speedsKmh: { type: 'array', items: { type: 'number', minimum: 1 }, minItems: 1, maxItems: 12, description: 'Forward speeds to judge, km/h (default 40, 80, 120).' },
      proveKmh: { type: 'number', minimum: 0, description: 'Prove the spin rule at this speed, km/h (default 0: no proof; a proof can take minutes, within proofSeconds, and runs off the game thread, so the editor keeps working).' },
      proofSeconds: { type: 'number', minimum: 1, maximum: 3600, description: 'The spin proof\'s time budget, seconds (default 300), shared by all its work: input boxes left when it runs out are unproved, and the verdict says so.' },
      steerMax: STEER_MAX,
      sideSlipMaxDeg: SIDE_SLIP_MAX,
      ...SCENE_IN,
    },
    required: ['actorName'],
    outputProps: AUDIT_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'audit_vehicle', actorName: 'Buggy', speedsKmh: [40, 90], proveKmh: 60 },
    exampleOutput: { success: true, message: 'Vehicle audited: ok.', verdict: 'ok' },
  }),
];
