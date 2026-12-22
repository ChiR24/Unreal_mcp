#!/usr/bin/env node
// manage_combat compile_weapon_handling and audit_weapon_handling: a Character gets the default auto rifle (600 rpm,
// thirty rounds, a rising recoil pattern, a ballistic trace zeroed at 50 m) and the proof finds the rate exact, the
// recoil settling, the round on the sight line at the zero range, the compiled WeaponStep agreeing with its model on
// every frame and the engine's trace striking where the model says. A burst gun firing a projectile from a muzzle
// component, and a semi gun tuned through every value, pass too; the engine flies the projectile within a centimetre
// of the model. A pattern with a hard kick and a magazine too small to kill fail their rules. Bad requests are refused.
// (tests/mcp-tools/gameplay/compile-weapon-handling.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Weapon_${ts}`;
const RIFLE = `${DIR}/BP_Rifleman`;
const BURST = `${DIR}/BP_Burster`;
const SEMI = `${DIR}/BP_Marksman`;
const BAD = `${DIR}/BP_Bad`;
const BARE = `${DIR}/BP_Bare`;
const PLAIN = `${DIR}/BP_Plain`;
const ROUND = `${DIR}/BP_Round`;
const PROVED = [
  { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  { path: 'structuredContent.result.compiled', equals: true, label: 'compiled' },
  { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint agrees with its model' },
  { path: 'structuredContent.result.proof.rules.engine.failed', equals: 0, label: 'the engine flies the round as the model does' },
  { path: 'structuredContent.result.proof.rules.restored.failed', equals: 0, label: 'the level put back' },
  { path: 'structuredContent.result.proof.runs', gte: 20, label: 'magazines, taps, reloads and random play' },
];

const testCases = [
  // A level of its own, saved and without World Partition: a kept Play test opens it again, and all of it is in play.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `Weapon_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: the rifleman', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: RIFLE, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a burst gunner', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BURST, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: the burst gunner\'s gun', toolName: 'manage_blueprint', arguments: { action: 'add_component', blueprintPath: BURST, componentClass: 'StaticMeshComponent', componentName: 'Gun' }, expected: 'success' },
  { scenario: 'Setup: a marksman', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: SEMI, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a badly tuned gunner', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BAD, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: a character with no gun', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: BARE, blueprintType: 'Character' }, expected: 'success' },
  { scenario: 'Setup: an actor that is no character', toolName: 'manage_blueprint', arguments: { action: 'create', blueprintPath: PLAIN, blueprintType: 'Actor' }, expected: 'success' },
  { scenario: 'Setup: a dropping round', toolName: 'manage_combat', arguments: { action: 'create_projectile_blueprint', name: 'BP_Round', path: DIR, projectileSpeed: 12000, projectileGravityScale: 1 }, expected: 'success' },
  { scenario: 'COMPILE: the default rifle, proved', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: RIFLE }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.flight', equals: 'trace', label: 'a ballistic trace' },
    { path: 'structuredContent.result.zeroed', equals: true, label: 'zeroed' },
    { path: 'structuredContent.result.proof.roundsPerMinute', equals: 600, label: 'exactly 600 a minute' },
    { path: 'structuredContent.result.proof.rules.zero.failed', equals: 0, label: 'on the sight line at the zero range' },
    { path: 'structuredContent.result.proof.rules.recovery.failed', equals: 0, label: 'the view settles' },
    { path: 'structuredContent.result.proof.table', length: 10, label: 'a row at each tenth of the range' },
  ] },
  { scenario: 'AUDIT: the rifle passes as it stands', toolName: 'manage_combat', arguments: { action: 'audit_weapon_handling', blueprintPath: RIFLE }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: a stricter kick bar fails its recoil', toolName: 'manage_combat', arguments: { action: 'audit_weapon_handling', blueprintPath: RIFLE, maxKick: 0.6, maxClimb: 10, recoverSeconds: 1, targetRadius: 5 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.recoil.failed', gte: 2, label: 'kicks over the bar and the climb' },
    { path: 'structuredContent.result.rules.recovery.failed', equals: 1, label: 'too slow to settle' },
    { path: 'structuredContent.result.rules.spread.failed', equals: 1, label: 'the first round too far off' },
    { path: 'structuredContent.result.rules.conformance.failed', equals: 0, label: 'the Blueprint still agrees with its model' },
  ] },
  { scenario: 'COMPILE: a burst gun firing a dropping round from its muzzle, proved', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: BURST, mode: 'burst', burst: 3, rpm: 900, magazine: 24, projectileClass: ROUND, muzzle: 'Gun', zeroRange: 3000, range: 5000, sightHeight: 4 }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.muzzle', equals: 'Gun', label: 'from the muzzle' },
    { path: 'structuredContent.result.proof.rules.burst.failed', equals: 0, label: 'a press fires three' },
    { path: 'structuredContent.result.proof.engineCm', gte: 0, label: 'the engine flew the round' },
  ] },
  { scenario: 'COMPILE: a semi marksman tuned through every value, proved', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: SEMI, mode: 'semi', rpm: 240, magazine: 10, reloadSeconds: 2.5, pattern: [{ pitch: 1.5, yaw: 0.2 }, { pitch: 1.2, yaw: -0.3 }], recoverDelay: 0.2, recover: 8, spreadBase: 0.05, spreadPerShot: 0.5, spreadMax: 2, spreadDecay: 3, damage: 60, falloffNear: 5000, falloffFar: 15000, falloffMin: 0.7, speed: 80000, gravityScale: 0.8, life: 2, sightHeight: 5, zeroRange: 10000, range: 20000, targetHealth: 150, fireKey: 'LeftMouseButton', reloadKey: 'R' }, expected: 'success', timeoutMs: 240000, assertions: [
    ...PROVED,
    { path: 'structuredContent.result.proof.roundsPerMinute', equals: 240, label: '240 a minute pressed as fast as it allows' },
    { path: 'structuredContent.result.proof.magazine', equals: 10, label: 'ten rounds' },
  ] },
  { scenario: 'COMPILE: a hard kick and a magazine that cannot kill fail', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: BAD, magazine: 3, damage: 10, pattern: [{ pitch: 6, yaw: 1 }] }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.proof.rules.recoil.failed', gte: 1, label: 'the kick' },
    { path: 'structuredContent.result.proof.rules.kill.failed', gte: 1, label: 'the magazine cannot kill' },
    { path: 'structuredContent.result.proof.rules.conformance.failed', equals: 0, label: 'the Blueprint still agrees with its model' },
  ] },
  // Kept as a Play test: the placed rifleman in the running game, whatever is pressed, as its model allows.
  { scenario: 'Setup: place the rifleman', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: RIFLE }, actors: [{ actorName: `MCP_Rifleman_${ts}`, location: { x: 0, y: 0, z: 200 } }] }, expected: 'success' },
  { scenario: 'COMPILE: again, the placed rifleman kept as a Play test', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: RIFLE, keepPlayTest: true, playTestHoldSeconds: 5 }, expected: 'success', timeoutMs: 240000, captureResult: { key: 'rifleTest', fromField: 'result.playTest.id' }, assertions: [
    { path: 'structuredContent.result.playTest.kept', equals: true, label: 'kept' },
    { path: 'structuredContent.result.playTest.holdSeconds', equals: 5, label: 'held 5 s, as playTestHoldSeconds asks' },
    { path: 'structuredContent.result.playTest.expect', length: 4, label: 'ammo, reload, spread and cooldown' },
    { path: 'structuredContent.result.playTest.expect.0', includes: 'WeaponAmmo in 0..30', label: 'a magazine of 30' },
  ] },
  { scenario: 'RUN: the rifleman holds its model in the running game', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:rifleTest}'], holdSeconds: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'COMPILE: the rifle retuned to a wider cone, the kept test left as it was', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: RIFLE, spreadBase: 3.5, spreadMax: 5 }, expected: 'success', timeoutMs: 240000 },
  { scenario: 'RUN: the kept test catches it', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:rifleTest}'], holdSeconds: 3 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.results.0.message', includes: 'WeaponSpread', label: 'on the spread' },
  ] },
  { scenario: 'Cleanup: the kept test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:rifleTest}' }, expected: 'success' },
  { scenario: 'ERROR: an actor that is no character', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: PLAIN }, expected: 'error|NOT_A_CHARACTER_BLUEPRINT' },
  { scenario: 'ERROR: the widest spread under the base', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: BARE, spreadBase: 2, spreadMax: 1 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a projectile with no Projectile Movement', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: BARE, projectileClass: PLAIN }, expected: 'error|COMPONENT_NOT_FOUND' },
  { scenario: 'ERROR: a muzzle the character does not have', toolName: 'manage_combat', arguments: { action: 'compile_weapon_handling', blueprintPath: BARE, muzzle: 'Nothing' }, expected: 'error|COMPONENT_NOT_FOUND' },
  { scenario: 'ERROR: a character with no gun to audit', toolName: 'manage_combat', arguments: { action: 'audit_weapon_handling', blueprintPath: BARE }, expected: 'error|NOT_A_WEAPON' },
  { scenario: 'Cleanup: the Blueprints', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('compile-weapon-handling', testCases);
