#!/usr/bin/env node
// control_actor set_transform's walk check: a room of floor and four walls with a door, and three boxes moved into it
// with actors. Laid so a plant is boxed into a corner by two shelves, the reply names the plant as cut off from the
// door on the level's nav agent and points to compile_interior; laid along the walls with room to pass, nothing is cut
// off; walkCheck false leaves the check out. (tests/mcp-tools/core/set-transform-walk.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const O = 62000; // far from everything else
const TAG = `MCPWalk_${ts}`;
const n = (s) => `Walk${s}_${ts}`;
const CUBE = '/Engine/BasicShapes/Cube.Cube';
const box = (name, x, y, z, sx, sy, sz) => ({ meshPath: CUBE, actorName: n(name), location: [O + x, O + y, z], scale: [sx, sy, sz], tags: [TAG] });
// The room: x 0..500, y 0..400, floor top at 0, walls 20 thick and 250 tall, a 120 cm door in the y = 0 wall at x 200..320.
const room = [
  box('Floor', 250, 200, -50, 7, 6, 1),
  box('WallN', 250, 410, 125, 5.4, 0.2, 2.5), box('WallW', -10, 200, 125, 0.2, 4, 2.5), box('WallE', 510, 200, 125, 0.2, 4, 2.5),
  box('WallS1', 95, -10, 125, 2.1, 0.2, 2.5), box('WallS2', 420, -10, 125, 2.0, 0.2, 2.5),
  box('Plant', 250, -300, 40, 0.6, 0.6, 0.8), box('ShelfA', 400, -300, 40, 0.85, 0.4, 0.8), box('ShelfB', 550, -300, 40, 0.4, 1.2, 0.8),
];
const at = (name, x, y) => ({ actorName: n(name), location: [O + x, O + y, 40] });

const testCases = [
  { scenario: 'Setup: the room and three boxes outside it', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', actors: room, report: 'failures' }, expected: 'success' },
  { scenario: 'WALK: a plant boxed into a corner by two shelves is named cut off', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Plant', 40, 360), at('ShelfA', 42.5, 300), at('ShelfB', 110, 340)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 3, label: 'three pieces walked to' },
    { path: 'structuredContent.result.walk.cutOff', includes: n('Plant'), label: 'the plant cut off' },
    { path: 'structuredContent.result.walk.reached', equals: 2, label: 'the shelves reached' },
    { path: 'structuredContent.result.walk.fix', exists: true, label: 'the layout engine named' },
  ] },
  { scenario: 'WALK: laid along the walls with room to pass, nothing cut off', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Plant', 450, 350), at('ShelfA', 42.5, 360), at('ShelfB', 480, 150)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 3, label: 'three pieces walked to' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'none cut off' },
    { path: 'structuredContent.result.walk.fix', exists: false, label: 'nothing to fix' },
  ] },
  { scenario: 'WALK: walkCheck false leaves it out', toolName: 'control_actor', arguments: { action: 'set_transform', walkCheck: false, actors: [at('Plant', 40, 360), at('ShelfA', 42.5, 300), at('ShelfB', 110, 340)] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.walk', exists: false, label: 'not checked' },
  ] },
  { scenario: 'Cleanup: the room', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('set-transform-walk', testCases);
