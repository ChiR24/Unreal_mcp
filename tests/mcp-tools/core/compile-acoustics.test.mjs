#!/usr/bin/env node
// manage_audio compile_acoustics and audit_acoustics: two 6 x 5 x 3 m rooms of engine cubes, side by side, joined by a
// 1 x 2 m doorway, high above the level so nothing else is in reach. The region reads as two rooms; each gets an Audio
// Volume whose Reverb Effect the engine's own reverb plays back at the room's traced decay; the audit finds nothing
// missed on what was placed beyond what the plate reverb cannot reach (marked limited), and fails coverage once one
// room's volume is gone. A closet too small for a receiver, which never had a volume, does not hold a rerun back.
// (tests/mcp-tools/core/compile-acoustics.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPCompileAcousticsTag_${ts}`;
const PREFIX = `MCPAcoustics${ts}`;
const FOLDER = `/Game/MCPTest_Acoustics_${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
// Room A's inside runs x 90000-90600, room B's x 90620-91220 (a 20 cm wall between), both y 90000-90500, z 5000-5300.
// The doorway in the middle wall runs y 90200-90300, z 5000-5200.
const piece = (name, x0, x1, y0, y1, z0, z1) => ({
  actorName: `MCP_CompileRooms${name}_${ts}`,
  location: [(x0 + x1) / 2, (y0 + y1) / 2, (z0 + z1) / 2],
  scale: [(x1 - x0) / 100, (y1 - y0) / 100, (z1 - z0) / 100],
});
const SCENE = [
  piece('Floor', 89980, 91240, 89980, 90520, 4980, 5000),
  piece('Ceiling', 89980, 91240, 89980, 90520, 5300, 5320),
  piece('West', 89980, 90000, 90000, 90500, 5000, 5300),
  piece('East', 91220, 91240, 90000, 90500, 5000, 5300),
  piece('South', 89980, 91240, 89980, 90000, 5000, 5300),
  piece('North', 89980, 91240, 90500, 90520, 5000, 5300),
  piece('MiddleSouth', 90600, 90620, 90000, 90200, 5000, 5300),
  piece('MiddleNorth', 90600, 90620, 90300, 90500, 5000, 5300),
  piece('Lintel', 90600, 90620, 90200, 90300, 5200, 5300),
];
// A 1.4 m closet north of room A (inside x 90090-90230, y 90520-90660, z 5000-5140), its south wall room A's north wall:
// read as a room once minRoomVolume is under its 2.7 m3, but too small for a receiver a metre from its source.
const CLOSET = [
  piece('ClosetFloor', 90070, 90250, 90520, 90680, 4980, 5000),
  piece('ClosetCeiling', 90070, 90250, 90520, 90680, 5140, 5160),
  piece('ClosetWest', 90070, 90090, 90520, 90660, 5000, 5140),
  piece('ClosetEast', 90230, 90250, 90520, 90660, 5000, 5140),
  piece('ClosetNorth', 90070, 90250, 90660, 90680, 5000, 5140),
];
const BOX = { center: { x: 90610, y: 90250, z: 5150 }, size: { x: 1600, y: 900, z: 700 }, yaw: 0 };
const REGION = { ...BOX, prefix: PREFIX };

const testCases = [
  { scenario: 'Setup: two rooms and a doorway between them', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG, 'mcp.placement.ok'] }, actors: SCENE }, expected: 'success' },
  { scenario: 'WRITE: the two rooms read, traced and given volumes', toolName: 'manage_audio', arguments: { action: 'compile_acoustics', ...REGION, folder: FOLDER, cellSize: 20 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rooms', length: 3, label: 'the doorway parts two rooms, beside the air round them' },
    { path: 'structuredContent.result.rooms.0.outdoors', equals: true, label: 'the air round the rooms is outdoors' },
    { path: 'structuredContent.result.portals', gte: 1, label: 'with an opening between them' },
    { path: 'structuredContent.result.rooms.1.outdoors', equals: false, label: 'closed' },
    { path: 'structuredContent.result.rooms.1.volumeM3', approximately: 90, tolerance: 12, label: 'about 6 x 5 x 3 m of air' },
    { path: 'structuredContent.result.rooms.2.volumeM3', approximately: 90, tolerance: 12, label: 'and the other the same' },
    { path: 'structuredContent.result.rooms.1.t30.3', gte: 0.3, label: 'a plaster room rings' },
    { path: 'structuredContent.result.volumes', minLength: 2, label: 'a volume a room' },
    { path: 'structuredContent.result.reverbEffects', length: 2, label: 'a Reverb Effect a room' },
    { path: 'structuredContent.result.proof.verdict', equals: 'limited', label: 'the engine\'s reverb plays each room back as far as the plate reaches (a plaster room is louder and brighter than it can be)' },
    { path: 'structuredContent.result.proof.limited', gte: 1, label: 'what it cannot reach is marked' },
  ] },
  { scenario: 'WRITE: a rerun with the same prefix replaces what it placed', toolName: 'manage_audio', arguments: { action: 'compile_acoustics', ...REGION, folder: FOLDER, cellSize: 20 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.removed', gte: 2, label: 'the first compile\'s volumes removed' },
    { path: 'structuredContent.result.notRemoved', length: 0, label: 'and none of them kept' },
    { path: 'structuredContent.result.proof.verdict', equals: 'limited', label: 'and the proof still holds' },
  ] },
  { scenario: 'Setup: a Reverb Effect copied to where another prefix\'s would go', toolName: 'manage_asset', arguments: { action: 'duplicate', sourcePath: `${FOLDER}/RE_${PREFIX}_Room1`, destinationPath: `${FOLDER}/RE_${PREFIX}Other_Room1` }, expected: 'success' },
  { scenario: 'ERROR: a compile refuses a Reverb Effect it did not make', toolName: 'manage_audio', arguments: { action: 'compile_acoustics', ...BOX, prefix: `${PREFIX}Other`, folder: FOLDER, cellSize: 20 }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'READ: the audit passes on what was placed', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', ...BOX, cellSize: 20 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'limited', label: 'no rule missed beyond the plate\'s reach' },
  ] },
  { scenario: 'READ: the audit with its air, rays and rooms spelled out', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', ...BOX, cellSize: 20, temperature: 20, humidity: 50, rays: 4000, imageOrder: 2, mergeRatio: 0.6, minRoomVolume: 4 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'limited', label: 'as with the defaults' },
  ] },
  { scenario: 'Setup: one room\'s volume taken away', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${PREFIX}_Room1` }, expected: 'success' },
  { scenario: 'READ: the audit finds the uncovered room', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', ...BOX, cellSize: 20 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'a rule missed' },
  ] },
  { scenario: 'Setup: a closet beside room A', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG, 'mcp.placement.ok'] }, actors: CLOSET }, expected: 'success' },
  { scenario: 'WRITE: a rerun that reads the closet, which never had a volume, goes ahead', toolName: 'manage_audio', arguments: { action: 'compile_acoustics', ...REGION, folder: FOLDER, cellSize: 20, minRoomVolume: 1 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rooms', includesObject: { outdoors: false, receivers: 0 }, label: 'the closet is read as a room too small for a receiver' },
    { path: 'structuredContent.result.volumes', minLength: 2, label: 'the rooms it reads get their volumes' },
    { path: 'structuredContent.result.removed', gte: 1, label: 'the earlier volume replaced' },
    { path: 'structuredContent.result.proof.rules', includesObject: { rule: 'decay', unchecked: true }, label: 'the closet reported unchecked' },
  ] },
  { scenario: 'ERROR: no region', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', cellSize: 20 }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'ERROR: an unknown surface', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', ...BOX, surfaces: { Cube: 'marshmallow' } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a surface with a negative density', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', ...BOX, surfaces: { Cube: { absorption: [0.1, 0.1, 0.1, 0.1, 0.1, 0.1], density: -1 } } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: fewer rays than the least', toolName: 'manage_audio', arguments: { action: 'audit_acoustics', ...BOX, rays: 100 }, expected: 'error|OUT_OF_RANGE|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the volumes', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireAcoustics:${PREFIX}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the reverbs', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('compile-acoustics', testCases, {});
