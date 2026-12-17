#!/usr/bin/env node
/**
 * audit_soil_sinkage and compile_soil_sinkage on a 10 m snow field built from EngineWire's own tools, in a level of its
 * own: a 400 kg crate on a 60 cm square plate and a 250 kg wheel (radius 40 cm, 30 cm wide) on US snow (Wong's
 * kc 4.37, kphi 196.72, n 1.6).
 *   The plate sinks 16.02 cm, the closed form (W / ((kc / b + kphi) A))^(1/n); the wheel 21.6 cm by the contact
 *   integral. A soil box 10% wide holds both inside the proof, with no sampled soil outside.
 *   Too shallow a soil is unbounded, a light body on stiff clay too stiff for a per-frame force: both refused.
 *   compile lays the heightfield, the bedrock and the director, and a Play test checks that in the running game each
 *   body comes to rest inside its proven sinkage and the rut under it is as deep; rebuilt on the one soil, the crate
 *   rests within 0.1 cm of the closed form. The field's ground blocks as a dynamic object (BlockAllDynamic): each body
 *   passes through it by a joint of its own, not by ignoring a collision channel. Compiling during Play is refused.
 *   A slush patch beside it, its compile pointed at the snow field's director Blueprint, is refused BLUEPRINT_IN_USE and
 *   leaves its crate Static with its own collision; compiled with its own Blueprint, the Static lamp attached on the crate
 *   is carried to Movable with it and listed, and undo puts the crate and the lamp back.
 *   Rebuilt on coarser cells into the same Blueprint and undone, the level holds the Swedish build while the Blueprint
 *   holds the coarse one: the director sees the two differ and does nothing, so the coarse build's Play test fails.
 *   Recompiled into another director Blueprint, the snow field's director is replaced, not joined by a second one under
 *   the same label: one director answers to it and the crate rests at its proven sinkage again. A second soil over the
 *   snow field's crate under another actorName is refused BODY_IN_USE, naming the director that holds it up.
 *   In a loading bay of its own, a 3 t pallet on 1 m^2 of Swedish snow known only to 60% has a soil in its box 7.8 s
 *   slow to settle (an independent run of the director's tick): its Play test holds 13 s and passes; at 70% and 4 t a
 *   corner takes 44.6 s, too slow for a Play test, refused SOIL_TOO_SLOW. A soil measured at n = 3 reports no Bekker
 *   closed form (its 3 - n divides). One crate listed twice is refused INVALID_ARGUMENT.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/SoilSinkage_${ts}`;
const GROUND = `SoilField_${ts}`, CRATE = `SoilCrate_${ts}`, WHEEL = `SoilWheel_${ts}`, PREFIX = `Soil_${ts}`;
const SLUSH_CRATE = `SoilCrate2_${ts}`, SLUSH = `Slush_${ts}`, PALLET = `SoilPallet_${ts}`, BAY = `SoilBay_${ts}`, LEVEL = `SoilSinkage_${ts}`;
const LAMP = `SoilLamp_${ts}`, OTHER = `SoilOther_${ts}`;
const MESH = 'StaticMeshComponent0';
const prop = (actorName, propertyName) => ({ toolName: 'control_actor', arguments: { action: 'get_component_property', actorName, componentName: MESH, propertyName }, expected: 'success' });
const R = 'structuredContent.result';
const spawn = (name, classPath, location, scale, extra = {}) => ({ scenario: `Setup: ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath, actorName: name, location, scale, ...extra }, options: { generateTest: false }, expected: 'success' });
const BODIES = [{ actorName: CRATE, massKg: 400 }, { actorName: WHEEL, shape: 'wheel', massKg: 250 }];
const SOIL = { ground: GROUND, bodies: BODIES, soil: 'snow_us' };
// Wong's Swedish snow (snow_sweden), a snow given by its own moduli: the plate sinks (W / ((kc / b + kphi) A))^(1/n) = 24.27 cm.
const SWEDISH = { soil: 'snow_us', kc: 10.55, kphi: 66.08, n: 1.44 };

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: LEVEL, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  spawn(GROUND, '/Engine/BasicShapes/Cube', { x: 0, y: 0, z: -50 }, [10, 10, 1]),
  { scenario: 'Setup: the field blocks as a dynamic object, not a static one', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: GROUND, componentName: MESH, properties: { CollisionProfileName: 'BlockAllDynamic' } }, options: { generateTest: false }, expected: 'success' },
  spawn(CRATE, '/Engine/BasicShapes/Cube', { x: -200, y: 0, z: 10 }, [0.6, 0.6, 0.2]),
  spawn(WHEEL, '/Engine/BasicShapes/Cylinder', { x: 200, y: 0, z: 40 }, [0.8, 0.8, 0.3], { rotation: { pitch: 0, yaw: 0, roll: 90 } }),
  spawn(SLUSH_CRATE, '/Engine/BasicShapes/Cube', { x: 0, y: 250, z: 10 }, [0.6, 0.6, 0.2]),
  { scenario: 'Setup: the slush crate a Static prop with its own collision', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: SLUSH_CRATE, componentName: MESH, properties: { Mobility: 'Static', CollisionProfileName: 'BlockAll' } }, options: { generateTest: false }, expected: 'success' },
  spawn(LAMP, '/Engine/BasicShapes/Cube', { x: 0, y: 250, z: 40 }, [0.1, 0.1, 0.1]),
  { scenario: 'Setup: the lamp a Static prop', toolName: 'control_actor', arguments: { action: 'set_component_properties', actorName: LAMP, componentName: MESH, properties: { Mobility: 'Static' } }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'Setup: the lamp attached on the slush crate', toolName: 'control_actor', arguments: { action: 'attach', childActor: LAMP, parentActor: SLUSH_CRATE }, options: { generateTest: false }, expected: 'success' },
  spawn(BAY, '/Engine/BasicShapes/Cube', { x: 2000, y: 0, z: -50 }, [3, 3, 1]),
  spawn(PALLET, '/Engine/BasicShapes/Cube', { x: 2000, y: 0, z: 15 }, [1, 1, 0.3]),
  { scenario: 'Setup: the player starts off the field', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: `SoilStart_${ts}`, location: { x: 0, y: 2000, z: 200 } }, options: { generateTest: false }, expected: 'success' },

  { scenario: 'AUDIT: one soil, the plate at its closed form', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ...SOIL }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.settlesInGame`, equals: true, label: 'settles' },
    { path: `${R}.heightfield.nx`, equals: 40, label: '40 cells across' },
    { path: `${R}.bodies.0.shape`, equals: 'plate', label: 'the crate a plate' },
    { path: `${R}.bodies.0.sinkageCm.0`, gte: 16.0, label: 'plate at least 16.00 cm' },
    { path: `${R}.bodies.0.sinkageCm.1`, lte: 16.04, label: 'plate at most 16.04 cm' },
    { path: `${R}.bodies.1.shape`, equals: 'wheel', label: 'the wheel' },
    { path: `${R}.bodies.1.radiusCm`, equals: 40, label: 'radius 40' },
    { path: `${R}.bodies.1.widthCm`, equals: 30, label: 'width 30' },
    { path: `${R}.bodies.1.nominalCm`, gte: 21.4, label: 'wheel about 21.6 cm' },
    { path: `${R}.bodies.1.nominalCm`, lte: 21.9, label: 'wheel about 21.6 cm (above)' },
    { path: `${R}.changedAssets`, exists: false, label: 'nothing written' }] },
  { scenario: 'AUDIT: a soil box 10% wide', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ...SOIL, soilSpread: 0.1, samples: 200 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.bodies.0.samplesOutside`, equals: 0, label: 'plate: no soil outside' },
    { path: `${R}.bodies.1.samplesOutside`, equals: 0, label: 'wheel: no soil outside' },
    { path: `${R}.bodies.0.sinkageCm.0`, lte: 12.3, label: 'the plate range opens below' },
    { path: `${R}.bodies.0.sinkageCm.1`, gte: 20.0, label: 'and above' }] },
  { scenario: 'AUDIT: 5 cm of snow cannot carry them', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ...SOIL, depthCm: 5 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'unbounded', label: 'unbounded' },
    { path: `${R}.bodies.0.bounded`, equals: false, label: 'the plate sinks through' }] },
  { scenario: 'AUDIT: a measured soil given by its Bekker moduli (Wong\'s Swedish snow)', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ground: GROUND, bodies: BODIES, ...SWEDISH }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.soil.name`, equals: 'snow_us with kc, kphi, n given', label: 'the name says the moduli are given' },
    { path: `${R}.soil.kc.0`, equals: 10.55, label: 'kc as given' },
    { path: `${R}.soil.kphi.1`, equals: 66.08, label: 'kphi as given' },
    { path: `${R}.soil.n.0`, equals: 1.44, label: 'n as given' },
    { path: `${R}.bodies.0.sinkageCm.0`, gte: 24.22, label: 'plate at its closed form, 24.27 cm (below)' },
    { path: `${R}.bodies.0.sinkageCm.1`, lte: 24.32, label: 'plate at its closed form (above)' }] },
  { scenario: 'AUDIT: a measured soil known only within a range of each modulus', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ground: GROUND, bodies: BODIES, kc: [9.5, 11.6], kphi: [60, 72], n: [1.4, 1.48], samples: 200 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven over the whole box' },
    { path: `${R}.soil.name`, equals: 'given', label: 'no named soil used' },
    { path: `${R}.soil.n.1`, equals: 1.48, label: 'the range as given' },
    { path: `${R}.bodies.0.samplesOutside`, equals: 0, label: 'no sampled soil outside the proof' },
    { path: `${R}.bodies.0.sinkageCm.0`, lte: 24.27, label: 'the range holds the nominal soil (below)' },
    { path: `${R}.bodies.0.sinkageCm.1`, gte: 24.27, label: 'the range holds the nominal soil (above)' }] },
  { scenario: 'ERROR: compile on too shallow a soil', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ...SOIL, depthCm: 5 }, expected: 'error|SOIL_UNBOUNDED' },
  { scenario: 'ERROR: a light crate on lean clay rings', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: GROUND, bodies: [{ actorName: CRATE, massKg: 20 }], soil: 'lean_clay' }, expected: 'error|SOIL_TOO_STIFF' },
  { scenario: 'ERROR: an unknown soil', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ...SOIL, soil: 'moon_dust' }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'AUDIT: a soil measured at n = 3, the top of Bekker\'s range, gives no closed form for the wheel', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ground: GROUND, bodies: BODIES, kc: 30, kphi: 1500, n: 3 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.bodies.1.shape`, equals: 'wheel', label: 'the wheel' },
    { path: `${R}.bodies.1.bekkerRollingCm`, exists: false, label: 'no closed form where 3 - n is 0 (never inf)' },
    { path: `${R}.bodies.1.nominalCm`, gte: 23.3, label: 'the wheel rests about 23.8 cm down by the contact integral' },
    { path: `${R}.bodies.1.nominalCm`, lte: 24.3, label: 'the wheel rests about 23.8 cm down (above)' }] },
  { scenario: 'AUDIT: a 3 t pallet in Swedish snow known to 60% settles slower than a fixed 6 s hold', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ground: BAY, bodies: [{ actorName: PALLET, massKg: 3000 }], soil: 'snow_sweden', soilSpread: 0.6, depthCm: 300 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.settlesInGame`, equals: true, label: 'it settles in game' },
    { path: `${R}.bodies.0.settleSeconds`, gte: 7.7, label: 'the slowest soil in 7.8 s, the independent run (below)' },
    { path: `${R}.bodies.0.settleSeconds`, lte: 7.9, label: 'the slowest soil in 7.8 s (above)' }] },
  { scenario: 'AUDIT: a 4 t pallet in Swedish snow known to 70% settles too slowly for any Play test', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ground: BAY, bodies: [{ actorName: PALLET, massKg: 4000 }], soil: 'snow_sweden', soilSpread: 0.7, depthCm: 600 }, expected: 'success', assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.settlesInGame`, equals: false, label: 'not settled within 39.3 s' },
    { path: `${R}.bodies.0.settleSeconds`, exists: false, label: 'no settling time' }] },
  { scenario: 'ERROR: compiling the 4 t pallet', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: BAY, bodies: [{ actorName: PALLET, massKg: 4000 }], soil: 'snow_sweden', soilSpread: 0.7, depthCm: 600, actorName: `Pallet_${ts}`, soilFolder: `${DIR}/Soil` }, expected: 'error|SOIL_TOO_SLOW' },
  { scenario: 'ERROR: a body that is not there', toolName: 'animation_physics', arguments: { action: 'audit_soil_sinkage', ground: GROUND, bodies: [{ actorName: `Nobody_${ts}` }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: one crate listed twice would be pushed twice', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: GROUND, bodies: [{ actorName: CRATE, massKg: 400 }, { actorName: CRATE, massKg: 400 }], soil: 'snow_us', actorName: `Twice_${ts}`, soilFolder: `${DIR}/Soil` }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'listed twice', label: 'says the crate is listed twice' }] },

  { scenario: 'COMPILE: the snow field, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ...SOIL, soilSpread: 0.1, blueprintPath: `${DIR}/BP_SoilDirector`, actorName: PREFIX, soilFolder: `${DIR}/Soil`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'soilTest', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.director`, equals: `${PREFIX}_Director`, label: 'the director placed' },
    { path: `${R}.cellsActor`, equals: `${PREFIX}_Cells`, label: 'the heightfield placed' },
    { path: `${R}.undo.undoable`, equals: true, label: 'the level\'s edits are one undo step' },
    { path: `${R}.bodies.0.before.simulatePhysics`, equals: false, label: 'the crate did not simulate before' },
    { path: `${R}.playTest.holdSeconds`, equals: 6, label: 'held 6 s: every soil settles within about a second' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: in the running game each body rests at its proven sinkage', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:soilTest}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: one soil, rebuilt in place', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ...SOIL, blueprintPath: `${DIR}/BP_SoilDirector`, actorName: PREFIX, soilFolder: `${DIR}/Soil`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'soilTight', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.bodies.0.sinkageCm.1`, lte: 16.04, label: 'the plate proven to 0.04 cm' }] },
  { scenario: 'RUN: the crate rests at the closed form', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:soilTight}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'COMPILE: rebuilt on Swedish snow given by its moduli', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: GROUND, bodies: BODIES, ...SWEDISH, blueprintPath: `${DIR}/BP_SoilDirector`, actorName: PREFIX, soilFolder: `${DIR}/Soil`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'soilModuli', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.verdict`, equals: 'proven', label: 'proven' },
    { path: `${R}.bodies.0.sinkageCm.1`, lte: 24.32, label: 'the plate proven at its closed form' }] },
  { scenario: 'RUN: the crate rests deeper in the softer snow, at the closed form', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:soilModuli}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  // The director Blueprint is saved before the level's undo step: undone, the level holds the Swedish build again while the
  // class holds the coarse one. The director sees its level holds another build and does nothing, so the coarse
  // compile's Play test fails rather than the coarse grid running over the Swedish cells.
  { scenario: 'COMPILE: the snow field rebuilt on coarser cells into the same Blueprint', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ...SOIL, cellCm: 50, blueprintPath: `${DIR}/BP_SoilDirector`, actorName: PREFIX, soilFolder: `${DIR}/Soil`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'soilCoarse', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.director`, equals: `${PREFIX}_Director`, label: 'the same director' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' }] },
  { scenario: 'UNDO: the coarse rebuild taken back in the level', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [
    { path: `${R}.transaction`, equals: 'Compile Soil Sinkage', label: 'the compile\'s step' }] },
  { scenario: 'RUN: undone, the director refuses the coarse build over the Swedish cells and holds nothing up', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:soilCoarse}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'fail', label: 'the coarse build does not run' }] },
  { scenario: 'ERROR: a slush patch compiled into the snow field\'s director Blueprint', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: GROUND, bodies: [{ actorName: SLUSH_CRATE, massKg: 400 }], soil: 'snow_us', blueprintPath: `${DIR}/BP_SoilDirector`, actorName: SLUSH, soilFolder: `${DIR}/Soil` }, expected: 'error|BLUEPRINT_IN_USE', assertions: [
    { path: 'structuredContent.message', includes: `${PREFIX}_Director`, label: 'names the director the class serves' }] },
  { scenario: 'VERIFY: the refused compile left the slush crate its own collision', ...prop(SLUSH_CRATE, 'BodyInstance.CollisionProfileName'), assertions: [
    { path: `${R}.data.value`, equals: 'BlockAll', label: 'its own profile' }] },
  { scenario: 'VERIFY: the refused compile left the slush crate Static', ...prop(SLUSH_CRATE, 'Mobility'), assertions: [
    { path: `${R}.data.value`, includes: 'Static', label: 'still Static' }] },
  { scenario: 'VERIFY: the refused compile left the slush crate not simulating', ...prop(SLUSH_CRATE, 'BodyInstance.bSimulatePhysics'), assertions: [
    { path: `${R}.data.value`, equals: false, label: 'not simulating' }] },
  { scenario: 'ERROR: the refused compile laid no slush', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${SLUSH}_Cells` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'COMPILE: the slush patch with a director Blueprint of its own', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: GROUND, bodies: [{ actorName: SLUSH_CRATE, massKg: 400 }], soil: 'snow_us', actorName: SLUSH, soilFolder: `${DIR}/Soil` }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.blueprintPath`, equals: `/Game/Soil/${LEVEL}/BP_${SLUSH}_Director.BP_${SLUSH}_Director`, label: 'a Blueprint of the slush\'s own' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' },
    { path: `${R}.bodies.0.before.mobility`, equals: 'Static', label: 'the crate was Static' },
    { path: `${R}.bodies.0.before.collisionProfile`, equals: 'BlockAll', label: 'with its own profile' },
    { path: `${R}.bodies.0.before.simulatePhysics`, equals: false, label: 'and did not simulate' },
    { path: `${R}.bodies.0.before.attached.0.actor`, equals: LAMP, label: 'the lamp on it was made Movable with it' },
    { path: `${R}.bodies.0.before.attached.0.mobility`, equals: 'Static', label: 'the lamp was Static' }] },
  { scenario: 'VERIFY: the slush crate now simulates', ...prop(SLUSH_CRATE, 'BodyInstance.bSimulatePhysics'), assertions: [
    { path: `${R}.data.value`, equals: true, label: 'simulating' }] },
  { scenario: 'VERIFY: the lamp on the slush crate is Movable with it', ...prop(LAMP, 'Mobility'), assertions: [
    { path: `${R}.data.value`, includes: 'Movable', label: 'Movable' }] },
  { scenario: 'UNDO: one undo takes the slush patch back', toolName: 'control_editor', arguments: { action: 'undo' }, expected: 'success', assertions: [
    { path: `${R}.transaction`, equals: 'Compile Soil Sinkage', label: 'the compile\'s step' }] },
  { scenario: 'VERIFY: undo gave the slush crate its own collision back', ...prop(SLUSH_CRATE, 'BodyInstance.CollisionProfileName'), assertions: [
    { path: `${R}.data.value`, equals: 'BlockAll', label: 'its own profile' }] },
  { scenario: 'VERIFY: undo made the slush crate Static again', ...prop(SLUSH_CRATE, 'Mobility'), assertions: [
    { path: `${R}.data.value`, includes: 'Static', label: 'Static' }] },
  { scenario: 'VERIFY: undo stopped the slush crate simulating', ...prop(SLUSH_CRATE, 'BodyInstance.bSimulatePhysics'), assertions: [
    { path: `${R}.data.value`, equals: false, label: 'not simulating' }] },
  { scenario: 'VERIFY: undo made the lamp on the slush crate Static again', ...prop(LAMP, 'Mobility'), assertions: [
    { path: `${R}.data.value`, includes: 'Static', label: 'Static' }] },
  { scenario: 'ERROR: undo took the slush\'s director away', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${SLUSH}_Director` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'COMPILE: the snow field recompiled into another director Blueprint, with a Play test', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ...SOIL, blueprintPath: `${DIR}/BP_SoilDirectorMoved`, actorName: PREFIX, soilFolder: `${DIR}/Soil`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'soilMoved', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.blueprintPath`, equals: `${DIR}/BP_SoilDirectorMoved.BP_SoilDirectorMoved`, label: 'the Blueprint named' },
    { path: `${R}.director`, equals: `${PREFIX}_Director`, label: 'under the same label' },
    { path: `${R}.undo.undoable`, equals: true, label: 'one undo step' }] },
  { scenario: 'VERIFY: one director answers to the label, running the new Blueprint', toolName: 'control_actor', arguments: { action: 'find_by_name', name: `${PREFIX}_Director` }, expected: 'success', assertions: [
    { path: `${R}.actors`, length: 1, label: 'the old director was taken away, not left beside the new one' },
    { path: `${R}.actors.0.class`, includes: 'BP_SoilDirectorMoved', label: 'the one left runs the Blueprint named' }] },
  { scenario: 'RUN: one director pushes the crate, which rests at its proven sinkage', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:soilMoved}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'ERROR: a second soil over the snow field\'s crate, under another actorName', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: GROUND, bodies: [{ actorName: CRATE, massKg: 400 }], soil: 'snow_us', actorName: OTHER, soilFolder: `${DIR}/Soil` }, expected: 'error|BODY_IN_USE', assertions: [
    { path: 'structuredContent.message', includes: `${PREFIX}_Director`, label: 'names the director that holds the crate up' }] },
  { scenario: 'ERROR: the refused second soil placed no director', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: `${OTHER}_Director` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'COMPILE: the 3 t pallet, its Play test held for its slowest soil', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ground: BAY, bodies: [{ actorName: PALLET, massKg: 3000 }], soil: 'snow_sweden', soilSpread: 0.6, depthCm: 300, actorName: `Pallet_${ts}`, soilFolder: `${DIR}/Soil`, keepPlayTest: true }, expected: 'success', timeoutMs: 900000, captureResult: { key: 'soilPallet', fromField: 'result.playTest.id' }, assertions: [
    { path: `${R}.playTest.holdSeconds`, equals: 13, label: 'held 1.5 x 7.8 s + 1 s, past the old fixed 6 s' },
    { path: `${R}.playTest.kept`, equals: true, label: 'Play test kept' }] },
  { scenario: 'RUN: whichever soil the game draws, the pallet rests in its proven sinkage by the hold', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:soilPallet}'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.results.0.verdict`, equals: 'pass', label: 'pass' }] },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success' },
  { scenario: 'ERROR: compiling during Play', toolName: 'animation_physics', arguments: { action: 'compile_soil_sinkage', ...SOIL }, expected: 'error|EDITOR_STATE_MISMATCH|PIE_ACTIVE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  ...['soilTest', 'soilTight', 'soilModuli', 'soilCoarse', 'soilMoved', 'soilPallet'].map(key => ({ scenario: `Cleanup: the kept test ${key}`, toolName: 'control_editor', arguments: { action: 'delete_play_test', id: `${'$'}{captured:${key}}` }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the soil', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'EngineWire physics soil' }, expected: 'success|not found' },
  ...[GROUND, CRATE, WHEEL, LAMP, SLUSH_CRATE, BAY, PALLET, `SoilStart_${ts}`].map(name => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the directors\' own Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', path: `/Game/Soil/${LEVEL}`, force: true }, expected: 'success|not found' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('soil-sinkage', testCases, { absentOn: ['FEATURE_UNAVAILABLE'] });
