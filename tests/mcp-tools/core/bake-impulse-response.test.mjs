#!/usr/bin/env node
// manage_audio bake_impulse_response and audit_impulse_response: two 6 x 5 x 3 m rooms of engine cubes joined by a
// 1 x 2 m doorway, high above the level, floored with carpet and ceiled with acoustic tile. Each room's impulse
// response is synthesized from its tracing and played through the engine's own convolution reverb, which must play
// every band's decay, the clarity, the level and the first reflection as traced; the audit then fails coverage once
// one room's volume is gone. The rooms' algorithmic reverb is compiled first (compile_acoustics), as a designer may
// have it before baking: the baked rooms' volumes go over those, so the convolution is what plays with no tie.
// Needs a running audio device (the convolution maps its channels with the mixer's).
// (tests/mcp-tools/core/bake-impulse-response.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPBakeRoomsTag_${ts}`;
const PREFIX = `MCPConvolution${ts}`;
const FOLDER = `/Game/MCPTest_Convolution_${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
const piece = (name, x0, x1, y0, y1, z0, z1) => ({
  actorName: `MCP_BakeRooms${name}_${ts}`,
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
const REGION = { center: { x: 90610, y: 90250, z: 5150 }, size: { x: 1600, y: 900, z: 700 }, yaw: 0, cellSize: 20, surfaces: { Floor: 'carpet', Ceiling: 'acoustic' } };
const OPTIONS = { temperature: 20, humidity: 50, rays: 4000, imageOrder: 2, mergeRatio: 0.6, minRoomVolume: 4 };

const testCases = [
  { scenario: 'Setup: two rooms and a doorway between them', toolName: 'control_actor', arguments: { action: 'spawn_batch', defaults: { classPath: CUBE, tags: [TAG, 'mcp.placement.ok'] }, actors: SCENE }, expected: 'success' },
  { scenario: 'Setup: the rooms\' reverb compiled first, under a prefix of its own', toolName: 'manage_audio', arguments: { action: 'compile_acoustics', ...REGION, prefix: `${PREFIX}Plate`, folder: `${FOLDER}/Plate` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: 'structuredContent.result.reverbEffects', length: 2, label: 'a reverb a room' }] },
  { scenario: 'WRITE: each room baked and played through the engine\'s convolution, its air, rays and rooms spelled out', toolName: 'manage_audio', arguments: { action: 'bake_impulse_response', ...REGION, ...OPTIONS, prefix: PREFIX, folder: FOLDER }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rooms', length: 3, label: 'two rooms beside the air round them' },
    { path: 'structuredContent.result.impulseResponses', length: 2, label: 'an impulse response a room' },
    { path: 'structuredContent.result.submixes', length: 2, label: 'and a submix running it' },
    { path: 'structuredContent.result.volumes', minLength: 2, label: 'volumes sending to them' },
    { path: 'structuredContent.result.rooms.1.played.t30.3', gte: 0.3, label: 'the played response rings' },
    { path: 'structuredContent.result.proof.verdict', equals: 'pass', label: 'every band, the clarity, the level and the onset as traced, over the reverb volumes compiled first with no tie' },
  ] },
  { scenario: 'READ: the audit passes on what was baked', toolName: 'manage_audio', arguments: { action: 'audit_impulse_response', ...REGION }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'every rule holds' },
  ] },
  { scenario: 'READ: the audit with its air, rays and rooms spelled out', toolName: 'manage_audio', arguments: { action: 'audit_impulse_response', ...REGION, ...OPTIONS }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'pass', label: 'as with the defaults' },
  ] },
  { scenario: 'Setup: one room\'s volume taken away', toolName: 'control_actor', arguments: { action: 'delete', actorName: `${PREFIX}_Room1` }, expected: 'success' },
  { scenario: 'READ: the audit finds the uncovered room', toolName: 'manage_audio', arguments: { action: 'audit_impulse_response', ...REGION }, expected: 'success', assertions: [
    { path: 'structuredContent.result.audit.verdict', equals: 'fail', label: 'a rule missed' },
  ] },
  { scenario: 'ERROR: no region', toolName: 'manage_audio', arguments: { action: 'audit_impulse_response', yaw: 0 }, expected: 'error|MISSING_REQUIRED_PARAMETER' },
  { scenario: 'Cleanup: the volumes', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireConvolution:${PREFIX}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the reverb volumes', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `EngineWireAcoustics:${PREFIX}Plate` }, expected: 'success|not found' },
  { scenario: 'Cleanup: the impulse responses, presets and submixes', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('bake-impulse-response', testCases, {});
