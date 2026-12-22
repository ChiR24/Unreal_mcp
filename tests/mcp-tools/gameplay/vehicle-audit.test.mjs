#!/usr/bin/env node
/**
 * compile_vehicle and audit_vehicle on a Chaos wheeled vehicle built from EngineWire's own tools (the car of vehicle.test.mjs: 1200 kg, a
 * 260 cm wheelbase, 170 cm track, configure_vehicle's default wheels) on a floor of the engine's default physical
 * material. In the editor: the car as Chaos would run it (mass, wheel positions, loads from statics summing to its
 * weight, the ground's friction 0.7), the linear handling and grip limit at each speed, and Chaos's per-step stopping
 * cap below about 50 km/h at 60 fps, gone at 240 fps. compile_vehicle tunes it to understeer 1.5 deg/g at 80 km/h with
 * the front reaching its grip first, on tuned child wheel Blueprints read back by the audit and reused by a second compile, and a third proves the spin rule to a sideslip bound it gives. With more grip at the rear (so the front reaches its grip first and
 * the rear stays below its own), the spin proof at 80 km/h (Chaos's speed curve cutting the lock): no held steering input spins it, for all time. In Play, once the car has settled, the
 * spring forces come from Chaos's own wheel states: less than the weight's share, since Chaos's spring force is its rate
 * times compression while its PBD suspension constraint carries the rest, so the grip limit drops. Staggered tyres (front
 * and rear Magic Formulas of their own, graphs to 20 degrees) tuned to 2 deg/g at 60 km/h with the front held to 0.9 g:
 * a named driver steps through two given inputs, each held turn within 8% of the model in the running game. A missing
 * actor and an actor that is no vehicle are refused.
 * Each car's driver has a Blueprint of its own, since its schedule is its class defaults: a second driver for a car that
 * has one is refused, the staggered car's driver gets its own Blueprint under /Game/Vehicles/<level>/, and a second car
 * built the same way is tuned to 80 km/h with a driver of its own (borrowing the first car's driver Blueprint is
 * refused); the first car's kept test, run again after it, still drives the first car at its own 60 km/h. A driver
 * whose Blueprint also serves another actor (as drivers placed before each car got a Blueprint of its own all shared
 * one) is replaced, under its own name, by one on a Blueprint of its own, the shared Blueprint left as it was. Wheel
 * Blueprints asked into engine content, or into a folder whose name holds "//", and a driver named after a car whose
 * label leaves no room for "_Driver" in a name, refuse the compile before anything is written or looked up, and the car
 * keeps the wheels it had. Audited in Play, a car whose body does not simulate and a
 * car Chaos made no physics vehicle for (a wheel setup with no bone) answer with their loads from statics, no wheel
 * states, and say why. A compile that runs a tuned wheel made before leaves edits someone has not saved in it unsaved,
 * and says it holds some.
 * A car Blueprint whose body and wheeled movement its construction script adds (a Pawn with both added as components)
 * is refused while its body keeps a skeletal mesh's own NoCollision preset (no physics body in Play), then, its body
 * given the Vehicle preset in the Blueprint, compiled with a kept Play test, then moved in the editor, which reruns its
 * construction script and makes both anew: it keeps its tuned wheels, and the kept test still drives it, since the
 * driver reads the car's body and movement when Play begins. Moved into a sublevel, its driver left in the persistent
 * level, the car is compiled with another driver Blueprint: the driver is replaced in the car's level under its own
 * name, writing only that Blueprint (the tuned wheels already on disk are reused unwritten), and one undo takes the
 * whole compile back. Compiled again on its own Blueprint, the driver standing in the persistent level is again
 * replaced in the car's level, the open level then saves (no actor of it refers to one in the sublevel), and the kept
 * test drives the car there.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/VehicleAudit_${ts}`;
const CAR = `AuditCar_${ts}`;
const CAR_B = `AuditCarB_${ts}`;
// a car Blueprint whose body and movement its construction script adds, and the sublevel it is moved into
const SCS_CAR = `AuditScsCar_${ts}`;
const SCS_BP = `${DIR}/BP_ScsCar`;
const LEVEL = `VehicleAudit_${ts}`;
const SUB = `VehicleAuditSub_${ts}`;
// a label 1018 characters long: <label>_Driver would be past the 1023 characters a name holds
const CAR_B_LONG = `${'B'.repeat(1004)}_${ts}`;
// where a driver Blueprint of its own goes: /Game/Vehicles/<level>/BP_<driver>
const OWN = `/Game/Vehicles/VehicleAudit_${ts}`;
const BODY = `AuditBody_${ts}`;
const FLOOR = `AuditFloor_${ts}`;
const R = 'structuredContent.result';
// a tyre test's lateral force curve: the Magic Formula with B 8.5, C 1.4, D 1.05, E 0.6, sampled every 2 degrees
const MF = { B: 8.5, C: 1.4, D: 1.05, E: 0.6 };
const mf = (deg) => { const a = Math.abs(deg) * Math.PI / 180, ba = MF.B * a; return Math.sign(deg) * MF.D * Math.sin(MF.C * Math.atan(ba - MF.E * (ba - Math.atan(ba)))); };
const SAMPLES = Array.from({ length: 21 }, (_, i) => -20 + 2 * i).map(deg => [deg, Number(mf(deg).toFixed(6))]);
// staggered tyres, as a road car on a wider rear: a sharper, lower-peaked front and a grippier rear
const STAGGER = { front: { B: 10, C: 1.3, D: 1, E: 0.97 }, rear: { B: 9, C: 1.35, D: 1.1, E: 0.9 } };
const WHEELS = { WheelFL: [130, -85, -10], WheelFR: [130, 85, -10], WheelRL: [-130, -85, -10], WheelRR: [-130, 85, -10] };

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `VehicleAudit_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a floor a kilometre across', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: FLOOR, location: { x: 0, y: 30000, z: -50 }, scale: [1000, 1000, 1] }, expected: 'success' },
  { scenario: 'Setup: a box body', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: BODY, location: { x: 0, y: 30000, z: 0 }, dimensions: { x: 400, y: 180, z: 60 } }, expected: 'success' },
  { scenario: 'Setup: baked to a static mesh', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: BODY, outputPath: `${DIR}/SM_Body`, collision: 'box' }, expected: 'success' },
  { scenario: 'Setup: a skeleton', toolName: 'animation_physics', arguments: { action: 'create_skeleton', path: `${DIR}/SK_Car`, rootBoneName: 'Root' }, expected: 'success' },
  ...Object.entries(WHEELS).map(([bone, at]) => ({ scenario: `Setup: wheel bone ${bone}`, toolName: 'animation_physics', arguments: { action: 'edit_skeleton', edit: 'add_bone', skeletonPath: `${DIR}/SK_Car`, boneName: bone, parentBoneName: 'Root', location: at }, expected: 'success' })),
  { scenario: 'Setup: the body skinned to it', toolName: 'animation_physics', arguments: { action: 'skin_mesh_to_skeleton', staticMeshPath: `${DIR}/SM_Body`, skeletonPath: `${DIR}/SK_Car`, outputPath: `${DIR}/SKM_Car` }, expected: 'success' },
  { scenario: 'Setup: a physics asset', toolName: 'animation_physics', arguments: { action: 'edit_physics_asset', edit: 'create', skeletalMeshPath: `${DIR}/SKM_Car`, outputPath: `${DIR}/PA_Car`, assignToMesh: true, geomType: 'box' }, expected: 'success' },
  { scenario: 'Setup: its chassis box', toolName: 'animation_physics', arguments: { action: 'edit_physics_asset', edit: 'add_body', physicsAssetPath: `${DIR}/PA_Car`, boneName: 'Root', bodyType: 'box', width: 400, depth: 180, height: 60 }, expected: 'success' },
  { scenario: 'Setup: a vehicle pawn Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Car', savePath: DIR, parentClass: '/Script/ChaosVehicles.WheeledVehiclePawn' }, expected: 'success' },
  { scenario: 'Setup: placed', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'blueprint', blueprintPath: `${DIR}/BP_Car`, actorName: CAR, location: { x: 0, y: 30000, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: with the car mesh', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR, componentName: 'VehicleMesh', properties: { SkeletalMeshAsset: `${DIR}/SKM_Car.SKM_Car` } }, expected: 'success' },
  { scenario: 'ACTION: a dotted propertyPath alone sets one property', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR, componentName: 'VehicleMesh', propertyPath: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },

  { scenario: 'Setup: four wheels', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR, mass: 1200, wheelClassPath: `${DIR}/Wheels`, wheels: Object.keys(WHEELS).map(boneName => ({ boneName })) }, expected: 'success' },

  { scenario: 'AUDIT: the car as Chaos runs it, in the editor', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [30, 80] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.world`, equals: 'editor', label: 'read in the editor' },
    { path: `${R}.car.massKg`, equals: 1200, label: 'its mass' },
    { path: `${R}.car.wheelbaseCm`, approximately: 260, tolerance: 1, label: 'the wheelbase from the wheel bones' },
    { path: `${R}.car.wheels`, length: 4, label: 'four wheels' },
    { path: `${R}.car.wheels.0.axle`, equals: 'front', label: 'the front axle' },
    { path: `${R}.car.wheels.0.maxSteerDeg`, equals: 40, label: 'steering 40 degrees' },
    { path: `${R}.car.wheels.2.maxSteerDeg`, equals: 0, label: 'the rear does not steer' },
    { path: `${R}.car.surfaceFriction`, equals: 0.7, label: 'the default physical material under the wheels' },
    { path: `${R}.car.loads`, equals: 'statics', label: 'loads from statics' },
    { path: `${R}.speeds`, length: 2, label: 'both speeds judged' },
    { path: `${R}.speeds.1.stable`, equals: true, label: 'stable at 80 km/h' },
    { path: `${R}.speeds.1.limitG`, approximately: 1.4, tolerance: 0.01, label: 'the grip limit: friction 0.7 times the tyres\' 2' },
    { path: `${R}.speeds.1.balance`, equals: 'neutral', label: 'equal tyres, the centre of mass between the axles: neutral' },
    { path: `${R}.speeds.0.stoppingCapped`, equals: true, label: 'at 30 km/h the stopping cap sets the force' },
    { path: `${R}.speeds.1.stoppingCapped`, equals: false, label: 'at 80 km/h the tyre does' },
    { path: `${R}.car.stoppingCapKmh`, approximately: 55, tolerance: 25, label: 'the cap between' },
    { path: `${R}.notes`, includesObject: { check: 'frame_rate' }, label: 'the frame-rate note' },
    { path: `${R}.notes`, includesObject: { check: 'loads' }, label: 'statics are an upper estimate of Chaos\'s spring forces' }] },
  { scenario: 'AUDIT: at 240 fps the cap is below both speeds', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [30, 80], physicsFps: 240 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.car.physicsStepSeconds`, approximately: 0.00415, tolerance: 5e-05, label: 'a quarter of the step' },
    { path: `${R}.speeds.0.stoppingCapped`, equals: false, label: 'no longer capped at 30 km/h' }] },
  { scenario: 'AUDIT: a given surface friction', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [80], surfaceFriction: 0.35 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.car.surfaceFriction`, equals: 0.35, label: 'the friction given' },
    { path: `${R}.speeds.0.limitG`, approximately: 0.7, tolerance: 0.01, label: 'the grip limit is the surface friction times the tyres\' 2' }] },
  { scenario: 'COMPILE: tuned to understeer 1.5 deg/g at 80 km/h', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 80, wheelClassPath: `${DIR}/Tuned` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 1.5, tolerance: 0.01, label: 'the gradient reached, read back from the wheels written' },
    { path: `${R}.proof.speeds.0.balance`, equals: 'understeer', label: 'an understeering car' },
    { path: `${R}.proof.speeds.0.firstToClip`, equals: 'front', label: 'the front reaches its grip first' },
    { path: `${R}.tuning.rearFrictionScale`, approximately: 1.1, tolerance: 0.001, label: 'the rear grip raised by the margin' },
    { path: `${R}.tuning.frontStiffnessScale`, lte: 1, label: 'less front stiffness' },
    { path: `${R}.wheels`, length: 4, label: 'four wheels' },
    { path: `${R}.wheels.0.wheelClass`, includes: `${DIR}/Tuned/BPW_R32_W20_G2_Steer40_C`, label: 'a tuned child of the steering wheel' },
    { path: `${R}.wheels.0.wheelClassCreated`, equals: true, label: 'made' },
    { path: `${R}.wheels.1.wheelClassCreated`, equals: false, label: 'and reused by the other front wheel' }] },
  { scenario: 'AUDIT: the tuned car reads the same', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [80] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.speeds.0.understeerDegPerG`, approximately: 1.5, tolerance: 0.01, label: 'still 1.5 deg/g' },
    { path: `${R}.car.wheels.0.wheelClass`, includes: `${DIR}/Tuned/`, label: 'on the tuned wheels' }] },
  { scenario: 'COMPILE: again, to the same target, reuses the tuned wheels', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 80, rearMarginPct: 0, wheelClassPath: `${DIR}/Tuned` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.tuning.frontStiffnessScale`, approximately: 1, tolerance: 0.002, label: 'nothing left to change' },
    { path: `${R}.wheels.0.wheelClassCreated`, equals: false, label: 'the same wheel, not a tuning of a tuning' }] },
  { scenario: 'COMPILE: the spin proof on the tuned car, to a sideslip bound of its own', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 80, rearMarginPct: 0, wheelClassPath: `${DIR}/Tuned`, proveKmh: 80, steerMax: 0.02, sideSlipMaxDeg: 0.5, proofSeconds: 60 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.proof.spin.speedKmh`, equals: 80, label: 'proved at 80 km/h' },
    { path: `${R}.proof.spin.sideSlipMaxDeg`, equals: 0.5, label: 'against the bound given, not the default 10' }] },
  { scenario: 'COMPILE: the front held to 1.2 g', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 80, limitG: 1.2, wheelClassPath: `${DIR}/Tuned` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.tuning.frontLimitG`, approximately: 1.2, tolerance: 0.002, label: 'the front axle at 1.2 g' },
    { path: `${R}.tuning.rearLimitG`, approximately: 1.32, tolerance: 0.003, label: 'the rear 10% over it' }] },
  { scenario: 'COMPILE: another balance with no limitG keeps the 1.2 g', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 2, speedKmh: 80, wheelClassPath: `${DIR}/Tuned` }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 2, tolerance: 0.01, label: 'the new gradient' },
    { path: `${R}.tuning.frontLimitG`, approximately: 1.2, tolerance: 0.002, label: 'the grip the car had, not the 2 g its wheels came with' },
    { path: `${R}.tuning.rearLimitG`, approximately: 1.32, tolerance: 0.003, label: 'and the rear\'s' }] },
  { scenario: 'ERROR: oversteer past its critical speed cannot be tuned', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: -5, speedKmh: 80 }, expected: 'error|NO_TUNING' },
  { scenario: 'Setup: more grip at the rear, so the car understeers at its limit', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR, wheelClassPath: `${DIR}/Wheels`, wheels: [{ boneName: 'WheelFL', steering: true }, { boneName: 'WheelFR', steering: true }, { boneName: 'WheelRL', friction: 3, drive: true }, { boneName: 'WheelRR', friction: 3, drive: true }] }, expected: 'success' },
  { scenario: 'PROVE: no held steering input up to a tenth of the full steering input spins it at 80 km/h', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [80], proveKmh: 80, steerMax: 0.1, sideSlipMaxDeg: 10, proofSeconds: 900 }, expected: 'success', timeoutMs: 1200000, assertions: [
    { path: `${R}.spin.verdict`, equals: 'proved', label: 'proved for all time' },
    { path: `${R}.spin.provedSideSlipDeg`, lte: 10, label: 'inside the bound' },
    { path: `${R}.spin.unprovedBoxes`, equals: 0, label: 'every input box' }] },
  { scenario: 'ERROR: no such actor', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: `NoCar_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: an actor that is no vehicle', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: FLOOR }, expected: 'error|NOT_A_VEHICLE' },

  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'AUDIT: in Play, the springs measured once the car settles', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [80] }, expected: 'success', timeoutMs: 300000, repeatWhile: { path: `${R}.car.loads`, equals: 'statics', pollMs: 3000 }, captureResult: { key: 'loads', fromField: 'result.car.staticLoadsN' }, assertions: [
    { path: `${R}.world`, equals: 'play', label: 'read in Play' },
    { path: `${R}.car.loads`, equals: 'measured in Play', label: 'from Chaos\'s wheel states' },
    { path: `${R}.car.wheels.0.staticLoadN`, gte: 500, label: 'a spring force read' },
    { path: `${R}.car.wheels.0.staticLoadN`, lte: 2940, label: 'no more than the wheel\'s share of the weight (Chaos\'s PBD suspension carries the rest)' },
    { path: `${R}.speeds.0.limitG`, lte: 1.39, label: 'so less grip than statics give' },
    { path: `${R}.speeds.0.stable`, equals: true, label: 'still stable' }] },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1 }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'COMPILE: a Magic Formula fitted to tyre data, on the loads measured in Play, with a driven Play test', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 80, tyre: { samples: SAMPLES }, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Tyred`, keepPlayTest: true, driverBlueprintPath: `${DIR}/BP_Driver` }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'driveTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.tyres.front.B`, approximately: MF.B, tolerance: 0.01, label: 'the stiffness factor recovered' },
    { path: `${R}.tyres.front.C`, approximately: MF.C, tolerance: 0.001, label: 'the shape' },
    { path: `${R}.tyres.front.D`, approximately: MF.D, tolerance: 0.001, label: 'the peak' },
    { path: `${R}.tyres.front.E`, approximately: MF.E, tolerance: 0.005, label: 'the curvature' },
    { path: `${R}.tyres.front.fitRms`, lte: 1e-5, label: 'a fit to the data\'s rounding' },
    { path: `${R}.tyres.graphPoints`, equals: 21, label: 'Chaos\'s 21 samples' },
    { path: `${R}.wheels.0.lateralSlipGraph`, equals: true, label: 'written as the wheel\'s LateralSlipGraph' },
    { path: `${R}.wheels.0.wheelClass`, includes: '_G', label: 'on a wheel class named by its graph' },
    { path: `${R}.proof.car.wheels.0.lateralSlipGraph`, equals: true, label: 'read back as a graph' },
    { path: `${R}.proof.car.loads`, equals: 'measured in Play', label: 'on the measured loads' },
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 1.5, tolerance: 0.01, label: 'the gradient reached on the graph Chaos runs' },
    { path: `${R}.proof.speeds.0.firstToClip`, equals: 'front', label: 'the front reaches its grip first' },
    { path: `${R}.drive.steps`, length: 3, label: 'three held inputs along the handling curve' },
    { path: `${R}.drive.physicsStepSeconds`, approximately: 0.0333, tolerance: 0.0001, label: 'predicted at the Play test\'s own step' },
    { path: `${R}.drive.driver`, equals: `${CAR}_Driver`, label: 'the car\'s driver, <car>_Driver' },
    { path: `${R}.drive.blueprintPath`, equals: `${DIR}/BP_Driver.BP_Driver`, label: 'on the driver Blueprint given' },
    { path: `${R}.writtenBlueprints`, includes: `${DIR}/BP_Driver`, label: 'which the reply says it wrote' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' },
    { path: `${R}.playTest.expect`, length: 3, label: 'one window per input' }] },
  { scenario: 'RUN: driven in the running game, the car follows the handling curve the model predicts', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:driveTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'ERROR: a second driver for a car that has one (two would fight over its inputs)', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 80, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Tyred`, keepPlayTest: true, driverName: `${CAR}_Other` }, expected: 'error|CAR_ALREADY_DRIVEN', assertions: [
    { path: 'structuredContent.message', includes: `${CAR}_Driver`, label: 'naming the driver it has' }] },
  { scenario: 'PROVE: the graph tyres, no held input up to a tenth of the full steering input spins it at 80 km/h', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR, speedsKmh: [80], proveKmh: 80, steerMax: 0.1, proofSeconds: 900 }, expected: 'success', timeoutMs: 1200000, assertions: [
    { path: `${R}.car.wheels.0.lateralSlipGraph`, equals: true, label: 'the graph modelled' },
    { path: `${R}.car.wheels.3.lateralSlipGraph`, equals: true, label: 'on every wheel' },
    { path: `${R}.spin.verdict`, equals: 'proved', label: 'proved for all time' },
    { path: `${R}.spin.unprovedBoxes`, equals: 0, label: 'every input box' }] },

  { scenario: 'Setup: the first driver\'s kept test retired', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:driveTest}' }, expected: 'success' },
  { scenario: 'Setup: a second actor on the first driver\'s Blueprint, as two cars\' drivers shared one before', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'blueprint', blueprintPath: `${DIR}/BP_Driver`, actorName: `${CAR}_Shared`, location: { x: 0, y: 32000, z: 100 } }, expected: 'success' },
  { scenario: 'COMPILE: at 70 km/h, the driver on a shared Blueprint replaced by one on a Blueprint of its own', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 1.5, speedKmh: 70, tyre: { samples: SAMPLES }, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Tyred`, keepPlayTest: true }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'ownDriverTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.drive.driver`, equals: `${CAR}_Driver`, label: 'the car\'s driver, under its own name' },
    { path: `${R}.drive.blueprintPath`, equals: `${OWN}/BP_${CAR}_Driver.BP_${CAR}_Driver`, label: 'now on a Blueprint of its own' },
    { path: `${R}.drive.speedKmh`, approximately: 70, tolerance: 0.01, label: 'driven at 70 km/h' },
    { path: `${R}.writtenBlueprints`, includes: `${OWN}/BP_${CAR}_Driver`, label: 'the new driver Blueprint written' },
    { path: `${R}.writtenBlueprints`, notIncludes: `${DIR}/BP_Driver`, label: 'the shared one not' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'VERIFY: the shared Blueprint still holds the first compile\'s 80 km/h', toolName: 'inspect', arguments: { action: 'get_property', objectPath: `${DIR}/BP_Driver.Default__BP_Driver_C`, propertyName: 'DriveSpeed' }, expected: 'success', assertions: [
    { path: `${R}.value`, approximately: 2222.2, tolerance: 0.1, label: '80 km/h in cm/s, untouched' }] },
  { scenario: 'RUN: the replaced driver drives the car at 70 km/h in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:ownDriverTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Setup: that test retired', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:ownDriverTest}' }, expected: 'success' },
  { scenario: 'Setup: the other actor on the shared Blueprint removed', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${CAR}_Shared` }, expected: 'success' },
  { scenario: 'Setup: and the first driver, so the car can take another', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${CAR}_Driver` }, expected: 'success' },
  { scenario: 'COMPILE: staggered tyres (a sharper front, a grippier rear), the front held to 0.9 g, graphs to 20 degrees, a driver of its own', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 2, speedKmh: 60, frontTyre: STAGGER.front, rearTyre: STAGGER.rear, graphMaxDeg: 20, limitG: 0.9, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Staggered`, keepPlayTest: true, driverName: `${CAR}_Staggered`, playTestSteer: [0.03, 0.06], playTestTolerancePct: 8 }, expected: 'success', timeoutMs: 300000, captureResult: [{ key: 'staggerTest', fromField: 'result.playTest.id' }, { key: 'staggerFront', fromField: 'result.writtenBlueprints.0' }], assertions: [
    { path: `${R}.tyres.graphMaxDeg`, equals: 20, label: 'the graphs written to 20 degrees' },
    { path: `${R}.tyres.front.B`, approximately: STAGGER.front.B, tolerance: 1e-6, label: 'the front tyre as given' },
    { path: `${R}.tyres.front.corneringStiffnessPerDeg`, approximately: STAGGER.front.B * STAGGER.front.C * STAGGER.front.D * Math.PI / 180, tolerance: 1e-4, label: 'its cornering stiffness, B C D per radian' },
    { path: `${R}.tyres.rear.D`, approximately: STAGGER.rear.D, tolerance: 1e-6, label: 'the rear\'s higher peak' },
    { path: `${R}.tuning.frontLimitG`, approximately: 0.9, tolerance: 0.002, label: 'the front axle held to 0.9 g' },
    { path: `${R}.tuning.rearLimitG`, approximately: 0.99, tolerance: 0.003, label: 'the rear holding out the 10% margin longer' },
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 2, tolerance: 0.02, label: '2 deg/g at 60 km/h on the graphs Chaos runs (21 points to 20 degrees)' },
    { path: `${R}.proof.speeds.0.firstToClip`, equals: 'front', label: 'the front reaches its grip first' },
    { path: `${R}.drive.driver`, equals: `${CAR}_Staggered`, label: 'the driver named' },
    { path: `${R}.drive.blueprintPath`, equals: `${OWN}/BP_${CAR}_Staggered.BP_${CAR}_Staggered`, label: 'on a driver Blueprint of its own' },
    { path: `${R}.drive.speedKmh`, approximately: 60, tolerance: 0.01, label: 'driven at 60 km/h' },
    { path: `${R}.drive.steps`, length: 2, label: 'the two held inputs given' },
    { path: `${R}.drive.steps.1.input`, approximately: 0.06, tolerance: 1e-6, label: 'in order' },
    { path: `${R}.drive.steps.1.steady`, equals: true, label: 'a steady turn predicted' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' },
    { path: `${R}.playTest.expect`, length: 2, label: 'one window per input' }] },
  { scenario: 'RUN: the staggered car, driven in the running game, holds each predicted turn within 8%', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:staggerTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: the staggered car to another balance, no tyre and no limitG given: it keeps both tyres and its grip', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 2.5, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Staggered` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.wheels.0.lateralSlipGraph`, equals: true, label: 'the front still on its tyre\'s graph' },
    { path: `${R}.wheels.3.lateralSlipGraph`, equals: true, label: 'and the rear' },
    { path: `${R}.wheels.0.wheelClassCreated`, equals: true, label: 'reshaped to the new balance' },
    { path: `${R}.tuning.frontLimitG`, approximately: 0.9, tolerance: 0.002, label: 'the front axle still at 0.9 g' },
    { path: `${R}.tuning.rearLimitG`, approximately: 0.99, tolerance: 0.003, label: 'the rear still 10% over it' },
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 2.5, tolerance: 0.02, label: '2.5 deg/g on the graphs Chaos runs' }] },
  { scenario: 'COMPILE: back to the first balance, the same way: the very wheels of the first compile', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 2, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Staggered` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.wheels.0.wheelClassCreated`, equals: false, label: 'the front wheels made then: tuned from the tyre, not from a graph already tuned' },
    { path: `${R}.wheels.2.wheelClassCreated`, equals: false, label: 'and the rear' },
    { path: `${R}.writtenBlueprints`, length: 0, label: 'nothing written' }] },
  { scenario: 'Setup: a colleague\'s note in the front wheel\'s graph, not saved', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: '${captured:staggerFront}', ops: [{ op: 'add_node', graph: 'EventGraph', kind: 'EdGraphNode_Comment', node: 'note', position: [400, 400] }] }, expected: 'success', assertions: [
    { path: `${R}.applied`, equals: 1, label: 'the note there' },
    { path: `${R}.saved`, equals: false, label: 'in memory only' }] },
  { scenario: 'COMPILE: the same balance again runs that wheel and leaves the note to its author', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR, understeerDegPerG: 2, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/Staggered` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.wheels.0.wheelClassCreated`, equals: false, label: 'the front wheel reused' },
    { path: `${R}.wheels.0.wheelClassUnsaved`, equals: true, label: 'with edits nobody saved, which the reply says' },
    { path: `${R}.wheels.2.wheelClassUnsaved`, equals: false, label: 'the rear as it is on disk' },
    { path: `${R}.writtenBlueprints`, length: 0, label: 'nothing written' }] },
  { scenario: 'VERIFY: the note is still unsaved', toolName: 'manage_asset', arguments: { action: 'diff_graph_ir', assetPath: '${captured:staggerFront}' }, expected: 'success', assertions: [
    { path: `${R}.against`, equals: 'its saved file', label: 'against the file' },
    { path: `${R}.identical`, equals: false, label: 'which does not hold it' }] },
  { scenario: 'Setup: the note taken back', toolName: 'manage_asset', arguments: { action: 'apply_graph_ir', assetPath: '${captured:staggerFront}', revertToSaved: true, save: true }, expected: 'success' },

  { scenario: 'Setup: a second car of the same Blueprint, 400 m to the side', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'blueprint', blueprintPath: `${DIR}/BP_Car`, actorName: CAR_B, location: { x: 0, y: -10000, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: the second car with the car mesh', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR_B, componentName: 'VehicleMesh', properties: { SkeletalMeshAsset: `${DIR}/SKM_Car.SKM_Car` } }, expected: 'success' },
  { scenario: 'Setup: the second car simulating', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR_B, componentName: 'VehicleMesh', propertyPath: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },
  { scenario: 'Setup: the second car on four wheels', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR_B, mass: 1200, wheelClassPath: `${DIR}/Wheels`, wheels: Object.keys(WHEELS).map(boneName => ({ boneName })) }, expected: 'success' },
  { scenario: 'ERROR: the second car borrowing the first car\'s driver Blueprint (its class defaults are that driver\'s schedule)', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR_B, understeerDegPerG: 1.5, speedKmh: 80, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedB`, keepPlayTest: true, driverBlueprintPath: `${OWN}/BP_${CAR}_Staggered` }, expected: 'error|BLUEPRINT_IN_USE' },
  { scenario: 'COMPILE: the second car at 80 km/h, on the default driver path: a driver and a Blueprint of its own', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR_B, understeerDegPerG: 1.5, speedKmh: 80, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedB`, keepPlayTest: true, playTestSteer: [0.03, 0.06] }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'carBTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 1.5, tolerance: 0.01, label: 'the gradient reached' },
    { path: `${R}.drive.driver`, equals: `${CAR_B}_Driver`, label: 'its own driver, <car>_Driver' },
    { path: `${R}.drive.blueprintPath`, equals: `${OWN}/BP_${CAR_B}_Driver.BP_${CAR_B}_Driver`, label: 'on a driver Blueprint of its own' },
    { path: `${R}.drive.speedKmh`, approximately: 80, tolerance: 0.01, label: 'driven at 80 km/h' },
    { path: `${R}.writtenBlueprints`, includes: `${OWN}/BP_${CAR_B}_Driver`, label: 'the driver Blueprint written' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: the first car\'s kept test, after the second car\'s compile, still drives the first car at its own 60 km/h', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:staggerTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'RUN: the second car\'s kept test', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:carBTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'ERROR: tuned wheel Blueprints asked into engine content, refused before anything is written', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR_B, understeerDegPerG: 2, speedKmh: 80, wheelClassPath: `/Engine/MCPTest_${ts}` }, expected: 'error|ENGINE_CONTENT' },
  { scenario: 'ERROR: tuned wheel Blueprints asked into a folder whose name holds "//", refused before anything there is looked up', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR_B, understeerDegPerG: 2, speedKmh: 80, wheelClassPath: `${DIR}//Tuned` }, expected: 'error|INVALID_PATH' },
  { scenario: 'Setup: the second car\'s driver removed, so a new one would be named after the car', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${CAR_B}_Driver` }, expected: 'success' },
  { scenario: 'Setup: the second car relabelled with a 1018-character name', toolName: 'control_actor', arguments: { action: 'rename', actorName: CAR_B, newName: CAR_B_LONG }, expected: 'success' },
  { scenario: 'ERROR: its driver\'s default name, <car>_Driver, past the 1023 characters a name holds, refused before anything is written', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: CAR_B_LONG, understeerDegPerG: 1.5, speedKmh: 80, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedB`, keepPlayTest: true }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'driverName', label: 'asking for a driver name' }] },
  { scenario: 'Setup: the second car\'s own label back', toolName: 'control_actor', arguments: { action: 'rename', actorName: CAR_B_LONG, newName: CAR_B }, expected: 'success' },
  { scenario: 'AUDIT: the second car keeps the wheels it had', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR_B, speedsKmh: [80] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.car.wheels.0.wheelClass`, includes: `${DIR}/TunedB/`, label: 'the front on its tuned wheels' },
    { path: `${R}.car.wheels.3.wheelClass`, includes: `${DIR}/TunedB/`, label: 'and the rear' }] },
  { scenario: 'Setup: the second car\'s body no longer simulates', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR_B, componentName: 'VehicleMesh', propertyPath: 'BodyInstance.bSimulatePhysics', value: false }, expected: 'success' },
  { scenario: 'Setup: Play again', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'AUDIT: in Play, a car whose body does not simulate answers, its loads from statics and why', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR_B, speedsKmh: [80] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.world`, equals: 'play', label: 'read in Play' },
    { path: `${R}.car.loads`, equals: 'statics', label: 'nothing measured' },
    { path: `${R}.loadsNotMeasured`, includes: 'does not simulate', label: 'because the body does not simulate' },
    { path: `${R}.wheelStates`, exists: false, label: 'and no wheel state read' }] },
  { scenario: 'Cleanup: stop Play again', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  { scenario: 'Setup: the second car\'s body simulating again', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR_B, componentName: 'VehicleMesh', propertyPath: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },
  { scenario: 'Setup: its last wheel setup without a bone, so Chaos makes no physics vehicle for it', toolName: 'inspect', arguments: { action: 'set_property', actorName: CAR_B, propertyName: 'VehicleMovementComp.WheelSetups[3].BoneName', value: 'None' }, expected: 'success' },
  { scenario: 'Setup: Play a third time', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'AUDIT: in Play, a car Chaos made no physics vehicle for answers, its loads from statics and why', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: CAR_B, speedsKmh: [80] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.world`, equals: 'play', label: 'read in Play' },
    { path: `${R}.car.loads`, equals: 'statics', label: 'nothing measured' },
    { path: `${R}.loadsNotMeasured`, includes: 'wheel states for the car\'s 4 wheels', label: 'because Chaos holds no wheel state for some wheel' },
    { path: `${R}.loadsNotMeasured`, includes: 'bone name', label: 'naming a missing bone among the reasons' },
    { path: `${R}.wheelStates`, exists: false, label: 'and no wheel state read' }] },
  { scenario: 'Cleanup: stop Play a third time', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  // A car Blueprint whose construction script adds its body and its wheeled movement: every rerun of it (a move in the
  // editor, the level opened again) makes both anew.
  { scenario: 'Setup: a car Blueprint built from its own parts', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_ScsCar', savePath: DIR, parentClass: '/Script/Engine.Pawn' }, expected: 'success' },
  { scenario: 'Setup: its body, the car mesh the Blueprint adds', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: SCS_BP, componentClass: 'SkeletalMeshComponent', componentName: 'Body', meshPath: `${DIR}/SKM_Car.SKM_Car` }, expected: 'success' },
  { scenario: 'Setup: the body made its root', toolName: 'manage_blueprint', arguments: { action: 'reparent_scs_component', blueprintPath: SCS_BP, componentName: 'Body', makeRoot: true }, expected: 'success', foldTwin: false },
  { scenario: 'Setup: its wheeled movement, which the Blueprint adds too', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: SCS_BP, componentClass: '/Script/ChaosVehicles.ChaosWheeledVehicleMovementComponent', componentName: 'Movement' }, expected: 'success' },
  { scenario: 'Setup: the Blueprint car placed, 250 m to the side of the first', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'blueprint', blueprintPath: SCS_BP, actorName: SCS_CAR, location: { x: 0, y: 55000, z: 100 } }, expected: 'success' },
  { scenario: 'Setup: the Blueprint car simulating', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: SCS_CAR, componentName: 'Body', propertyPath: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },
  { scenario: 'Setup: the Blueprint car on four wheels', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: SCS_CAR, mass: 1200, wheelClassPath: `${DIR}/Wheels`, wheels: Object.keys(WHEELS).map(boneName => ({ boneName })) }, expected: 'success' },
  // a skeletal mesh component's own collision preset is NoCollision: such a body is in no physics scene once Play begins
  { scenario: 'ERROR: the Blueprint car whose body collides without physics is no vehicle Chaos drives, refused with why', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: SCS_CAR, understeerDegPerG: 1.5, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedScs` }, expected: 'error|NOT_A_VEHICLE', assertions: [
    { path: 'structuredContent.message', includes: 'Vehicle or PhysicsActor', label: 'says which presets have physics' }] },
  { scenario: 'Setup: the Blueprint\'s body collides as a vehicle, the placed car taking it too', toolName: 'manage_blueprint', arguments: { action: 'set_scs_property', blueprintPath: SCS_BP, componentName: 'Body', propertyName: 'CollisionProfileName', propertyValue: 'Vehicle' }, expected: 'success' },
  { scenario: 'COMPILE: the Blueprint car at 60 km/h, with a driver and a kept Play test', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: SCS_CAR, understeerDegPerG: 1.5, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedScs`, keepPlayTest: true, playTestSteer: [0.03, 0.06] }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'scsTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.proof.speeds.0.understeerDegPerG`, approximately: 1.5, tolerance: 0.01, label: 'the gradient reached' },
    { path: `${R}.drive.driver`, equals: `${SCS_CAR}_Driver`, label: 'its own driver' },
    { path: `${R}.drive.blueprintPath`, equals: `${OWN}/BP_${SCS_CAR}_Driver.BP_${SCS_CAR}_Driver`, label: 'on a driver Blueprint of its own' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: the Blueprint car, driven in the running game, holds each predicted turn', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:scsTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Setup: the Blueprint car moved 2 m in the editor, its construction script making its body and movement anew', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: SCS_CAR, location: { x: 0, y: 55200, z: 100 } }, expected: 'success' },
  { scenario: 'AUDIT: the remade car keeps its tuned wheels', toolName: 'animation_physics', arguments: { action: 'audit_vehicle', actorName: SCS_CAR, speedsKmh: [60] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.car.wheels.0.wheelClass`, includes: `${DIR}/TunedScs/`, label: 'the front on its tuned wheels' },
    { path: `${R}.car.wheels.3.wheelClass`, includes: `${DIR}/TunedScs/`, label: 'and the rear' }] },
  { scenario: 'RUN: the kept test still drives the remade car, its driver reading the new body and movement when Play begins', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:scsTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },

  // The car moved into a sublevel, its driver left in the persistent level: the engine will not save a level whose actor
  // refers to an actor of another level, so the compile replaces the driver in the car's level.
  { scenario: 'Setup: a sublevel, always loaded', toolName: 'manage_level_structure', arguments: { action: 'create_sublevel', sublevelName: SUB, sublevelPath: DIR, streamingMethod: 'AlwaysLoaded', save: true }, expected: 'success' },
  { scenario: 'Setup: the Blueprint car moved into it, its driver left in the persistent level', toolName: 'manage_level', arguments: { action: 'move_actors_to_level', actorNames: [SCS_CAR], levelPath: `${DIR}/${SUB}` }, expected: 'success', assertions: [
    { path: `${R}.moved`, includes: SCS_CAR, label: 'the car moved, its label kept' }] },
  { scenario: 'COMPILE: the moved car with another driver Blueprint: the driver replaced in the car\'s level', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: SCS_CAR, understeerDegPerG: 1.5, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedScs`, keepPlayTest: true, playTestSteer: [0.03, 0.06], driverBlueprintPath: `${DIR}/BP_SubDriver` }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'subDriverTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.drive.driver`, equals: `${SCS_CAR}_Driver`, label: 'the car\'s driver, under its own name' },
    { path: `${R}.drive.blueprintPath`, equals: `${DIR}/BP_SubDriver.BP_SubDriver`, label: 'on the Blueprint named' },
    { path: `${R}.wheels.0.wheelClassCreated`, equals: false, label: 'the tuned wheels reused' },
    { path: `${R}.writtenBlueprints`, length: 1, label: 'only the driver Blueprint written: the wheels on disk are not written again' },
    { path: `${R}.writtenBlueprints`, includes: `${DIR}/BP_SubDriver`, label: 'that one' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' }] },
  { scenario: 'VERIFY: one driver, standing in the car\'s sublevel', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `${SCS_CAR}_Driver` }, expected: 'success', assertions: [
    { path: `${R}.actors`, length: 1, label: 'the old driver taken away, not left beside the new one' },
    { path: `${R}.actors.0.path`, includes: `/${SUB}.${SUB}:PersistentLevel.`, label: 'in the sublevel' },
    { path: `${R}.actors.0.class`, includes: 'BP_SubDriver', label: 'running the Blueprint named' }] },
  { scenario: 'UNDO: the compile taken back in one step', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [
    { path: `${R}.transaction`, equals: 'Compile Vehicle', label: 'the compile' }] },
  { scenario: 'VERIFY: the old driver back where it stood, in the persistent level', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `${SCS_CAR}_Driver` }, expected: 'success', assertions: [
    { path: `${R}.actors`, length: 1, label: 'one driver' },
    { path: `${R}.actors.0.path`, includes: `/${LEVEL}.${LEVEL}:PersistentLevel.`, label: 'in the persistent level' },
    { path: `${R}.actors.0.class`, includes: `BP_${SCS_CAR}_Driver`, label: 'on its own Blueprint' }] },
  { scenario: 'COMPILE: the moved car on its driver\'s own Blueprint: the driver standing in the persistent level replaced in the car\'s', toolName: 'animation_physics', arguments: { action: 'compile_vehicle', actorName: SCS_CAR, understeerDegPerG: 1.5, speedKmh: 60, staticLoadsN: '${captured:loads}', wheelClassPath: `${DIR}/TunedScs`, keepPlayTest: true, playTestSteer: [0.03, 0.06] }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'subTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.drive.driver`, equals: `${SCS_CAR}_Driver`, label: 'the car\'s driver, under its own name' },
    { path: `${R}.drive.blueprintPath`, equals: `${OWN}/BP_${SCS_CAR}_Driver.BP_${SCS_CAR}_Driver`, label: 'on its own Blueprint' }] },
  { scenario: 'VERIFY: the driver now stands in the car\'s sublevel', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `${SCS_CAR}_Driver` }, expected: 'success', assertions: [
    { path: `${R}.actors`, length: 1, label: 'one driver' },
    { path: `${R}.actors.0.path`, includes: `/${SUB}.${SUB}:PersistentLevel.`, label: 'in the sublevel' }] },
  { scenario: 'ACTION: the open level saves, no actor of it referring to one in the sublevel', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'RUN: the car in the sublevel, driven by the driver beside it', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:subTest}'] }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },

  { scenario: 'Cleanup: the second car\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:carBTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the second car\'s driver', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${CAR_B}_Driver` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the second car', toolName: 'control_actor', arguments: { action: 'delete', actorName: CAR_B }, expected: 'success|not found' },
  { scenario: 'Cleanup: the staggered car\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:staggerTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: its driver', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${CAR}_Staggered` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprint car\'s first test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:scsTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the undone compile\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:subDriverTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the sublevel compile\'s test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:subTest}' }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprint car\'s driver', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${SCS_CAR}_Driver` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprint car', toolName: 'control_actor', arguments: { action: 'delete', actorName: SCS_CAR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the sublevel', toolName: 'manage_level', arguments: { action: 'remove_sublevel', subLevelPath: `${DIR}/${SUB}`, discardUnsaved: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the car', toolName: 'control_actor', arguments: { action: 'delete', actorName: CAR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the body', toolName: 'control_actor', arguments: { action: 'delete', actorName: BODY }, expected: 'success|not found' },
  { scenario: 'Cleanup: the floor', toolName: 'control_actor', arguments: { action: 'delete', actorName: FLOOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the drivers\' own Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', path: OWN, force: true }, expected: 'success|not found' },
];

await runToolTests('vehicle-audit', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
