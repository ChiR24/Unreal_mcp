#!/usr/bin/env node
/**
 * Matchmaking rounds on the Null subsystem, a host and a second player searching: in the editor the host is found
 * but advertises no game port; an attribute set DontAdvertise does not reach the searcher and Null returns results the
 * query does not match; a session that is neither advertised nor a LAN match, or that has no public slot, is not
 * listed. In Play, with the game hosting as a LAN listen server, the round finds it with the game's port: ok; and a
 * second player joins it as a client process of the game, which the host sees connect, log in and acknowledge its pawn.
 * Play hosts from a level of the suite's own, saved, whatever level the editor had open before.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MatchTest_${ts}`;
const MAP = `${FOLDER}/L_Match`;
const R = 'structuredContent.result';
const round = (scenario, args, assertions) => ({ scenario, toolName: 'manage_networking', arguments: { action: 'test_matchmaking', ...args }, expected: 'success', assertions, timeoutMs: 40000 });

const testCases = [
  round('VERIFY: the editor hosts a duel and a player finds it, with no game port', { maxPlayers: 4, attributes: { MODE: 'duel', REGION: 'eu' } }, [
    { path: `${R}.subsystem`, equals: 'NULL', label: 'Null' },
    { path: `${R}.created`, equals: true, label: 'created' },
    { path: `${R}.found`, equals: true, label: 'found' },
    { path: `${R}.openSlots`, equals: 4, label: 'four slots open' },
    { path: `${R}.hostedByGame`, equals: false, label: 'hosted by the editor' },
    { path: `${R}.problems`, includesObject: { check: 'no_game_port' }, label: 'no game port' },
    { path: `${R}.notes`, includesObject: { check: 'lan_only' }, label: 'LAN only' }]),
  round('VERIFY: a hidden skill never reaches the searcher', { attributes: { MODE: 'duel', SKILL: 1500 }, hiddenAttributes: ['SKILL'] }, [
    { path: `${R}.problems`, includesObject: { check: 'attribute_not_advertised', count: 1 }, label: 'SKILL not advertised' },
    { path: `${R}.notes`, includesObject: { check: 'query_filters_ignored' }, label: 'Null ignores the query' }]),
  round('VERIFY: a query the host does not match still returns it on Null', { attributes: { MODE: 'duel' }, query: { MODE: 'race' } }, [
    { path: `${R}.found`, equals: true, label: 'returned anyway' },
    { path: `${R}.notes`, includesObject: { check: 'query_filters_ignored' }, label: 'the game must filter' }]),
  round('VERIFY: neither advertised nor LAN is not listed', { advertise: false, lan: false, timeoutSeconds: 20 }, [
    { path: `${R}.problems`, includesObject: { check: 'not_joinable' }, label: 'not joinable' },
    { path: `${R}.found`, equals: false, label: 'not found' }]),
  round('VERIFY: no public slot is not listed', { maxPlayers: 0, joinInProgress: false }, [
    { path: `${R}.problems`, includesObject: { check: 'not_joinable' }, label: 'not joinable' },
    { path: `${R}.found`, equals: false, label: 'not found' }]),
  { scenario: 'Setup: a level of its own, saved where Play can travel to it', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: 'L_Match', levelPath: FOLDER, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  { scenario: 'Setup: start Play', toolName: 'control_editor', arguments: { action: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Setup: the game hosts as a LAN listen server', toolName: 'manage_networking', arguments: { action: 'host_lan_server', mapName: MAP, executeTravel: true, maxPlayers: 4 }, expected: 'success' },
  { scenario: 'Setup: the travel lands', toolName: 'manage_networking', arguments: { action: 'get_sessions_info' }, expected: 'success', assertions: [
    { path: `${R}.sessionsInfo.pieInstances.0.netMode`, equals: 'ListenServer', label: 'listening' }] },
  round('VERIFY: a player finds the game and its port', { maxPlayers: 4, attributes: { MODE: 'duel' } }, [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.hostedByGame`, equals: true, label: 'hosted by the game' },
    { path: `${R}.connectString`, includes: ':7777', label: 'the game port' }]),
  { scenario: 'VERIFY: a second player joins as a client process and replicates', toolName: 'manage_networking', arguments: { action: 'test_matchmaking', maxPlayers: 4, attributes: { MODE: 'duel' }, join: true, joinTimeoutSeconds: 270 }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: `${R}.verdict`, equals: 'ok', label: 'ok' },
    { path: `${R}.join.joined`, equals: true, label: 'joined through the session interface' },
    { path: `${R}.join.connected`, equals: true, label: 'the host saw its connection' },
    { path: `${R}.join.loggedIn`, equals: true, label: 'logged in' },
    { path: `${R}.join.pawnAcknowledged`, equals: true, label: 'acknowledged its pawn' },
    { path: `${R}.join.actorChannels`, gte: 1, label: 'actor channels open to it' }] },
  { scenario: 'Cleanup: stop Play', toolName: 'control_editor', arguments: { action: 'stop' }, expected: 'success' },
  { scenario: 'Cleanup: the level', toolName: 'manage_asset', arguments: { action: 'delete', paths: [MAP], force: true }, expected: 'success|not found' },
];

// The suite's folder goes with it, once the level in it is deleted.
runToolTests('matchmaking', testCases, { folder: FOLDER, absentOn: ['ONLINE_INSTANCES_UNSUPPORTED'] });
