#!/usr/bin/env node
/**
 * Gameplay camera integration tests: a Character with a 400 cm spring arm stands with a wall behind it and a boss
 * ahead. verify_gameplay_camera probes it in Play (the arm snaps back out of the floor after the look up: a pop),
 * twice the same; tune_gameplay_camera fixes it, writes the arm to the Blueprint, and the next Play starts clean.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Camera_${ts}`;
const HERO = `${FOLDER}/BP_CamHero`;
const MODE = `${FOLDER}/GM_CamHero`;
const X = 40000, Y = -40000;
const FLOOR = `CamFloor_${ts}`, WALL = `CamWall_${ts}`, BOSS = `CamBoss_${ts}`, START = `CamStart_${ts}`;
const at = (x, y, z) => ({ x: X + x, y: Y + y, z });

const testCases = [
  // === a third person hero and a place to stand ===
  { scenario: 'Setup: a Character Blueprint', toolName: 'manage_character', arguments: { action: 'create_character_blueprint', name: 'BP_CamHero', path: FOLDER, parentClass: 'Character' }, expected: 'success' },
  { scenario: 'Setup: its camera on a 400 cm arm', toolName: 'manage_character', arguments: { action: 'configure_camera_component', blueprintPath: HERO, view: 'third_person', springArmLength: 400, cameraUsePawnControlRotation: true }, expected: 'success' },
  { scenario: 'Setup: a game mode that plays it', toolName: 'manage_networking', arguments: { action: 'create_game_mode', name: 'GM_CamHero', path: FOLDER, parentClass: '/Script/Engine.GameModeBase', defaultPawnClass: `${HERO}.BP_CamHero_C`, save: true }, expected: 'success' },
  { scenario: 'Setup: the level plays it', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: `${MODE}.GM_CamHero_C` }, expected: 'success' },
  { scenario: 'Setup: a floor, a wall behind the start and a boss ahead', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube' }, actors: [
    { actorName: FLOOR, location: at(0, 0, -10), scale: [60, 60, 0.2] },
    { actorName: WALL, location: at(-250, 0, 150), scale: [0.4, 8, 3] },
    { actorName: BOSS, location: at(900, 300, 100), scale: [1, 1, 2] }] }, expected: 'success' },
  { scenario: 'Setup: the player start', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: START, location: at(0, 0, 100) }, expected: 'success' },

  // === verify_gameplay_camera ===
  { scenario: 'ERROR: verify_gameplay_camera outside Play', toolName: 'manage_character', arguments: { action: 'verify_gameplay_camera' }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'ERROR: verify_gameplay_camera with a target that is not there', toolName: 'manage_character', arguments: { action: 'verify_gameplay_camera', target: `Nobody_${ts}` }, expected: 'error|NOT_FOUND' },
  { scenario: 'READ: verify_gameplay_camera finds the arm popping out of the floor', toolName: 'manage_character', arguments: { action: 'verify_gameplay_camera', targets: [BOSS], stepHz: 60, playerScreenHeight: 0.3, jitterCm: 0.5, maxTurnDegS: 720 }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'problems' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'pop', count: 3 }, label: 'three steps of the arm snapping back' },
    { path: 'structuredContent.result.distanceCm', equals: 400, label: 'the arm at its length' },
    { path: 'structuredContent.result.pawnTravelCm', gte: 1500, label: 'the player walked the probe' },
    { path: 'structuredContent.result.targets', includesObject: { target: BOSS, seen: 1 }, label: 'the boss always in view' }] },
  { scenario: 'READ: verify_gameplay_camera again gives the same numbers', toolName: 'manage_character', arguments: { action: 'verify_gameplay_camera', targets: [BOSS] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.problems', includesObject: { check: 'pop', count: 3 }, label: 'the same pop' },
    { path: 'structuredContent.result.distanceCm', equals: 400, label: 'the same distance' },
    { path: 'structuredContent.result.samples', equals: 420, label: 'the same steps' }] },

  // === tune_gameplay_camera ===
  { scenario: 'READ: tune_gameplay_camera without apply finds a better arm and writes nothing', toolName: 'manage_character', arguments: { action: 'tune_gameplay_camera', targets: [BOSS], rounds: 3, apply: false }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the arm kept is sound' },
    { path: 'structuredContent.result.kept', minLength: 1, label: 'at least one change kept' },
    { path: 'structuredContent.result.armBefore.targetArmLength', equals: 400, label: 'measured from the arm as made' },
    { path: 'structuredContent.result.saved', equals: false, label: 'nothing saved' }] },
  { scenario: 'UPDATE: tune_gameplay_camera writes the arm to the Blueprint', toolName: 'manage_character', arguments: { action: 'tune_gameplay_camera', target: BOSS }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'sound' },
    { path: 'structuredContent.result.saved', equals: true, label: 'saved' },
    { path: 'structuredContent.result.pawn', equals: 'BP_CamHero0', label: 'the pawn named, though compiling replaced it' }] },
  { scenario: 'READ: the session goes on, with the tuned camera', toolName: 'manage_character', arguments: { action: 'verify_gameplay_camera', targets: [BOSS] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'no problem left' }] },
  { scenario: 'Setup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  { scenario: 'Setup: Play again', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'READ: the next Play starts with the tuned arm', toolName: 'manage_character', arguments: { action: 'verify_gameplay_camera', targets: [BOSS] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the Blueprint kept it' }] },
  { scenario: 'Setup: stop Play for the pawn with no arm', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  // === a pawn with no spring arm ===
  { scenario: 'Setup: the plain game mode (a pawn with no arm)', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: '/Script/Engine.GameModeBase' }, expected: 'success' },
  { scenario: 'Setup: Play with the plain pawn', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'ERROR: tune_gameplay_camera on a pawn with no spring arm', toolName: 'manage_character', arguments: { action: 'tune_gameplay_camera' }, expected: 'error|NOT_TUNABLE' },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },

  // === CLEANUP ===
  ...[FLOOR, WALL, BOSS, START].map((name) => ({ scenario: `Cleanup: ${name}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: name }, expected: 'success|not found' })),
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('gameplay-camera', testCases);
