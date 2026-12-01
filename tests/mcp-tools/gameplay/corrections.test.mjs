#!/usr/bin/env node
/**
 * Client corrections under simulated lag: a level whose game mode spawns a plain Character, played networked in this
 * process as a client of a dedicated server. test_corrections drives the client's pawn under a 150 ms round trip with
 * no correction needed, then launches the pawn on the server only: the client is corrected no sooner than the one-way
 * lag allows, and converges. With loss and more lag it still holds; with the server forcing adjustments the steady state fails.
 * A client in a process of its own, launched on the server, is corrected as seen from the server and settles.
 * Outside Play, and in a Play without a client, it is refused.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = '/Game/McpCorrections';
const LEVEL_DIR = `${DIR}/Level_${ts}`;
const MODE = `GM_Corr_${ts}`;
const FLOOR = `CorrFloor_${ts}`;
const START = `CorrStart_${ts}`;
const START2 = `CorrStart2_${ts}`;
const R = 'structuredContent.result';
const net = (scenario, args, assertions, expected = 'success') => ({ scenario, toolName: 'manage_networking', arguments: { action: 'test_corrections', ...args }, expected, assertions, timeoutMs: 60000 });
const play = (scenario, args = {}) => ({ scenario, toolName: 'control_editor', arguments: { action: 'play', ...args }, expected: 'success', timeoutMs: 40000 });
const stop = (scenario) => ({ scenario, toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success', timeoutMs: 30000 });
const LAUNCH = { deltaVelocity: [900, 0, 400] };

const testCases = [
  // A saved level of its own: the one an earlier suite left open may be unsaved (a client in another process loads the
  // level from disk) and holds that suite's actors and game mode.
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `L_Corr_${ts}`, levelPath: LEVEL_DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: a game mode that spawns a Character', toolName: 'manage_networking', arguments: { action: 'create_game_mode', name: MODE, path: DIR, parentClass: '/Script/Engine.GameModeBase', defaultPawnClass: '/Script/Engine.Character', save: true }, expected: 'success' },
  { scenario: 'Setup: the level plays it', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: `${DIR}/${MODE}.${MODE}_C` }, expected: 'success' },
  { scenario: 'Setup: a floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: FLOOR, location: { x: 0, y: 0, z: 4950 }, scale: [200, 200, 1] }, expected: 'success' },
  { scenario: 'Setup: where players start', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: START, location: { x: 0, y: 0, z: 5120 } }, expected: 'success' },
  { scenario: 'Setup: a second start', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.PlayerStart', actorName: START2, location: { x: 0, y: 400, z: 5120 } }, expected: 'success' },
  net('ERROR: outside Play', {}, [], 'error|EDITOR_STATE_MISMATCH'),
  play('Setup: Play standalone'),
  net('ERROR: no client in a standalone Play', {}, [], 'error|NOT_NETWORKED'),
  stop('Setup: stop Play'),
  play('Setup: Play as a client of a dedicated server', { netMode: 'client', clients: 1 }),
  net('VERIFY: a driven pawn under a 150 ms round trip needs no correction', { latencyMs: 150, seconds: 3, quietSeconds: 2, settleSeconds: 1 }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.clients`, equals: 1, label: 'one client' },
    { path: `${R}.tracks`, length: 1, label: 'its pawn tracked' },
    { path: `${R}.tracks.0.role`, equals: 'autonomous', label: 'predicted by the client' },
    { path: `${R}.tracks.0.maxDivergenceCm`, gte: 20, label: 'it moved ahead of the server' },
    { path: `${R}.notes.0.check`, equals: 'not_disturbed', label: 'nothing disturbed' }]),
  net('VERIFY: an undriven pawn at rest stays put', { latencyMs: 150, seconds: 1.5, drive: false }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.driven`, equals: false, label: 'not driven' },
    { path: `${R}.corrections`, equals: 0, label: 'no correction' },
    // The server leaves a client alone while it is within sqrt(MAXPOSITIONERRORSQUARED) (3 by default, 1.73 cm) of it.
    { path: `${R}.tracks.0.maxDivergenceCm`, approximately: 0, tolerance: 1.75, label: 'same place' }]),
  net('VERIFY: a server-only launch is corrected once the lag allows and converges', { latencyMs: 150, seconds: 4, disturb: LAUNCH }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.disturbApplied`, equals: true, label: 'launched on the server' },
    { path: `${R}.tracks.0.correctionsAfter`, gte: 1, label: 'the client was corrected' },
    { path: `${R}.tracks.0.firstCorrectionAfterS`, gte: 0.07, label: 'not before the one-way lag allows' },
    { path: `${R}.tracks.0.maxCorrectionCm`, gte: 10, label: 'by the launch' },
    { path: `${R}.serverErrors`, gte: 1, label: 'the server saw the error' }]),
  net('VERIFY: 300 ms, jitter and 5% loss still converge', { latencyMs: 300, jitterMs: 40, lossPercent: 5, seconds: 5, disturb: LAUNCH }, [
    { path: `${R}.disturbApplied`, equals: true, label: 'launched' },
    { path: `${R}.tracks.0.correctionsAfter`, gte: 1, label: 'corrected' },
    { path: `${R}.tracks.0.finalDivergenceCm`, approximately: 0, tolerance: 5, label: 'converged' }]),
  net('ERROR: a disturbance on nothing tracked', { actorNames: [FLOOR], disturb: { actor: 'NoSuchActor', deltaVelocity: [1, 0, 0] } }, [], 'error|INVALID_ARGUMENT'),
  stop('Setup: stop Play for two clients'),
  play('Setup: two clients of a dedicated server', { netMode: 'client', clients: 2 }),
  net('VERIFY: each client shows the other player behind the server by the lag, and a rewind finds it', { latencyMs: 150, seconds: 3 }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.clients`, equals: 2, label: 'two clients' },
    { path: `${R}.tracks`, length: 4, label: 'each pawn in each client' },
    { path: `${R}.tracks`, includesObject: { role: 'simulated' }, label: 'the other player shown' }]),
  stop('Setup: stop Play for a client in another process'),
  { scenario: 'ERROR: a client in another process while the level has unsaved changes', toolName: 'control_editor', arguments: { action: 'play', netMode: 'listen_server', clients: 2, separateProcesses: true }, expected: 'error|UNSAVED_CHANGES',
    assertions: [{ path: 'structuredContent.typedError.unrealDetail.unsavedPackages', minLength: 1, label: 'names what to save' }] },
  { scenario: 'Setup: everything saved, as a client in another process loads the level and content from disk', toolName: 'control_editor', arguments: { action: 'save_all' }, expected: 'success' },
  { scenario: 'Setup: a listen server with a client in a process of its own', toolName: 'control_editor', arguments: { action: 'play', netMode: 'listen_server', clients: 2, separateProcesses: true }, expected: 'success', timeoutMs: 240000,
    assertions: [{ path: `${R}.clientsJoined`, equals: 1, label: 'the other process joined' }, { path: `${R}.separateProcesses`, equals: true, label: 'separate' }] },
  net('VERIFY: a client in another process, launched on the server, is corrected and settles', { latencyMs: 150, seconds: 5, quietSeconds: 2, settleSeconds: 1.5, disturb: LAUNCH }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.remoteClients`, equals: 1, label: 'one remote client' },
    { path: `${R}.driven`, equals: false, label: 'driven by its own player only' },
    { path: `${R}.tracks.0.remote`, equals: true, label: 'seen from the server' },
    { path: `${R}.tracks.0.correctionsAfter`, gte: 1, label: 'the server corrected it' },
    // The server corrects at most once an adjustment interval (about 33 ms here) until the client's moves, sent after
    // the correction reached it, come back: the last correction lands up to one interval before the 150 ms round trip.
    { path: `${R}.tracks.0.lastCorrectionAfterS`, gte: 0.11, label: 'until the correction made the round trip' }]),
  stop('Setup: stop Play for forced adjustments'),
  { scenario: 'Setup: the server forces adjustments', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'p.NetForceClientAdjustmentPercent', value: '0.5' }, expected: 'success' },
  play('Setup: Play as a client again', { netMode: 'client', clients: 1 }),
  net('VERIFY: forced adjustments read as steady corrections', { latencyMs: 150, seconds: 2, quietSeconds: 1.5, warmupSeconds: 0.25, maxQuietCorrectionsPerSecond: 0.5 }, [
    { path: `${R}.verdict`, equals: 'problems', label: 'problems' },
    { path: `${R}.problems.0.check`, equals: 'steady_corrections', label: 'steady corrections' }]),
  stop('Cleanup: stop Play'),
  { scenario: 'Cleanup: no forced adjustments', toolName: 'system_control', arguments: { action: 'set_cvar', name: 'p.NetForceClientAdjustmentPercent', value: '0' }, expected: 'success' },
  { scenario: 'Cleanup: the level\'s game mode', toolName: 'manage_level', arguments: { action: 'set_world_settings', gameMode: '/Script/Engine.GameModeBase' }, expected: 'success' },
  { scenario: 'Cleanup: the level saved without it', toolName: 'manage_level', arguments: { action: 'save' }, expected: 'success' },
  { scenario: 'Cleanup: player start', toolName: 'control_actor', arguments: { action: 'delete', actorName: START }, expected: 'success|not found' },
  { scenario: 'Cleanup: second player start', toolName: 'control_actor', arguments: { action: 'delete', actorName: START2 }, expected: 'success|not found' },
  { scenario: 'Cleanup: floor', toolName: 'control_actor', arguments: { action: 'delete', actorName: FLOOR }, expected: 'success|not found' },
  { scenario: 'Cleanup: game mode', toolName: 'manage_asset', arguments: { action: 'delete', path: `${DIR}/${MODE}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the level', toolName: 'manage_asset', arguments: { action: 'delete', path: LEVEL_DIR, force: true }, expected: 'success|not found' },
];

runToolTests('corrections', testCases);
