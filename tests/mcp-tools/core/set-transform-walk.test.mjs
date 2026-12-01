#!/usr/bin/env node
// control_actor set_transform's walk check: a room of floor and four walls with a door, and three boxes moved into it
// with actors. Laid so a plant is boxed into a corner by two shelves, one set facing the other, the reply names both as cut off from the
// door on the level's nav agent and points to compile_interior; laid along the walls with room to pass, nothing is cut
// off; shelves moved in front of a plant left standing name the plant, with the compile_interior call that lays all three;
// walkCheck false leaves the check out; a chair pulled up to a desk, at its front or its long side, is reached at its side, and one set facing a tall shelf is not; a short wall end beside
// them, taller than any piece, is not asked; the fixCall keeps the layout's wall place and relations, and
// run as given it lays all three walked to with its door read from the walls; a shelf flush to a wall with its front
// along it is reached as compile_interior judges it. Each piece is judged at its
// front (+X), unless its access is declared: a stool declared used at its side is walked to there at a tall shelf, the
// declaration stays for the next move, a chair declared used at its front is cut off at the desk, and cleared it is
// judged by shape again. (tests/mcp-tools/core/set-transform-walk.test.mjs)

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
  box('Plant', 250, -300, 40, 0.6, 0.6, 0.8), box('ShelfA', 400, -300, 40, 0.85, 0.4, 0.8), box('ShelfB', 550, -300, 90, 0.4, 1.2, 1.8),
  box('Desk', 700, -300, 40, 0.6, 1.2, 0.8), box('Chair', 850, -300, 40, 0.5, 0.5, 0.8),
];
const at = (name, x, y, yaw = 0) => ({ actorName: n(name), location: [O + x, O + y, name === 'ShelfB' ? 90 : 40], rotation: [0, yaw, 0] }); // ShelfB is a tall shelf, the rest 80 cm

const testCases = [
  { scenario: 'Setup: the room and three boxes outside it', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', actors: room, report: 'failures' }, expected: 'success' },
  { scenario: 'WALK: a plant boxed into a corner by two shelves is named cut off', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Plant', 40, 360), at('ShelfA', 42.5, 300), at('ShelfB', 110, 340)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 3, label: 'three pieces walked to' },
    { path: 'structuredContent.result.walk.cutOff', includes: n('Plant'), label: 'the plant cut off' },
    { path: 'structuredContent.result.walk.cutOff', includes: n('ShelfA'), label: 'the shelf set facing the other shelf cut off at its front' },
    { path: 'structuredContent.result.walk.reached', equals: 1, label: 'the open shelf reached' },
    { path: 'structuredContent.result.walk.fix', exists: true, label: 'the layout engine named' },
    { path: `structuredContent.result.walk.cutOffWhy.${n('ShelfA')}`, equals: `${n('ShelfB')} stands at its front`, label: 'why the shelf is cut off' },
    { path: 'structuredContent.result.receipt.warnings', exists: false, label: 'no nav setup noise in the reply' },
  ] },
  { scenario: 'WALK: laid along the walls with room to pass, nothing cut off', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Plant', 450, 350, 180), at('ShelfA', 42.5, 360), at('ShelfB', 480, 150, 180)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 3, label: 'three pieces walked to' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'none cut off' },
    { path: 'structuredContent.result.walk.fix', exists: false, label: 'nothing to fix' },
  ] },
  { scenario: 'WALK: two shelves moved in front of a plant left standing name the plant', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('ShelfA', 250, 200), at('ShelfB', 400, 340, 180)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 3, label: 'the plant among them walked to too' },
    { path: 'structuredContent.result.walk.cutOff', includes: n('Plant'), label: 'the plant shut in' },
    { path: 'structuredContent.result.walk.reached', equals: 2, label: 'the shelves reached' },
    { path: 'structuredContent.result.walk.fixCall.action', equals: 'compile_interior', label: 'a compile_interior call' },
    { path: 'structuredContent.result.walk.fixCall.roomActor', equals: n('Floor'), label: 'on the floor they stand on' },
    { path: 'structuredContent.result.walk.fixCall.items', length: 3, label: 'every piece asked' },
    { path: 'structuredContent.result.walk.fixCall.doors', exists: false, label: 'the doors left to the room, read from its walls' },
    { path: 'structuredContent.result.walk.fixCall.items.1.place', equals: 'wall', label: 'the shelf on the north wall kept at a wall' },
    { path: 'structuredContent.result.walk.fixCall.items.0.place', exists: false, label: 'the shelf in the middle not' },
    { path: 'structuredContent.result.walk.fixCall.items.2.access', exists: false, label: 'the plant set against the shelf, which faces away, walked to at its front' },
    { path: 'structuredContent.result.walk.fixCall.relations', includes: `${n('Plant')} facing ${n('ShelfB')}`, label: 'the plant kept facing the shelf' },
    { path: 'structuredContent.result.walk.fixCall.relations', length: 1, label: 'not asked to stay against it, nor anything else' },
  ] },
  { scenario: 'FIX: the fixCall run as given lays all three walked to, its door read from the walls', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: n('Floor'),
    items: [{ name: n('ShelfA'), actor: n('ShelfA') }, { name: n('ShelfB'), actor: n('ShelfB'), place: 'wall' }, { name: n('Plant'), actor: n('Plant') }],
    relations: [`${n('Plant')} facing ${n('ShelfB')}`] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomDoorsFromWalls', length: 1, label: 'one door, the gap in the south wall' },
    { path: 'structuredContent.result.roomDoorsFromWalls.0.widthCm', equals: 120, label: 'as wide as the gap' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'WALK: laid by it, nothing is cut off', toolName: 'control_actor', arguments: { action: 'set_transform', actorNames: [n('ShelfA'), n('ShelfB'), n('Plant')], offset: [0, 0, 0] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'none cut off' },
    { path: 'structuredContent.result.walk.declared', equals: 3, label: 'each piece carries the access it was laid with' },
  ] },
  { scenario: 'WALK: a shelf flush to a wall, its front along it, is walked to as compile_interior judges it', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('ShelfA', 20, 187.5, 90), at('ShelfB', 400, 200, 180), at('Plant', 300, 300, 270)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'none cut off' },
  ] },
  { scenario: 'WALK: walkCheck false leaves it out', toolName: 'control_actor', arguments: { action: 'set_transform', walkCheck: false, actors: [at('Plant', 40, 360), at('ShelfA', 42.5, 300), at('ShelfB', 110, 340)] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.walk', exists: false, label: 'not checked' },
  ] },
  { scenario: 'WALK: a chair pulled up to a desk, front to front, is walked to at its side', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Desk', 200, 200), at('Chair', 265, 200, 180)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 2, label: 'desk and chair walked to' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'neither cut off' },
  ] },
  { scenario: 'WALK: a chair pulled up to the long side of a desk is walked to at its side', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Desk', 200, 200), at('Chair', 200, 295, 270)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 2, label: 'desk and chair walked to' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'neither cut off' },
  ] },
  { scenario: 'WALK: the chair set as close facing the tall shelf is judged at its front, and cut off', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Desk', 200, 100), at('ShelfB', 450, 200, 180), at('Chair', 405, 200, 0)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.cutOff', includes: n('Chair'), label: 'the chair cut off' },
    { path: `structuredContent.result.walk.cutOffWhy.${n('Chair')}`, equals: `${n('ShelfB')} stands at its front`, label: 'the shelf at its front' },
  ] },
  { scenario: 'Setup: a short wall end beside the desk, narrower than it but taller', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', actors: [box('Stub', 200, 110, 125, 0.8, 0.2, 2.5)], report: 'failures' }, expected: 'success' },
  { scenario: 'WALK: the wall end is no piece to walk to', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Desk', 200, 200), at('Chair', 265, 200, 180)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.checked', equals: 2, label: 'desk and chair walked to, the wall end not asked' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'neither cut off' },
  ] },
  // Declared access: how a piece is used wins over its shape, on this move and the next (the desk kept clear of the wall end).
  { scenario: 'WALK: a stool declared used at its side, at the tall shelf as at a bar table, is walked to at its side', toolName: 'control_actor', arguments: { action: 'set_transform', access: { [n('Chair')]: 'side' }, actors: [at('Desk', 150, 300), at('ShelfB', 450, 200, 180), at('Chair', 405, 200, 0)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.declared', equals: 2, label: 'the stool and the shelf compile_interior laid judged as declared' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'none cut off' },
    { path: 'structuredContent.result.accessNotMoved', exists: false, label: 'declared on a moved piece' },
  ] },
  { scenario: 'WALK: the declaration stays on it for the next move', toolName: 'control_actor', arguments: { action: 'set_transform', actors: [at('Desk', 150, 300), at('ShelfB', 450, 200, 180), at('Chair', 405, 200, 0)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.declared', equals: 2, label: 'still declared' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'none cut off' },
  ] },
  { scenario: 'WALK: a chair declared used at its front, set front to front with the desk, is cut off', toolName: 'control_actor', arguments: { action: 'set_transform', access: { [n('Chair')]: 'front', [n('Plant')]: 'side' }, actors: [at('Desk', 200, 200), at('Chair', 265, 200, 180)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.cutOff', includes: n('Chair'), label: 'the chair cut off' },
    { path: `structuredContent.result.walk.cutOffWhy.${n('Chair')}`, equals: `${n('Desk')} stands at its front`, label: 'the desk at its front' },
    { path: 'structuredContent.result.accessNotMoved', includes: n('Plant'), label: 'a piece not moved named, not declared' },
    { path: 'structuredContent.result.walk.fixCall.items.1.access', exists: false, label: 'the fix keeps it walked to at its front' },
  ] },
  { scenario: 'WALK: cleared, it is judged by shape again: pulled up to the desk, at its side', toolName: 'control_actor', arguments: { action: 'set_transform', access: { [n('Chair')]: 'shape' }, actors: [at('Desk', 200, 200), at('Chair', 265, 200, 180)] }, expected: 'success', timeoutMs: 60000, assertions: [
    { path: 'structuredContent.result.walk.declared', equals: 0, label: 'nothing declared' },
    { path: 'structuredContent.result.walk.cutOff', length: 0, label: 'neither cut off' },
  ] },
  { scenario: 'ERROR: an access that is no way of use', toolName: 'control_actor', arguments: { action: 'set_transform', access: { [n('Chair')]: 'top' }, actors: [at('Chair', 265, 200, 180)] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the room', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: TAG }, expected: 'success' },
];

runToolTests('set-transform-walk', testCases);
