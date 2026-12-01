#!/usr/bin/env node
/**
 * Lag compensation integration tests: a replicated physics cube set to Resimulation with Physics Prediction off has
 * no history to rewind to; a character trusted with its position takes authority from the server; a history sized
 * below the round trip is too short. configure_lag_compensation turns prediction on with async physics, sizes the
 * history for the round trip, aligns the physics replication modes, gives the server authority back and saves a
 * Blueprint's mode; with history capture on, a running Play keeps the history the settings ask for, and a longer one
 * asked for mid-Play is reported as not running. The client's input delivery is model checked under the round trip:
 * steady, every input reaches the server in time; three packets lost in a row leave a hole whose correction comes from
 * past the history, and four inputs per packet cover the losses.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/LagCompTest_${ts}`;
const BP = `${DIR}/BP_LagCrate`;
const BALL = `LagBall_${ts}`;
const HERO = `LagHero_${ts}`;
const R = 'structuredContent.result';
const lag = (scenario, action, args, assertions, expected = 'success', extra = {}) => ({ scenario, toolName: 'manage_networking', arguments: { action, ...args }, expected, assertions, ...extra });

const testCases = [
  lag('Setup: prediction and async physics off', 'configure_lag_compensation', { prediction: false, asyncPhysics: false, historyCapture: false, fixedStepMs: 20, maxLatencyMs: 1000, paths: [] }, [
    { path: `${R}.physicsPrediction`, equals: false, label: 'prediction off' },
    { path: `${R}.historyFrames`, equals: 50, label: '1000 ms in 20 ms steps' }]),
  { scenario: 'Setup: a cube', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: BALL, location: { x: 0, y: 0, z: 300 } }, expected: 'success' },
  { scenario: 'Setup: it simulates physics', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: BALL, componentName: 'StaticMeshComponent0', propertyName: 'BodyInstance.bSimulatePhysics', value: true }, expected: 'success' },
  { scenario: 'Setup: it replicates its movement', toolName: 'control_actor', arguments: { action: 'set_blueprint_variables', actorName: BALL, variables: { bReplicates: true, bReplicateMovement: true } }, expected: 'success' },
  lag('CREATE: the cube resimulates', 'configure_lag_compensation', { prediction: false, replicationMode: 'resimulation', actors: [BALL], paths: [] }, [
    { path: `${R}.changed`, includesObject: { setting: `${BALL}.PhysicsReplicationMode`, from: 'default', to: 'resimulation' }, label: 'the mode set' }]),
  lag('VERIFY: Resimulation with prediction off has no history', 'verify_lag_compensation', { paths: [] }, [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems`, includesObject: { check: 'resimulation_without_prediction', count: 1 }, label: 'resimulation_without_prediction' },
    { path: `${R}.physicsActors`, includesObject: { actor: BALL, mode: 'resimulation', pawn: false }, label: 'the cube read' },
    { path: `${R}.notes`, includesObject: { check: 'prediction_off' }, label: 'prediction_off' }]),
  { scenario: 'Setup: a character', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.Character', actorName: HERO, location: { x: 400, y: 0, z: 200 } }, expected: 'success' },
  { scenario: 'Setup: the server takes its word for its position', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: HERO, componentName: 'CharMoveComp', propertyName: 'bServerAcceptClientAuthoritativePosition', value: true }, expected: 'success' },
  lag('VERIFY: a client trusted with its movement', 'verify_lag_compensation', { paths: [] }, [
    { path: `${R}.problems`, includesObject: { check: 'client_authoritative_movement' }, label: 'client_authoritative_movement' },
    { path: `${R}.characters`, gte: 1, label: 'the character counted' }]),
  lag('CREATE: prediction on with a 100 ms history', 'configure_lag_compensation', { prediction: true, maxLatencyMs: 100, paths: [] }, [
    { path: `${R}.physicsPrediction`, equals: true, label: 'prediction on' },
    { path: `${R}.asyncPhysics`, equals: true, label: 'async physics follows it' },
    { path: `${R}.historyFrames`, equals: 5, label: '100 ms in 20 ms steps' },
    { path: `${R}.changed`, includesObject: { setting: 'bTickPhysicsAsync', from: 'false', to: 'true' }, label: 'async turned on' }]),
  lag('VERIFY: 100 ms of history for a 250 ms round trip', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250 }, [
    { path: `${R}.problems`, includesObject: { check: 'history_too_short' }, label: 'history_too_short' }]),
  lag('CREATE: sized for the round trip, the server the authority', 'configure_lag_compensation', { targetLatencyMs: 250, serverAuthority: true, paths: [] }, [
    { path: `${R}.maxLatencyMs`, equals: 250, label: 'raised to the round trip' },
    { path: `${R}.historyFrames`, equals: 13, label: '250 ms in 20 ms steps' },
    { path: `${R}.changed`, includesObject: { setting: `${HERO}.bServerAcceptClientAuthoritativePosition`, to: 'false' }, label: 'the character no longer trusted' },
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' }]),
  lag('CREATE: every physics actor on one mode', 'configure_lag_compensation', { replicationMode: 'predictive_interpolation', paths: [] }, [
    { path: `${R}.physicsActors`, includesObject: { actor: BALL, mode: 'predictive_interpolation' }, label: 'the unnamed cube aligned' }]),
  { scenario: 'Setup: a Blueprint actor', toolName: 'manage_blueprint', arguments: { action: 'create_blueprint', name: 'BP_LagCrate', savePath: DIR, parentClass: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: input scaling off (engines that have it)', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.DynamicInputReplicationScaling.Enabled', value: '0' }, expected: 'success' },
  { scenario: 'Setup: buffer scaling off (engines that have it)', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.DynamicInputBufferScaling.Enabled', value: '0' }, expected: 'success' },
  { scenario: 'Setup: one redundant input, two in each packet', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.RedundantInputs', value: '1' }, expected: 'success' },
  lag('VERIFY: a steady 250 ms round trip leaves the server every input', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250 }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.inputDelivery.exhaustive`, equals: true, label: 'searched to the end' },
    { path: `${R}.inputDelivery.inputsPerPacket`, equals: 2, label: 'the redundant input and the newest' },
    { path: `${R}.inputDelivery.dynamicInputs`, equals: false, label: 'not scaled' },
    { path: `${R}.inputDelivery.bufferTicks`, equals: 5, label: '90 ms of buffer in 20 ms ticks' },
    { path: `${R}.inputDelivery.delayTicksMax`, equals: 7, label: '125 ms one way' },
    { path: `${R}.inputDelivery.inputHole`, equals: false, label: 'no hole' }]),
  lag('VERIFY: three packets lost in a row leave a hole, corrected from past the history', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250, jitterMs: 20, lossBurst: 3, inOrder: true }, [
    { path: `${R}.problems`, includesObject: { check: 'input_hole' }, label: 'input_hole' },
    { path: `${R}.problems`, includesObject: { check: 'rewind_past_history' }, label: 'rewind_past_history' },
    { path: `${R}.inputDelivery.inOrder`, equals: true, label: 'in order' },
    { path: `${R}.inputDelivery.holeSchedule`, minLength: 4, label: 'the shortest schedule' },
    { path: `${R}.inputDelivery.holeSchedule.1`, includes: 'lost', label: 'starting with a loss' },
    { path: `${R}.inputDelivery.pastHistorySchedule`, minLength: 5, label: 'and its correction' }]),
  // One actor sends more: a network physics settings data asset overriding RedundantInputs to 3 (from 5.7; before, the
  // settings are on the component itself), on a settings component on the cube. The project still leaves a hole; the cube does not.
  { scenario: 'Setup: network physics settings that send four inputs', toolName: 'manage_asset', arguments: { action: 'create_data_asset', assetPath: `${DIR}/DA_LagNet`, dataAssetClass: '/Script/Engine.NetworkPhysicsSettingsDataAsset' }, expected: 'success', captureResult: { key: 'netSettings', fromField: 'result.objectPath' } },
  { scenario: 'Setup: they override the redundant inputs', toolName: 'inspect', arguments: { action: 'set_property', objectPath: '${captured:netSettings}', properties: { 'Settings.NetworkPhysicsComponentSettings.bOverrideRedundantInputs': true, 'Settings.NetworkPhysicsComponentSettings.RedundantInputs': 3 } }, expected: 'success', dependsOn: 'Setup: network physics settings that send four inputs' },
  { scenario: 'Setup: the 16-bit count reads back', toolName: 'inspect', arguments: { action: 'get_property', objectPath: '${captured:netSettings}', propertyName: 'Settings.NetworkPhysicsComponentSettings.RedundantInputs' }, expected: 'success', assertions: [{ path: `${R}.value`, equals: 3, label: 'three' }], dependsOn: 'Setup: they override the redundant inputs' },
  { scenario: 'Setup: the cube gets a settings component', toolName: 'control_actor', arguments: { action: 'add_component', actorName: BALL, componentType: '/Script/Engine.NetworkPhysicsSettingsComponent', componentName: 'NetSettings' }, expected: 'success', dependsOn: 'Setup: they override the redundant inputs' },
  { scenario: 'Setup: it uses those settings', toolName: 'control_actor', arguments: { action: 'set_component_property', actorName: BALL, componentName: 'NetSettings', propertyName: 'SettingsDataAsset', value: '${captured:netSettings}' }, expected: 'success', dependsOn: 'Setup: the cube gets a settings component' },
  lag('VERIFY: the cube covers three losses with its own settings', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250, jitterMs: 20, lossBurst: 3, inOrder: true }, [
    { path: `${R}.problems`, includesObject: { check: 'input_hole', count: 1 }, label: 'a hole for the project only' },
    { path: `${R}.inputDelivery.inputsPerPacket`, equals: 2, label: 'the project sends two' },
    { path: `${R}.inputDelivery.actors`, includesObject: { actor: BALL, inputsPerPacket: 4, inputHole: false }, label: 'the cube sends four, no hole' },
    { path: `${R}.inputDelivery.actors.0.overrides`, includes: 'RedundantInputs 3', label: 'the override named' }], 'success', { dependsOn: 'Setup: it uses those settings' }),
  { scenario: 'Cleanup: the settings component', toolName: 'control_actor', arguments: { action: 'remove_component', actorName: BALL, componentName: 'NetSettings' }, expected: 'success|not found', dependsOn: 'Setup: the cube gets a settings component' },
  { scenario: 'Setup: four inputs in each packet', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.RedundantInputs', value: '3' }, expected: 'success' },
  lag('VERIFY: four inputs per packet cover three losses', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250, jitterMs: 20, lossBurst: 3, inOrder: true }, [
    { path: `${R}.inputDelivery.inputsPerPacket`, equals: 4, label: 'four' },
    { path: `${R}.inputDelivery.inputHole`, equals: false, label: 'no hole' },
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' }]),
  { scenario: 'Cleanup: the redundant inputs back to two', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.RedundantInputs', value: '2' }, expected: 'success' },
  // The engine's defaults: inputs per packet scaled between MinInputs (2) and 10% of a second of 20 ms ticks (5), the
  // buffer between 30 ms (2 ticks) and 90 ms (5 ticks). Quiet, three losses leave a hole; scaled up, they do not.
  { scenario: 'Setup: input scaling back on (engines that have it)', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.DynamicInputReplicationScaling.Enabled', value: '1' }, expected: 'success' },
  { scenario: 'Setup: buffer scaling back on (engines that have it)', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'np2.Resim.DynamicInputBufferScaling.Enabled', value: '1' }, expected: 'success' },
  lag('VERIFY: scaling covers three losses once it has climbed', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250, jitterMs: 20, lossBurst: 3, inOrder: true }, [
    { path: `${R}.inputDelivery.dynamicInputs`, equals: true, label: 'inputs scaled' },
    { path: `${R}.inputDelivery.dynamicBuffer`, equals: true, label: 'buffer scaled' },
    { path: `${R}.inputDelivery.inputsPerPacket`, equals: 2, label: 'two when quiet' },
    { path: `${R}.inputDelivery.inputsAtStart`, equals: 3, label: 'three at the start' },
    { path: `${R}.inputDelivery.bufferTicks`, equals: 2, label: '30 ms when quiet' },
    { path: `${R}.inputDelivery.inputHole`, equals: true, label: 'a hole when quiet' },
    { path: `${R}.inputDelivery.ceiling.inputsPerPacket`, equals: 5, label: 'five at the cap' },
    { path: `${R}.inputDelivery.ceiling.bufferTicks`, equals: 5, label: '90 ms at the cap' },
    { path: `${R}.inputDelivery.ceiling.secondsToMaxInputs`, equals: 6, label: 'three steps of 2 s' },
    { path: `${R}.inputDelivery.ceiling.inputHole`, equals: false, label: 'no hole at the cap' }], 'success', { dependsOn: 'Setup: buffer scaling back on (engines that have it)' }),
  lag('VERIFY: six losses in a row beat even the cap', 'verify_lag_compensation', { paths: [], targetLatencyMs: 250, jitterMs: 20, lossBurst: 6, inOrder: true }, [
    { path: `${R}.problems`, includesObject: { check: 'input_hole_persists' }, label: 'input_hole_persists' },
    { path: `${R}.inputDelivery.ceiling.holeSchedule`, minLength: 7, label: 'six losses and the hole' }], 'success', { dependsOn: 'Setup: buffer scaling back on (engines that have it)' }),
  lag('CREATE: a Blueprint\'s mode saved', 'configure_lag_compensation', { replicationMode: 'resimulation', classPaths: [BP], paths: [] }, [
    { path: `${R}.changed`, includesObject: { setting: 'BP_LagCrate_C.PhysicsReplicationMode', to: 'resimulation' }, label: 'the class default set' },
    { path: `${R}.saved`, length: 1, label: 'the Blueprint saved' }]),
  lag('CREATE: history kept for Play', 'configure_lag_compensation', { historyCapture: true, persist: true, paths: [] }, [
    { path: `${R}.historyCapture`, equals: true, label: 'history capture on' },
    { path: `${R}.persisted`, includes: 'PhysicsSettings', label: 'DefaultEngine.ini written' },
    { path: `${R}.notes`, includesObject: { check: 'history_capture_everywhere' }, label: 'noted' }]),
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  lag('VERIFY: the running game keeps the asked history', 'verify_lag_compensation', { paths: [] }, [
    { path: `${R}.rewindRunning`, equals: true, label: 'a rewind history in Play' },
    { path: `${R}.rewindFrames`, gte: 13, label: 'covering the 13 frames asked for' }]),
  lag('VERIFY: a history change mid-Play is not running', 'configure_lag_compensation', { maxLatencyMs: 400, paths: [] }, [
    { path: `${R}.problems`, includesObject: { check: 'history_not_running' }, label: 'history_not_running' }]),
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  lag('ERROR: an unknown mode', 'configure_lag_compensation', { replicationMode: 'rollback', paths: [] }, [], 'error|INVALID_PARAMETER_VALUE'),
  lag('ERROR: an actor not in the level', 'configure_lag_compensation', { replicationMode: 'resimulation', actors: ['NoSuchActor'], paths: [] }, [], 'error|ACTOR_NOT_FOUND'),
  lag('ERROR: a zero step', 'configure_lag_compensation', { fixedStepMs: 0, paths: [] }, [], 'error|INVALID_ARGUMENT'),
  lag('Cleanup: the engine defaults, kept in the project', 'configure_lag_compensation', { prediction: false, asyncPhysics: false, historyCapture: false, fixedStepMs: 1000 / 30, maxLatencyMs: 1000, persist: true, paths: [] }, [
    { path: `${R}.physicsPrediction`, equals: false, label: 'prediction off' }]),
  { scenario: 'Cleanup: the cube', toolName: 'control_actor', arguments: { action: 'delete', actorName: BALL }, expected: 'success|not found' },
  { scenario: 'Cleanup: the character', toolName: 'control_actor', arguments: { action: 'delete', actorName: HERO }, expected: 'success|not found' },
  { scenario: 'Cleanup: the Blueprint folder', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

// On engines without a feature its setup is refused and skipped, and so is each check that reads what it set up.
const DEPENDS = {
  'VERIFY: Resimulation with prediction off has no history': 'CREATE: the cube resimulates',
  'VERIFY: 100 ms of history for a 250 ms round trip': 'CREATE: prediction on with a 100 ms history',
  'VERIFY: a steady 250 ms round trip leaves the server every input': 'Setup: one redundant input, two in each packet',
  'VERIFY: three packets lost in a row leave a hole, corrected from past the history': 'Setup: one redundant input, two in each packet',
  'VERIFY: four inputs per packet cover three losses': 'Setup: four inputs in each packet',
  'VERIFY: the running game keeps the asked history': 'CREATE: history kept for Play',
  'VERIFY: a history change mid-Play is not running': 'CREATE: history kept for Play',
};
for (const testCase of testCases) {
  if (DEPENDS[testCase.scenario]) testCase.dependsOn = DEPENDS[testCase.scenario];
}
for (const [scenario, on] of Object.entries(DEPENDS)) {
  if (!testCases.some((c) => c.scenario === scenario) || !testCases.some((c) => c.scenario === on)) throw new Error(`lag-compensation: no case "${scenario}" or "${on}"`);
}

// An engine refuses a console variable it lacks by name (CVAR_NOT_FOUND), and before 5.4 a physics replication mode or
// Physics Prediction setting (MODE_UNAVAILABLE, PREDICTION_UNAVAILABLE), and before 5.7 the network physics settings
// data asset class (CLASS_NOT_FOUND): those steps are skipped.
runToolTests('lag-compensation', testCases, { absentOn: ['CVAR_NOT_FOUND', 'MODE_UNAVAILABLE', 'PREDICTION_UNAVAILABLE', 'CLASS_NOT_FOUND'] });
