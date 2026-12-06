#!/usr/bin/env node
/**
 * Destruction integration tests: make_destructible turns a bridge (two columns, a deck, a lamp) and a tower (a pier,
 * a slab reaching out, a crate on its far end, a beam floating apart) into geometry collections; verify_destruction
 * reads them as structures; test_collapse takes a piece out in Play and sets what fell against the prediction.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `McpDestruction_${ts}`;
const FOLDER = `/Game/MCPTest/Destruction_${ts}`;
const BRIDGE = `GC_Bridge_${ts}`;
const TOWER = `GC_Tower_${ts}`;
const WALL = `GC_Wall_${ts}`;
const X = 30000;
const n = (name) => `${name}_${ts}`;
const at = (x, y, z) => ({ x: X + x, y, z });

const testCases = [
  { scenario: 'Setup: a floor, a bridge and a tower of cubes', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: n('Floor'), location: at(0, 0, -50), scale: [60, 60, 1] },
    { actorName: n('ColA'), location: at(-200, 0, 150), scale: [0.5, 0.5, 3] },
    { actorName: n('ColB'), location: at(200, 0, 150), scale: [0.5, 0.5, 3] },
    { actorName: n('Deck'), location: at(0, 0, 325), scale: [5, 1, 0.5] },
    { actorName: n('Lamp'), location: at(0, 0, 375), scale: [0.3, 0.3, 0.5] },
    { actorName: n('Pier'), location: at(0, 1500, 150), scale: [0.6, 0.6, 3] },
    { actorName: n('Slab'), location: at(100, 1500, 325), scale: [3, 1.5, 0.5] },
    { actorName: n('Crate'), location: at(200, 1500, 400), scale: [0.5, 0.5, 1] },
    { actorName: n('Loose'), location: at(0, 1800, 500), scale: [1, 0.4, 0.4] },
    { actorName: n('WallL'), location: at(0, -1500, 100), scale: [2, 0.3, 2] },
    { actorName: n('WallR'), location: at(200, -1500, 100), scale: [2, 0.3, 2] },
  ] }, expected: 'success' },

  // === make_destructible ===
  { scenario: 'ERROR: make_destructible with no actors', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: make_destructible with an actor that is not there', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [n('Nowhere')] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: make_destructible with an unknown damage model', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [n('Pier')], damageModel: 'glass' }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'CREATE: make_destructible builds the bridge, anchored on its two columns', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [n('ColA'), n('ColB'), n('Deck'), n('Lamp')], name: BRIDGE, path: FOLDER, cells: 0 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the bridge stands' },
    { path: 'structuredContent.result.actorName', equals: BRIDGE, label: 'the new actor is named after the asset' },
    { path: 'structuredContent.result.pieces', equals: 4, label: 'one piece per mesh' },
    { path: 'structuredContent.result.anchoredPieces', equals: 2, label: 'the columns rest on the floor and are anchored' },
    { path: 'structuredContent.result.connectionGraph', equals: 'stored', label: 'the glue is stored as the connection graph' },
    { path: 'structuredContent.result.bearing', includesObject: { piece: n('Deck'), heldPieces: 1 }, label: 'the deck alone holds the lamp' },
    { path: 'structuredContent.result.saved', equals: true, label: 'the asset is saved' }] },
  { scenario: 'CREATE: make_destructible builds the tower and reports its faults', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [n('Pier'), n('Slab'), n('Crate'), n('Loose')], name: TOWER, path: FOLDER, cells: 0 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'problems', label: 'the tower has a fault' },
    { path: 'structuredContent.result.problems', includesObject: { check: 'unsupported' }, label: 'the floating beam is held by nothing' },
    { path: 'structuredContent.result.notes', includesObject: { check: 'single_point_of_failure' }, label: 'the pier alone holds most of it' },
    { path: 'structuredContent.result.groups', equals: 2, label: 'the beam is a group of its own' }] },

  { scenario: 'CREATE: make_destructible cuts a wall with every option set, keeping its sources', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [n('WallL'), n('WallR')], name: WALL, path: FOLDER, cells: 3, minPieceCm: 50, seed: 7,
    anchor: 'none', groundCm: 10, damageModel: 'thresholds', damageThresholds: [1000, 100], physicsMaterial: '/Engine/EngineMaterials/DefaultPhysicalMaterial', removeDebrisSeconds: 0, keepSources: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.anchored', equals: 0, label: 'anchor none anchors nothing' },
    { path: 'structuredContent.result.groundPieces', gte: 1, label: 'the wall still rests on the floor' },
    { path: 'structuredContent.result.damageModel', equals: 'thresholds', label: 'the thresholds model' },
    { path: 'structuredContent.result.damageThresholds', length: 2, label: 'with the two thresholds given' },
    { path: 'structuredContent.result.sourcesKept', equals: true, label: 'the sources are kept, hidden' },
    { path: 'structuredContent.result.cellsMade', gte: 2, label: 'each half cut into cells' }] },
  { scenario: 'ERROR: make_destructible with a physical material that is not one', toolName: 'animation_physics', arguments: { action: 'make_destructible', actorNames: [n('Floor')], physicsMaterial: '/Engine/BasicShapes/Cube' }, expected: 'error|ASSET_NOT_FOUND' },

  // === verify_destruction ===
  { scenario: 'READ: verify_destruction lists at most maxBearing pieces, probing groundCm down', toolName: 'animation_physics', arguments: { action: 'verify_destruction', actorName: TOWER, maxBearing: 1, groundCm: 10 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.bearing', length: 1, label: 'one bearing piece listed' },
    { path: 'structuredContent.result.groundPieces', equals: 1, label: 'only the pier is on the floor' }] },
  { scenario: 'READ: verify_destruction reads the placed bridge', toolName: 'animation_physics', arguments: { action: 'verify_destruction', actorName: BRIDGE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'still sound' },
    { path: 'structuredContent.result.contacts', equals: 3, label: 'each column and the lamp touch the deck' },
    { path: 'structuredContent.result.damageModel', equals: 'material_strength', label: 'strength by contact area' }] },
  { scenario: 'READ: verify_destruction reads the asset alone by its anchors', toolName: 'animation_physics', arguments: { action: 'verify_destruction', collectionPath: `${FOLDER}/${BRIDGE}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'ok', label: 'the stored anchors hold it' },
    { path: 'structuredContent.result.groundPieces', equals: 0, label: 'no ground without a level' }] },
  { scenario: 'ERROR: verify_destruction on an actor that is not there', toolName: 'animation_physics', arguments: { action: 'verify_destruction', actorName: n('Nowhere') }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: verify_destruction on an actor that is no geometry collection', toolName: 'animation_physics', arguments: { action: 'verify_destruction', actorName: n('Floor') }, expected: 'error|NOT_A_GEOMETRY_COLLECTION' },

  // === test_collapse ===
  { scenario: 'ERROR: test_collapse outside Play', toolName: 'animation_physics', arguments: { action: 'test_collapse', actorName: BRIDGE }, expected: 'error|EDITOR_STATE_MISMATCH' },
  { scenario: 'Setup: start Play for the column', toolName: 'control_editor', arguments: { action: 'play', control: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'READ: test_collapse takes a column out and the bridge stands on the other', toolName: 'animation_physics', arguments: { action: 'test_collapse', actorName: BRIDGE, piece: n('ColA') }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'matches', label: 'as predicted' },
    { path: 'structuredContent.result.predictedFalls', equals: 0, label: 'nothing was to fall' },
    { path: 'structuredContent.result.fell', equals: 0, label: 'and nothing fell' }] },
  { scenario: 'ERROR: test_collapse on a piece that is not there', toolName: 'animation_physics', arguments: { action: 'test_collapse', actorName: BRIDGE, piece: n('Nowhere') }, expected: 'error|NOT_FOUND' },
  { scenario: 'Cleanup: stop Play after the column', toolName: 'control_editor', arguments: { action: 'play', control: 'stop' }, expected: 'success' },
  { scenario: 'Setup: start Play for the pier', toolName: 'control_editor', arguments: { action: 'play', control: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'READ: test_collapse takes out the piece that holds most and the tower falls', toolName: 'animation_physics', arguments: { action: 'test_collapse', actorName: TOWER }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.removedPiece', equals: n('Pier'), label: 'the pier holds most' },
    { path: 'structuredContent.result.verdict', equals: 'matches', label: 'as predicted' },
    { path: 'structuredContent.result.fell', equals: 3, label: 'slab, crate and beam fall' }] },
  { scenario: 'Cleanup: stop Play after the pier', toolName: 'control_editor', arguments: { action: 'play', control: 'stop' }, expected: 'success' },
  { scenario: 'Setup: start Play for the deck', toolName: 'control_editor', arguments: { action: 'play', control: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'READ: test_collapse with its own watch: the lamp falls with the deck', toolName: 'animation_physics', arguments: { action: 'test_collapse', actorName: BRIDGE, piece: n('Deck'), seconds: 2, moveCm: 10 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'matches', label: 'as predicted' },
    { path: 'structuredContent.result.watchedSeconds', equals: 2, label: 'watched for two seconds' },
    { path: 'structuredContent.result.moveCm', equals: 10, label: 'a fall is 10 cm' },
    { path: 'structuredContent.result.fell', equals: 1, label: 'the lamp' }] },
  { scenario: 'Cleanup: stop Play after the deck', toolName: 'control_editor', arguments: { action: 'play', control: 'stop' }, expected: 'success' },
  { scenario: 'Setup: start Play for the paused watch', toolName: 'control_editor', arguments: { action: 'play', control: 'play' }, expected: 'success', timeoutMs: 30000 },
  { scenario: 'Setup: pause the game', toolName: 'control_editor', arguments: { action: 'pause' }, expected: 'success' },
  { scenario: 'ERROR: test_collapse in a paused game sees nothing through: a timeout, not a verdict', toolName: 'animation_physics', arguments: { action: 'test_collapse', actorName: BRIDGE, piece: n('Deck'), seconds: 0.5 }, expected: 'error|PLAY_TIMEOUT', timeoutMs: 150000 },
  { scenario: 'Cleanup: stop Play after the paused watch', toolName: 'control_editor', arguments: { action: 'play', control: 'stop' }, expected: 'success' },

  // === CLEANUP ===
  { scenario: 'Cleanup: the bridge', toolName: 'control_actor', arguments: { action: 'delete', actorName: BRIDGE }, expected: 'success|not found' },
  { scenario: 'Cleanup: the wall', toolName: 'control_actor', arguments: { action: 'delete', actorName: WALL }, expected: 'success|not found' },
  { scenario: 'Cleanup: the tower', toolName: 'control_actor', arguments: { action: 'delete', actorName: TOWER }, expected: 'success|not found' },
  { scenario: 'Cleanup: the floor', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the collections', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('destruction', testCases, { absentOn: ['DESTRUCTION_NOT_BUILT'] });
