#!/usr/bin/env node
// Looks judged as a runner goes, not as a call: a script's expectation and step, and a Play test generated from a call's
// expect, each draw the look in an engine frame that captured the real-time sky light whole for it, once the worlds
// have ticked (McpLookFrameSky.cpp). They agree with the look kept by a call. The script builds its assertion as it
// runs, so nothing in the call names the look and only the script's own wait for the frame holds it. Needs an editor
// that renders; near the player start, so World Partition streams the actors into Play.

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `MCPRunnerLookTag_${ts}`;
const FLOOR = `MCP_RunnerLookFloor_${ts}`;
const TABLE = `MCP_RunnerLookTable_${ts}`;
const LAMP = `MCP_RunnerLookLamp_${ts}`;
const CAMERA = `MCP_RunnerLookCam_${ts}`;
const LOOK = `RunnerLook_${ts}`;
// Split so that no string the call is given names the assertion's operator.
const SPLIT_EXPECT = `(expect (+ "${CAMERA} looks" "Like ${LOOK} within 0.02"))`;

const testCases = [
  { scenario: 'Setup: a floor and a table on it', toolName: 'control_actor', arguments: { action: 'spawn', defaults: { classPath: '/Engine/BasicShapes/Cube', tags: [TAG] }, actors: [
    { actorName: FLOOR, location: { x: 1500, y: 1500, z: 0 }, scale: [10, 10, 0.2] },
    { actorName: TABLE, location: { x: 1500, y: 1500, z: 50 }, scale: [2, 1, 0.8] },
  ] }, expected: 'success' },
  { scenario: 'Setup: a lamp on the table', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: LAMP, location: { x: 1500, y: 1500, z: 115 }, scale: [0.3, 0.3, 0.5], tags: [TAG] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'Setup: a camera on the table', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.CameraActor', actorName: CAMERA, location: { x: 1000, y: 1500, z: 250 }, rotation: { pitch: -15, yaw: 0, roll: 0 }, tags: [TAG] }, options: { generateTest: false }, expected: 'success' },
  { scenario: 'CREATE: the camera\'s look is kept by a call', toolName: 'inspect', arguments: { action: 'capture_look', name: LOOK, camera: CAMERA, width: 256 }, expected: 'success' },

  { scenario: 'READ: a script\'s expectation built as it runs judges the look as a call does', toolName: 'system_control', arguments: { action: 'run_script', script: `${SPLIT_EXPECT}\n(return "held")` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.returned', equals: 'held', label: 'the expectation held' },
  ] },
  { scenario: 'READ: a script\'s step that draws the look reads what a call reads', toolName: 'system_control', arguments: { action: 'run_script', script: `(let d (inspect.diff_look :name "${LOOK}"))\n${SPLIT_EXPECT}\n(return d.verdict)` }, expected: 'success', timeoutMs: 300000, assertions: [
    { path: 'structuredContent.result.returned', equals: 'same', label: 'the step\'s look is the kept one' },
  ] },

  // A Play test generated from a call's looksLike: judged in the running game at every sample.
  { scenario: 'CREATE: the lamp is set in place, and the look it keeps becomes a Play test', toolName: 'control_actor', arguments: { action: 'set_transform', actorName: LAMP, location: { x: 1500, y: 1500, z: 115 } }, options: { expect: [`${CAMERA} looksLike ${LOOK} within 0.05`] }, expected: 'success', timeoutMs: 300000, captureResult: { key: 'lookTest', fromField: 'receipt.playTest.id' }, assertions: [
    { path: 'structuredContent.receipt.expectations.0.verdict', equals: 'ok', label: 'the look holds in the editor' },
    { path: 'structuredContent.receipt.playTest.expect.0', equals: `${CAMERA} looksLike ${LOOK} within 0.05`, label: 'the look is the test' },
  ] },
  { scenario: 'RUN: the look holds in the running game at every sample', toolName: 'control_editor', arguments: { action: 'run_play_tests', ids: ['${captured:lookTest}'], holdSeconds: 1, fps: 10 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: 'structuredContent.result.results.0.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.results.0.assertions.0.verdict', equals: 'ok', label: 'held at every sample' },
    { path: 'structuredContent.result.results.0.assertions.0.samples', gte: 2, label: 'judged at several game times' },
  ] },

  { scenario: 'DELETE: the look test', toolName: 'control_editor', arguments: { action: 'delete_play_test', id: '${captured:lookTest}' }, expected: 'success' },
  { scenario: 'DELETE: the kept look', toolName: 'inspect', arguments: { action: 'delete_look', name: LOOK }, expected: 'success' },
  { scenario: 'DELETE: the scene by its tag', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('runner-looks', testCases, {});
