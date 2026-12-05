#!/usr/bin/env node
/**
 * A Chaos wheeled vehicle built from EngineWire's own tools: a box body baked to a static mesh, a skeleton with a root
 * and four wheel bones, the body skinned to it, a physics asset with a chassis box, and a WheeledVehiclePawn Blueprint
 * placed with that mesh simulating. configure_vehicle then gives each wheel a wheel Blueprint carrying its size, grip,
 * steering and drive (Chaos keeps those on the wheel class): the front axle steers, the rear drives and handbrakes, the
 * same wheel is reused, and an engine with no torque curve gets one (Chaos runs no engine without it). A wheel on a bone
 * the mesh lacks is refused, and a gearbox that could never change up (Chaos's own 4500/4500 rpm defaults) is fixed. In Play,
 * measure_racing_car drives it on a test pad above the level and reads back its grip, acceleration, braking, road load,
 * steering map and rear axle, then puts it back. Driving it round a racing line is shown by the live script beside the plan.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/VehicleTest_${ts}`;
const CAR = `Car_${ts}`;
const BODY = `CarBody_${ts}`;
const R = 'structuredContent.result';
const WHEELS = { WheelFL: [130, -85, -10], WheelFR: [130, 85, -10], WheelRL: [-130, -85, -10], WheelRR: [-130, 85, -10] };

const testCases = [
  { scenario: 'Setup: a box body', toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: 'box', name: BODY, location: { x: 0, y: 30000, z: 0 }, dimensions: { x: 400, y: 180, z: 60 } }, expected: 'success' },
  { scenario: 'Setup: baked to a static mesh', toolName: 'manage_geometry', arguments: { action: 'convert_to_static_mesh', actorName: BODY, outputPath: `${DIR}/SM_Body`, collision: 'box' }, expected: 'success' },
  { scenario: 'Setup: a skeleton', toolName: 'animation_physics', arguments: { action: 'create_skeleton', path: `${DIR}/SK_Car`, rootBoneName: 'Root' }, expected: 'success' },
  ...Object.entries(WHEELS).map(([bone, at]) => ({ scenario: `Setup: wheel bone ${bone}`, toolName: 'animation_physics', arguments: { action: 'edit_skeleton', edit: 'add_bone', skeletonPath: `${DIR}/SK_Car`, boneName: bone, parentBoneName: 'Root', location: at }, expected: 'success' })),
  { scenario: 'Setup: the body skinned to it', toolName: 'animation_physics', arguments: { action: 'skin_mesh_to_skeleton', staticMeshPath: `${DIR}/SM_Body`, skeletonPath: `${DIR}/SK_Car`, outputPath: `${DIR}/SKM_Car` }, expected: 'success' },
  { scenario: 'Setup: a physics asset', toolName: 'animation_physics', arguments: { action: 'edit_physics_asset', edit: 'create', skeletalMeshPath: `${DIR}/SKM_Car`, outputPath: `${DIR}/PA_Car`, assignToMesh: true, geomType: 'box' }, expected: 'success' },
  { scenario: 'Setup: its chassis box', toolName: 'animation_physics', arguments: { action: 'edit_physics_asset', edit: 'add_body', physicsAssetPath: `${DIR}/PA_Car`, boneName: 'Root', bodyType: 'box', width: 400, depth: 180, height: 60 }, expected: 'success' },
  { scenario: 'Setup: a vehicle pawn Blueprint', toolName: 'manage_blueprint', arguments: { action: 'create', name: 'BP_Car', savePath: DIR, parentClass: '/Script/ChaosVehicles.WheeledVehiclePawn' }, expected: 'success' },
  { scenario: 'Setup: placed', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'blueprint', blueprintPath: `${DIR}/BP_Car`, actorName: CAR, location: { x: 0, y: 30000, z: 300 } }, expected: 'success' },
  { scenario: 'Setup: with the car mesh', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR, componentName: 'VehicleMesh', properties: { SkeletalMeshAsset: `${DIR}/SKM_Car.SKM_Car` } }, expected: 'success' },
  { scenario: 'ACTION: a dotted propertyPath alone sets one property', toolName: 'inspect', arguments: { action: 'set_component_property', actorName: CAR, componentName: 'VehicleMesh', propertyPath: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },

  { scenario: 'CONFIG: wheels on wheel Blueprints, front steering, rear driving', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR, mass: 1200, wheelClassPath: `${DIR}/Wheels`, wheels: Object.keys(WHEELS).map(boneName => ({ boneName })) }, expected: 'success', assertions: [
    { path: `${R}.wheels`, length: 4, label: 'four wheels' },
    { path: `${R}.wheels.0.steering`, equals: true, label: 'the front steers' },
    { path: `${R}.wheels.0.drive`, equals: false, label: 'and does not drive' },
    { path: `${R}.wheels.0.wheelClass`, includes: `${DIR}/Wheels/BPW_R32_W20_G2_Steer40`, label: 'a steering wheel Blueprint named by its settings' },
    { path: `${R}.wheels.1.wheelClassCreated`, equals: false, label: 'the other front wheel reuses it' },
    { path: `${R}.wheels.2.drive`, equals: true, label: 'the rear drives' },
    { path: `${R}.wheels.2.handbrake`, equals: true, label: 'and handbrakes' },
    { path: `${R}.torqueCurve`, equals: 'default', label: 'an engine with no torque curve gets one' },
    { path: `${R}.gearboxFixed.changeUpRpm`, equals: 4050, label: 'the gearbox changes up below the red line' }] },
  { scenario: 'CONFIG: a given size, grip and roles make another wheel; the curve is kept', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR, wheelClassPath: `${DIR}/Wheels`, wheels: [{ boneName: 'WheelFL', radius: 36, friction: 3, steering: true, drive: true }, { boneName: 'WheelRR', radius: 36, friction: 3, drive: true }] }, expected: 'success', assertions: [
    { path: `${R}.wheels.0.wheelClass`, includes: 'BPW_R36_W20_G3_Steer40_Drive', label: 'all-wheel drive front wheel' },
    { path: `${R}.wheels.0.wheelClassCreated`, equals: true, label: 'made' },
    { path: `${R}.wheels.1.steering`, equals: false, label: 'a stated role is kept' },
    { path: `${R}.torqueCurve`, equals: 'kept', label: 'the curve already set is kept' }] },
  { scenario: 'ERROR: a wheel on a bone the mesh does not have', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR, wheels: [{ boneName: 'NoSuchBone' }] }, expected: 'error|INVALID_ARGUMENT' },

  { scenario: 'Setup: four wheels again, to drive', toolName: 'animation_physics', arguments: { action: 'configure_vehicle', actorName: CAR, wheelClassPath: `${DIR}/Wheels`, wheels: Object.keys(WHEELS).map(boneName => ({ boneName })) }, expected: 'success' },
  { scenario: 'ERROR: measuring outside Play', toolName: 'manage_ai', arguments: { action: 'measure_racing_car', actorName: CAR }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'MEASURE: the car driven on the test pad', toolName: 'manage_ai', arguments: { action: 'measure_racing_car', actorName: CAR, timeoutSeconds: 1200 }, expected: 'success', timeoutMs: 1300000, assertions: [
    { path: `${R}.car.gripG`, gte: 0.5, label: 'cornering grip held' },
    { path: `${R}.car.topSpeedKmh`, gte: 100, label: 'past first gear' },
    { path: `${R}.car.topSpeedReached`, equals: true, label: 'top speed reached on the pad' },
    { path: `${R}.car.brakeG`, gte: 0.5, label: 'braking' },
    { path: `${R}.car.steerInput`, equals: 'squared', label: 'Chaos squares the steering input' },
    { path: `${R}.car.rearAxleCm`, equals: -130, label: 'the rear axle from the wheel bones' },
    { path: `${R}.car.wheelbaseCm`, equals: 260, label: 'the wheelbase' },
    { path: `${R}.car.accel`, minLength: 5, label: 'acceleration at each speed' },
    { path: `${R}.car.coast`, minLength: 5, label: 'road load at each speed' },
    { path: `${R}.car.steer`, minLength: 5, label: 'a steering map' }] },
  { scenario: 'ERROR: measuring a pawn that is not a vehicle', toolName: 'manage_ai', arguments: { action: 'measure_racing_car', actorName: `NoCar_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  { scenario: 'Cleanup: the car', toolName: 'control_actor', arguments: { action: 'delete', actorName: CAR }, expected: 'success|not found' },
  { scenario: 'Cleanup: the body', toolName: 'control_actor', arguments: { action: 'delete', actorName: BODY }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

// The car is built with Geometry Script (a box body baked and skinned to the wheel bones); an engine whose Geometry
// Script lacks that refuses it (FEATURE_UNAVAILABLE), and everything built on the car is skipped with it.
const DEPENDS = {
  'Setup: baked to a static mesh': 'Setup: a box body',
  'Setup: the body skinned to it': 'Setup: baked to a static mesh',
  'Setup: a physics asset': 'Setup: the body skinned to it',
  'Setup: its chassis box': 'Setup: a physics asset',
  'Setup: with the car mesh': 'Setup: the body skinned to it',
  'CONFIG: wheels on wheel Blueprints, front steering, rear driving': 'Setup: with the car mesh',
  'CONFIG: a given size, grip and roles make another wheel; the curve is kept': 'Setup: with the car mesh',
  'ERROR: a wheel on a bone the mesh does not have': 'Setup: with the car mesh',
  'Setup: four wheels again, to drive': 'Setup: with the car mesh',
  'MEASURE: the car driven on the test pad': 'Setup: four wheels again, to drive',
};
for (const testCase of testCases) {
  if (DEPENDS[testCase.scenario]) testCase.dependsOn = DEPENDS[testCase.scenario];
}
for (const [scenario, on] of Object.entries(DEPENDS)) {
  if (!testCases.some((c) => c.scenario === scenario) || !testCases.some((c) => c.scenario === on)) throw new Error(`vehicle: no case "${scenario}" or "${on}"`);
}

await runToolTests('vehicle', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
