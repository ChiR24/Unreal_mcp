#!/usr/bin/env node
// inspect query_world: the level's spatial memory, asked in a level of its own. A floor split by a wall with one
// doorway holds a table with a crate on it on one side and a lamp on the other. The object questions (near, within,
// locate) need no nav mesh; the room questions are refused NAV_DATA_MISSING until a nav mesh is built over the floor,
// then room, route, rooms and areas answer from it, and withRooms adds each object's room and area.
// (tests/mcp-tools/core/query-world.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/QueryWorld_${ts}`;
const TAG = `MCP_QueryWorld_${ts}`;
const TABLE = `MCP_QWTable_${ts}`;
const CRATE = `MCP_QWCrate_${ts}`;
const LAMP = `MCP_QWLamp_${ts}`;
const BOUNDS = `MCP_QWNav_${ts}`;
const O = { x: 300000, y: 0, z: 1000 };
const at = (dx, dy, dz) => [O.x + dx, O.y + dy, O.z + dz];
const R = 'structuredContent.result';
const query = (extra) => ({ action: 'query_world', tag: TAG, ...extra });

const testCases = [
  { scenario: 'Setup: a level of its own', toolName: 'manage_level', arguments: { action: 'create_level', discardUnsaved: true, levelName: `QueryWorld_${ts}`, levelPath: DIR, useWorldPartition: false, saveDirtyPackages: true }, expected: 'success' },
  // The floor's top is at O.z; the wall across x = 0 leaves a 200 cm doorway at y = 0. The table's top is 100 cm up and
  // the crate sits on it; the lamp stands in the other half.
  { scenario: 'Setup: the floor, the wall, the table, the crate and the lamp', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: `MCP_QWFloor_${ts}`, location: at(0, 0, -50), scale: [40, 20, 1] },
    { actorName: `MCP_QWWallA_${ts}`, location: at(0, -550, 150), scale: [0.5, 9, 3] },
    { actorName: `MCP_QWWallB_${ts}`, location: at(0, 550, 150), scale: [0.5, 9, 3] },
    { actorName: TABLE, location: at(-1000, 0, 50), scale: [1, 1, 1] },
    { actorName: CRATE, location: at(-1000, 0, 120), scale: [0.4, 0.4, 0.4] },
    { actorName: LAMP, location: at(1000, 0, 50), scale: [0.5, 0.5, 1] },
  ] }, expected: 'success' },

  // === OBJECTS ===
  { scenario: 'READ: query_world summary names its layers', toolName: 'inspect', arguments: { action: 'query_world' }, expected: 'success', assertions: [
    { path: `${R}.layers.objects`, gte: 6, label: 'every placed box is filed' },
    { path: `${R}.timing.totalMs`, gte: 0, label: 'the call is timed' },
  ] },
  { scenario: 'READ: query near the table, within 300 cm, nearest first', toolName: 'inspect', arguments: query({ query: 'near', actorName: TABLE, radius: 300 }), expected: 'success', assertions: [
    { path: `${R}.objects.0.name`, equals: CRATE, label: 'the crate touching it, the smaller of the equally near' },
    { path: `${R}.objects`, includesObject: { name: `MCP_QWFloor_${ts}` }, label: 'the floor it stands on' },
    { path: `${R}.objects`, length: 2, label: 'only those two: the walls 10 m off and the lamp 20 m off are past the radius' },
  ] },
  { scenario: 'READ: query near a point, one row', toolName: 'inspect', arguments: query({ query: 'near', point: at(1000, 0, 50), limit: 1 }), expected: 'success', assertions: [
    { path: `${R}.objects`, length: 1, label: 'limit 1' },
    { path: `${R}.objects.0.name`, equals: LAMP, label: 'the lamp holds the point' },
    { path: `${R}.objects.0.room`, exists: false, label: 'no room without withRooms' },
  ] },
  { scenario: 'READ: query within a box round the table top', toolName: 'inspect', arguments: query({ query: 'within', point: at(-1000, 0, 100), extent: [60, 60, 60] }), expected: 'success', assertions: [
    { path: `${R}.matched`, gte: 2, label: 'the table and the crate' },
    { path: `${R}.objects`, includesObject: { name: TABLE }, label: 'the table' },
    { path: `${R}.objects`, includesObject: { name: CRATE }, label: 'the crate' },
  ] },
  { scenario: 'READ: query within a box the floor only reaches', toolName: 'inspect', arguments: query({ query: 'within', point: at(1800, 900, -50), extent: [10, 10, 10] }), expected: 'success', assertions: [
    { path: `${R}.matched`, equals: 1, label: 'only the floor' },
    { path: `${R}.objects.0.name`, equals: `MCP_QWFloor_${ts}`, label: 'the floor' },
  ] },
  { scenario: 'READ: query locate the crate', toolName: 'inspect', arguments: query({ query: 'locate', actorName: CRATE }), expected: 'success', assertions: [
    { path: `${R}.object.name`, equals: CRATE, label: 'the crate' },
    { path: `${R}.restsOn.name`, equals: TABLE, label: 'rests on the table' },
  ] },
  { scenario: 'READ: query locate the table', toolName: 'inspect', arguments: query({ query: 'locate', actorName: TABLE }), expected: 'success', assertions: [
    { path: `${R}.onTop`, includesObject: { name: CRATE }, label: 'the crate is on top of it' },
  ] },
  { scenario: 'ERROR: query locate without an actor', toolName: 'inspect', arguments: query({ query: 'locate', point: at(0, 0, 0) }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: query within without an extent', toolName: 'inspect', arguments: query({ query: 'within', point: at(0, 0, 0) }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: query near with neither an actor nor a point', toolName: 'inspect', arguments: query({ query: 'near' }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: query near an actor not in the level', toolName: 'inspect', arguments: query({ query: 'near', actorName: `MCP_QWNoSuch_${ts}` }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a query it does not know', toolName: 'inspect', arguments: { action: 'query_world', query: 'teleport' }, expected: 'error|INVALID_PARAMETER_VALUE' },

  // === ROOMS === none until the level has a nav mesh.
  { scenario: 'ERROR: query rooms before the level has a nav mesh', toolName: 'inspect', arguments: { action: 'query_world', query: 'rooms' }, expected: 'error|NAV_DATA_MISSING' },
  { scenario: 'ERROR: withRooms before the level has a nav mesh', toolName: 'inspect', arguments: query({ query: 'near', actorName: TABLE, withRooms: true }), expected: 'error|NAV_DATA_MISSING' },
  { scenario: 'Setup: nav mesh bounds over the floor', toolName: 'manage_level_structure', arguments: { action: 'create_nav_mesh_bounds_volume', volumeName: BOUNDS, location: { x: O.x, y: O.y, z: O.z }, extent: { x: 2200, y: 1200, z: 500 } }, expected: 'success' },
  { scenario: 'Setup: build the nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'READ: query rooms lists the floor\'s rooms', toolName: 'inspect', arguments: { action: 'query_world', query: 'rooms' }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: `${R}.rooms`, minLength: 1, label: 'the floor is walkable' },
    { path: `${R}.rooms.0.room`, equals: 0, label: 'numbered from 0' },
    { path: `${R}.layers.places`, gte: 1, label: 'the places layer was sampled' },
  ] },
  { scenario: 'READ: query room by number', toolName: 'inspect', arguments: query({ query: 'room', room: 0 }), expected: 'success', assertions: [
    { path: `${R}.room.room`, equals: 0, label: 'room 0' },
    { path: `${R}.room.kind`, exists: true, label: 'a room or a corridor' },
  ] },
  { scenario: 'READ: query room at a point on the lamp\'s side', toolName: 'inspect', arguments: query({ query: 'room', point: at(1500, 600, 20) }), expected: 'success', assertions: [
    { path: `${R}.room.floorM2`, gte: 1, label: 'a room with a floor' },
  ] },
  { scenario: 'ERROR: query room at a point off the walkable map', toolName: 'inspect', arguments: query({ query: 'room', point: at(90000, 90000, 0) }), expected: 'error|NOT_IN_A_ROOM' },
  { scenario: 'READ: query route from one side of the wall to the other, point to point', toolName: 'inspect', arguments: query({ query: 'route', point: at(-1500, 600, 20), toPoint: at(1500, 600, 20) }), expected: 'success', assertions: [
    { path: `${R}.rooms`, minLength: 1, label: 'the rooms the walk passes' },
    { path: `${R}.metres`, gte: 10, label: 'a walk of metres, not a step' },
  ] },
  { scenario: 'READ: query route from a point to the lamp', toolName: 'inspect', arguments: query({ query: 'route', point: at(-1500, -600, 20), toActor: LAMP }), expected: 'success', assertions: [
    { path: `${R}.rooms`, minLength: 1, label: 'a walk to the lamp' },
    { path: `${R}.doors`, exists: true, label: 'the doors it passes are listed' },
  ] },
  { scenario: 'ERROR: query route to an actor not in the level', toolName: 'inspect', arguments: query({ query: 'route', point: at(-1500, 600, 20), toActor: `MCP_QWNoSuch_${ts}` }), expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'READ: withRooms adds each object\'s room and area', toolName: 'inspect', arguments: query({ query: 'near', point: at(1000, 0, 50), limit: 1, withRooms: true }), expected: 'success', assertions: [
    { path: `${R}.objects.0.name`, equals: LAMP, label: 'the lamp' },
    { path: `${R}.objects.0.room`, exists: true, label: 'with its room' },
    { path: `${R}.objects.0.area`, exists: true, label: 'and its area' },
  ] },
  { scenario: 'READ: query areas', toolName: 'inspect', arguments: { action: 'query_world', query: 'areas' }, expected: 'success', assertions: [
    { path: `${R}.areas`, minLength: 1, label: 'the open floor is an outdoor area' },
    { path: `${R}.areas.0.kind`, equals: 'outdoors', label: 'nothing roofs it' },
  ] },

  { scenario: 'Cleanup: the scene', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success|not found' },
  { scenario: 'Cleanup: the nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOUNDS }, expected: 'success|not found' },
  { scenario: 'Cleanup: the level', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR], force: true }, expected: 'success' },
];

runToolTests('query-world', testCases);
