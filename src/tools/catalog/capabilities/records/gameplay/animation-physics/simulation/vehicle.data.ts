/**
 * animation_physics Chaos wheeled vehicle handling records
 * (plugins/EngineWire/Source/EngineWirePhysics/Private/Vehicle/): compile_vehicle, audit_vehicle.
 */
import type { CapabilityRecordSource, JsonObject } from '../../../../model.js';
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
  car: OBJ('What was read: massKg, yawInertiaKgM2, comHeightCm, wheelbaseCm, physicsStepSeconds, surfaceFriction, stoppingCapKmh, loads (statics or measured in Play), wheels (bone, wheelClass, axle, xCm and yCm from the centre of mass, staticLoadN, restingForceN, corneringStiffness, frictionForceMultiplier, maxSteerDeg).'),
  actor: { type: 'string', description: 'The vehicle audited.' },
  world: { type: 'string', enum: ['editor', 'play'], description: 'The world it was read in.' },
  loadsNotMeasured: { type: 'string', description: 'In Play, why the spring forces were taken from statics (the car moving, a wheel off the ground).' },
};

const STEER_MAX: JsonObject = { type: 'number', minimum: 0.01, maximum: 1, description: 'The spin proof covers held steering inputs up to this fraction of full lock (default 1; a game that limits steering at speed proves its own range).' };

const SCENE_IN: Record<string, JsonObject> = {
  physicsFps: { type: 'number', minimum: 1, description: 'The frame rate Chaos steps the vehicle at when physics does not tick async (default 60; with async physics its fixed step is used).' },
  surfaceFriction: { type: 'number', minimum: 0, description: 'The ground\'s friction (default: the physical material under the wheels, as Chaos traces it).' },
};

export const VEHICLE_RECORDS: readonly CapabilityRecordSource[] = [
  buildRecord({
    parentTool: T, id: `${T}.compile_vehicle`, action: 'compile_vehicle', family: F,
    topics: ['tune car handling', 'vehicle tuning', 'make the car understeer', 'stop the car spinning', 'chaos vehicle setup', 'cornering stiffness', 'car balance', 'tyre grip tuning'],
    summary: 'Tune a placed Chaos wheeled vehicle to a handling target: an understeer gradient (deg of steer per g) at speedKmh, and a grip limit the front axle reaches first so the car runs wide at its limit rather than spins. The front and rear cornering stiffness are found by Levenberg-Marquardt on dual numbers over Chaos\'s own steady-turn equations (every wheel\'s force exactly as Chaos makes it) with the mean stiffness kept; the friction by each axle\'s lateral capacity (loads x surface x FrictionForceMultiplier) against its share of the weight: the front kept (or set to limitG), the rear raised until its limit is rearMarginPct above. Chaos keeps those settings on wheel classes other vehicles may share, so each tuned wheel gets a child Blueprint of its class (BPW_..._C<stiffness>_F<friction>, everything else inherited, made once and reused; a tuned wheel is re-tuned from the class it came from) and the vehicle\'s wheel setups point at them. The car is then read back from what was written and judged by audit_vehicle\'s rules (proof), with the spin proof when proveKmh is given. One undo step for the vehicle; the wheel Blueprints are saved. Refused: ACTOR_NOT_FOUND, NOT_A_VEHICLE, NO_TUNING (with why: no steering, a gradient past the critical speed, no balance reaching it), PIE_ACTIVE, INVALID_ARGUMENT, CREATE_FAILED.',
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
      proofSeconds: { type: 'number', minimum: 1, maximum: 3600, description: 'The spin proof\'s time budget, seconds (default 300).' },
      steerMax: STEER_MAX,
      ...SCENE_IN,
    },
    required: ['actorName', 'understeerDegPerG'],
    outputProps: {
      verdict: AUDIT_OUT.verdict,
      tuning: OBJ('frontStiffnessScale, rearStiffnessScale, frontFrictionScale, rearFrictionScale (each axle\'s factor on what it had), frontLimitG, rearLimitG, iterations.'),
      wheels: ROWS('Per wheel: bone, wheelClass (its tuned Blueprint\'s class), wheelClassCreated, corneringStiffness, frictionForceMultiplier.'),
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
    summary: 'Prove how a placed Chaos wheeled vehicle handles, changing nothing. The car is read from its own ChaosWheeledVehicleMovementComponent and wheel classes (mass, yaw inertia with InertiaTensorScale, centre of mass and its override, wheel positions as Chaos locates them, CorneringStiffness, FrictionForceMultiplier, SideSlipModifier, WheelLoadRatio, springs and rollbars, steering with its speed curve, downforce), and each tyre\'s lateral force is exactly Chaos\'s: slip angle times cornering stiffness, capped by the force that stops the wheel sliding in one physics step, clipped to the friction circle of its load times the ground\'s physical material friction, with loads from Chaos\'s sprung masses and roll statics (or, in Play with the car at rest, the spring forces Chaos itself reports: its PBD suspension carries part of the weight, so they read below statics and the grip is lower). Per speed: the yaw and sideslip mode\'s stability, damping and frequency from the exact Jacobian (dual numbers), the understeer gradient with its characteristic or critical speed, and the steady-turn grip limit by Newton continuation over held inputs, with the axle that clips first. frame_rate: the speed below which Chaos\'s per-step stopping cap, not the tyre, sets the handling, so it changes with the frame rate. spin (with proveKmh): every steering input held from straight running keeps the sideslip inside sideSlipMaxDeg for all time, proved per box of inputs by a validated Taylor-model flow and an invariant Lyapunov ellipse whose boundary is shown inward by branch and bound: proved, violated (a flown input spins), or unproved. Not modelled (and listed): a LateralSlipGraph, arcade torque controls, longitudinal slip under drive and braking. Refused: ACTOR_NOT_FOUND, NOT_A_VEHICLE, INVALID_ARGUMENT, EDITOR_NOT_READY.',
    whenToUse: ['A car or other Chaos wheeled vehicle should be checked for stable handling, its grip limit, its balance at the limit, frame-rate dependence or spinning out, before Play or after its wheels or mass were changed.'],
    whenNotToUse: ['It should be tuned to a handling target (compile_vehicle).', 'Its lap or acceleration should be measured in the running game (manage_ai measure_racing_car).', 'An aircraft (audit_flight).'],
    inputProps: {
      actorName: { type: 'string', description: 'The vehicle, by label or name: a pawn with a ChaosWheeledVehicleMovementComponent and a simulating skeletal mesh at its root. Read in the Play world while Play runs.' },
      speedsKmh: { type: 'array', items: { type: 'number', minimum: 1 }, minItems: 1, maxItems: 12, description: 'Forward speeds to judge, km/h (default 40, 80, 120).' },
      proveKmh: { type: 'number', minimum: 0, description: 'Prove the spin rule at this speed, km/h (default 0: no proof; a proof can take minutes, within proofSeconds).' },
      proofSeconds: { type: 'number', minimum: 1, maximum: 3600, description: 'The spin proof\'s time budget, seconds (default 300): input boxes left when it runs out are unproved, and the verdict says so.' },
      steerMax: STEER_MAX,
      sideSlipMaxDeg: { type: 'number', minimum: 0.5, maximum: 60, description: 'The sideslip angle past which the car counts as spinning out (default 10).' },
      ...SCENE_IN,
    },
    required: ['actorName'],
    outputProps: AUDIT_OUT, outputRequired: ['verdict'],
    effect: 'read', latency: 'interactive', resources: 'medium', editorStates: ['edit', 'pie'],
    exampleInput: { action: 'audit_vehicle', actorName: 'Buggy', speedsKmh: [40, 90], proveKmh: 60 },
    exampleOutput: { success: true, message: 'Vehicle audited: ok.', verdict: 'ok' },
  }),
];
