#!/usr/bin/env node
// build_environment compile_interior and audit_interior: a 5 m x 4 m bedroom with a door is furnished with a bed and a
// wardrobe against the walls, a desk with a chair facing it and a lamp on it, and a plant already in the level put in a
// corner; CP-SAT keeps the door clear and a walkway before every piece, Unreal's nav mesh walks to each from the door,
// and audit_interior proves it. A room split by a wall with one gap is furnished so that the nav mesh reaches every
// piece through the gap. A coffee table lower than the agent is reached at its side, where the floor rises toward it. A wardrobe
// pushed into the doorway fails the doors rule, furnishing again lays the same pieces rather than doubling them, a room
// too small for what is asked is proved impossible with the conflicting rule named, a vase on a book on a desk named top
// first stands supported, a chair 90 cm before a table that holds only on finer nav cells names them and is laid on
// them, and bad requests (two items each on the other) are refused. A chair with its front against a table is audited at
// its front when asked or declared so, at any side otherwise. An armchair walked to at its front within 70 cm of
// the table it faces comes back impossible with its nearest rooms (corrections): near loosened by a walkway, then walked
// to at a side, each laid and walked on the nav mesh, and the first laid as its call asks.
// (tests/mcp-tools/world/compile-interior.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const x0 = 500000, y0 = 500000;
const N = (name) => `${name}_${ts}`;
const CUBE = '/Engine/BasicShapes/Cube';
const room = { min: { x: x0, y: y0, z: 0 }, max: { x: x0 + 500, y: y0 + 400, z: 280 } };
const doors = [{ at: [x0, y0 + 200], widthCm: 90 }];
const items = [
  { name: N('Bed'), mesh: CUBE, size: { x: 200, y: 160, z: 50 }, place: 'wall' },
  { name: N('Wardrobe'), mesh: CUBE, size: { x: 60, y: 120, z: 200 }, place: 'wall' },
  { name: N('Desk'), mesh: CUBE, size: { x: 60, y: 120, z: 75 }, place: 'wall' },
  { name: N('Chair'), mesh: CUBE, size: { x: 50, y: 50, z: 45 }, access: false },
  { name: N('Lamp'), mesh: '/Engine/BasicShapes/Cylinder', size: { x: 20, y: 20, z: 40 }, on: N('Desk') },
  { name: N('Plant'), actor: N('Plant'), place: 'corner', access: false },
];
const relations = [`${N('Chair')} facing ${N('Desk')}`, `${N('Chair')} near ${N('Desk')} within 30`];
const furnish = { action: 'compile_interior', room, doors, items, relations, seed: 2 };

const testCases = [
  { scenario: 'Setup: a plant already in the level, outside the room', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: N('Plant'), location: { x: x0 - 1000, y: y0, z: 50 }, scale: { x: 0.4, y: 0.4, z: 1 } }, expected: 'success' },
  { scenario: 'DRY RUN: a layout, nothing laid', toolName: 'build_environment', arguments: { ...furnish, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.verdict', equals: 'not_run', label: 'nothing to prove' },
    { path: 'structuredContent.result.placed', length: 6, label: 'every piece planned' },
  ] },
  { scenario: 'COMPILE: the room furnished and proved', toolName: 'build_environment', arguments: furnish, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.doors.failed', equals: 0, label: 'the door is clear' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every piece walked to from the door on the nav mesh' },
    { path: 'structuredContent.result.proof.rules.reach.checked', gte: 4, label: 'every floor piece checked' },
    { path: 'structuredContent.result.proof.navmesh.walkwayCm', gte: 110, label: 'the walkway the default nav agent walks through (six nav cells: 114 cm on 19 cm cells, 113 on the 18.87 cm cells of 5.8.4)' },
    { path: 'structuredContent.result.navmesh.rounds', gte: 1, label: 'the nav mesh was in the loop' },
    { path: 'structuredContent.result.navmesh.unreached', length: 0, label: 'nothing left cut off' },
    { path: 'structuredContent.result.proof.rules.overlap.failed', equals: 0, label: 'nothing overlaps' },
    { path: 'structuredContent.result.proof.rules.supported.failed', equals: 0, label: 'the lamp stands on the desk' },
    { path: 'structuredContent.result.proof.rules.relations.failed', equals: 0, label: 'the chair faces the desk, near it' },
    { path: 'structuredContent.result.proof.walkableShare', gte: 0.5, label: 'most of the floor walked' },
    { path: 'structuredContent.result.placed.4.location.2', approximately: 95, tolerance: 2, label: 'the lamp on the desk top (its pivot mid-height, 75 + 20)' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
    { path: 'structuredContent.result.timing.deadlineSeconds', equals: 128, label: 'one deadline: three 20 s budgets, 60 s of corrections, 3 s for the lamp, 5 s of nav builds' },
    { path: 'structuredContent.result.timing.seconds', lte: 128, label: 'held' },
    { path: 'structuredContent.result.timing.redone', equals: 0, label: 'the room stood still while it was solved' },
    { path: 'structuredContent.result.timing.gameThread.hops', gte: 2, label: 'the nav mesh built back on the game thread in hops' },
    { path: 'structuredContent.result.timing.gameThread.maxHopMs', lte: 50, label: 'none holding the editor over 50 ms' },
  ] },
  { scenario: 'AUDIT: the room as it stands passes', toolName: 'build_environment', arguments: { action: 'audit_interior', room, doors, relations: [`${N('Lamp')} on ${N('Desk')}`, ...relations] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.pieces', equals: 6, label: 'every piece laid' },
    { path: 'structuredContent.result.rules.relations.checked', equals: 3, label: 'each relation judged' },
  ] },
  { scenario: 'Setup: the wardrobe pushed into the doorway', toolName: 'control_actor', arguments: { action: 'set_actor_location', actorName: N('Wardrobe'), location: { x: x0 + 40, y: y0 + 200, z: 0 } }, expected: 'success' },
  { scenario: 'AUDIT: the door is blocked', toolName: 'build_environment', arguments: { action: 'audit_interior', room, doors }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.doors.failed', gte: 1, label: 'on doors' },
    { path: 'structuredContent.result.rules.reach.failed', gte: 1, label: 'and the nav mesh finds the room shut' },
  ] },
  { scenario: 'COMPILE: furnished again, the same pieces', toolName: 'build_environment', arguments: furnish, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved again' },
  ] },
  { scenario: 'AUDIT: no piece doubled', toolName: 'build_environment', arguments: { action: 'audit_interior', room, doors }, expected: 'success', assertions: [
    { path: 'structuredContent.result.pieces', equals: 6, label: 'still six' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'AUDIT: judged with a 2 m walkway, a shallower door clearance and the desk reached at its front', toolName: 'build_environment', arguments: { action: 'audit_interior', room, doors, walkwayCm: 200, doorClearanceCm: 60, frontAccess: [N('Desk')] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.navmesh.walkwayCm', gte: 200, label: 'walked no narrower than asked' },
    { path: 'structuredContent.result.pieces', equals: 6, label: 'the same six judged' },
    { path: 'structuredContent.result.rules.doors.checked', gte: 1, label: 'the door judged' },
  ] },
  { scenario: 'ERROR: frontAccess names no actor', toolName: 'build_environment', arguments: { action: 'audit_interior', room, doors, frontAccess: [N('NoSuchPiece')] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Setup: a floor slab for a room of its own (6 m x 5 m, its top at 0)', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: N('Floor'), location: { x: x0 + 7300, y: y0 + 250, z: -10 }, scale: { x: 6, y: 5, z: 0.2 } }, expected: 'success' },
  { scenario: 'DRY RUN: the room on the slab, 2.6 m high, a 1.5 m walkway, 1.2 m kept clear at the door, no nav rounds, a 4 s budget', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Floor'), heightCm: 260, walkwayCm: 150, doorClearanceCm: 120, navRounds: 0, budgetSeconds: 4,
    doors: [{ at: [x0 + 7000, y0 + 250], widthCm: 100 }], items: [
      { name: N('SlabShelf'), mesh: CUBE, size: { x: 40, y: 120, z: 180 }, place: 'wall' }, { name: N('SlabCabinet'), mesh: CUBE, size: { x: 50, y: 100, z: 90 }, place: 'wall' }], dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.navmesh.rounds', equals: 0, label: 'the nav mesh skipped' },
    { path: 'structuredContent.result.navmesh.walkwayCm', gte: 150, label: 'the walkway as asked or wider' },
    { path: 'structuredContent.result.placed', length: 2, label: 'both planned' },
  ] },
  { scenario: 'AUDIT: the slab room, nothing laid on it', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Floor'), heightCm: 260 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.pieces', equals: 0, label: 'no piece on it' },
    { path: 'structuredContent.result.verdict', equals: 'inconclusive', label: 'nothing to judge' },
  ] },
  { scenario: 'ERROR: a roomActor the level has not', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('NoFloor') }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: a wall across a second room, a 1.3 m gap at one end (the default nav agent walks through 1.14 m)', toolName: 'control_actor', arguments: { action: 'spawn', classPath: CUBE, actorName: N('Split'), location: { x: x0 + 4300, y: y0 + 135, z: 100 }, scale: { x: 0.2, y: 2.7, z: 2 } }, expected: 'success' },
  { scenario: 'COMPILE: the split room, every piece walked to through the gap', toolName: 'build_environment', arguments: { action: 'compile_interior', room: { min: { x: x0 + 4000, y: y0, z: 0 }, max: { x: x0 + 4600, y: y0 + 400, z: 280 } },
    doors: [{ at: [x0 + 4000, y0 + 100] }], obstacles: [N('Split')], items: [
      { name: N('Sofa'), mesh: CUBE, size: { x: 90, y: 200, z: 80 }, place: 'wall' }, { name: N('Shelf'), mesh: CUBE, size: { x: 40, y: 120, z: 180 }, place: 'wall' },
      { name: N('Cabinet'), mesh: CUBE, size: { x: 50, y: 100, z: 90 }, place: 'corner' }], seed: 3 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.navmesh.unreached', length: 0, label: 'the nav mesh reaches every piece' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'proved on the nav mesh' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'IMPOSSIBLE: two 1.8 m pieces in a 3.5 by 3 m room (each alone fits with room to stand beside it)', toolName: 'build_environment', arguments: { action: 'compile_interior', room: { min: { x: x0 + 2000, y: y0, z: 0 }, max: { x: x0 + 2350, y: y0 + 300, z: 280 } }, doors: [{ at: [x0 + 2000, y0 + 150] }], items: [
    { name: N('BoxA'), mesh: CUBE, size: { x: 180, y: 180, z: 50 }, access: false }, { name: N('BoxB'), mesh: CUBE, size: { x: 180, y: 180, z: 50 }, access: false }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'proved impossible' },
    { path: 'structuredContent.result.conflict', includes: 'no two pieces share floor', label: 'fit named' },
    { path: 'structuredContent.result.corrections', length: 0, label: 'no correction: fit is never loosened' },
    { path: 'structuredContent.result.verdict', equals: 'not_run', label: 'nothing laid' },
  ] },
  { scenario: 'COMPILE: a two-level stack named top first (a vase on a book on a desk) stands supported', toolName: 'build_environment', arguments: { action: 'compile_interior', room: { min: { x: x0 + 6000, y: y0, z: 0 }, max: { x: x0 + 6400, y: y0 + 300, z: 280 } },
    doors: [{ at: [x0 + 6000, y0 + 150] }], items: [
      { name: N('Vase'), mesh: '/Engine/BasicShapes/Cylinder', size: { x: 15, y: 15, z: 30 }, on: N('Book') }, { name: N('Book'), mesh: CUBE, size: { x: 25, y: 30, z: 6 }, on: N('Table') },
      { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }], seed: 4 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.proof.rules.supported.failed', equals: 0, label: 'the vase on the book, the book on the table' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'ERROR: two items each on the other', toolName: 'build_environment', arguments: { ...furnish, items: [{ name: N('LoopA'), mesh: CUBE, size: { x: 20, y: 20, z: 20 }, on: N('LoopB') }, { name: N('LoopB'), mesh: CUBE, size: { x: 20, y: 20, z: 20 }, on: N('LoopA') }], relations: [] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a layoutHint corner outside the room', toolName: 'build_environment', arguments: { ...furnish, dryRun: true, layoutHint: [{ name: N('Bed'), turn: 0, corner: [100000, 0] }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: near within farther than 100000 cm', toolName: 'build_environment', arguments: { ...furnish, dryRun: true, relations: [`${N('Chair')} near ${N('Desk')} within 1e9`] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a seed past a 32-bit whole number', toolName: 'build_environment', arguments: { ...furnish, dryRun: true, seed: 2 ** 40 }, expected: 'error|OUT_OF_RANGE|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a brief of more than 64 rules, nothing pinned', toolName: 'build_environment', arguments: { ...furnish, dryRun: true, brief: { relations: Array.from({ length: 65 }, (_, i) => `${N('Chair')} near ${N('Desk')} within ${i + 1}`) } }, expected: 'error|INVALID_ARGUMENT' },
  // A floor wider than its walls (as a level's floor slab runs under them): roomActor takes the room inside the walls.
  { scenario: 'Setup: a floor slab with walls standing on it, a 1.2 m door in the south wall', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', report: 'failures', actors: [
    { meshPath: `${CUBE}.Cube`, actorName: N('Slab'), location: [x0 + 8250, y0 + 200, -50], scale: [6, 5, 1], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('WallN'), location: [x0 + 8250, y0 + 410, 125], scale: [5.4, 0.2, 2.5], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('WallW'), location: [x0 + 7990, y0 + 200, 125], scale: [0.2, 4, 2.5], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('WallE'), location: [x0 + 8510, y0 + 200, 125], scale: [0.2, 4, 2.5], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('WallS1'), location: [x0 + 8090, y0 - 10, 125], scale: [2.2, 0.2, 2.5], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('WallS2'), location: [x0 + 8415, y0 - 10, 125], scale: [1.9, 0.2, 2.5], tags: ['mcp.interior'] }] }, expected: 'success' },
  // A coffee table 45 cm high (over the agent's 35 cm step, under its height) against the north wall, an armchair at its
  // corner: beside the table the nav mesh's floor rises toward its top, and that floor is still where a person stands.
  { scenario: 'Setup: a coffee table against the north wall, an armchair at its corner', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', report: 'failures', actors: [
    { meshPath: `${CUBE}.Cube`, actorName: N('CoffeeTable'), location: [x0 + 8250, y0 + 345, 22.5], scale: [0.6, 1.1, 0.45], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('Seat'), location: [x0 + 8177.5, y0 + 267.5, 45], scale: [0.85, 0.85, 0.9], tags: ['mcp.interior'] }] }, expected: 'success' },
  { scenario: 'AUDIT: the low table is walked to at its free side, beside the armchair', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Slab'), actors: [N('CoffeeTable'), N('Seat')] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rules.reach.failed', equals: 0, label: 'both reached' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Cleanup: the coffee table and the armchair', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [N('CoffeeTable'), N('Seat')] }, expected: 'success' },
  { scenario: 'COMPILE: roomActor lays the pieces inside the walls, not over them', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), doors: [{ at: [x0 + 8260, y0], widthCm: 120 }], items: [
    { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }, { name: N('Bench'), mesh: CUBE, size: { x: 40, y: 100, z: 45 }, place: 'wall' }], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomInsideWalls', length: 5, label: 'the five walls found' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.placed.0.location.0', gte: x0 + 8040, label: 'the table clear of the west wall' },
    { path: 'structuredContent.result.placed.0.location.0', lte: x0 + 8460, label: 'and of the east wall' },
    { path: 'structuredContent.result.placed.1.location.1', gte: y0 + 20, label: 'the bench inside the south wall' },
    { path: 'structuredContent.result.placed.1.location.1', lte: y0 + 380, label: 'and the north' },
  ] },
  { scenario: 'COMPILE: roomActor with no doors takes the gap in its walls as the door', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: [
    { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }, { name: N('Bench'), mesh: CUBE, size: { x: 40, y: 100, z: 45 }, place: 'wall' }], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomDoorsFromWalls', length: 1, label: 'one door' },
    { path: 'structuredContent.result.roomDoorsFromWalls.0.widthCm', equals: 120, label: 'the gap between the south walls' },
    { path: 'structuredContent.result.roomDoorsFromWalls.0.at.0', equals: x0 + 8260, label: 'at its middle' },
    { path: 'structuredContent.result.roomDoorsFromWalls.0.at.1', equals: y0, label: 'on the inside of the south wall' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'Setup: a sill standing in the gap (a window, not a door)', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', report: 'failures', actors: [
    { meshPath: `${CUBE}.Cube`, actorName: N('Sill'), location: [x0 + 8260, y0 - 10, 45], scale: [1.2, 0.2, 0.9], tags: ['mcp.interior'] }] }, expected: 'success' },
  { scenario: 'COMPILE: the sill closes it: no door read from the walls', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomDoorsFromWalls', exists: false, label: 'no door' },
    { path: 'structuredContent.result.roomInsideWalls', length: 5, label: 'the sill no wall' },
  ] },
  // Declared use over shape: a low partition declared a wall is one; a tall thin locker is read as a wall by its shape
  // until declared a piece walked to at its front.
  { scenario: 'Setup: the sill declared a wall (a low partition)', toolName: 'control_actor', arguments: { action: 'set_transform', actorNames: [N('Sill')], offset: [0, 0, 0], access: { [N('Sill')]: 'wall' } }, expected: 'success' },
  { scenario: 'COMPILE: the declared sill is a wall of the room', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomInsideWalls', includes: N('Sill'), label: 'the sill a wall' },
    { path: 'structuredContent.result.roomInsideWalls', length: 6, label: 'six walls' },
  ] },
  { scenario: 'Cleanup: the sill', toolName: 'control_actor', arguments: { action: 'delete', actorName: N('Sill') }, expected: 'success' },
  { scenario: 'Setup: a tall thin locker against the north wall', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', report: 'failures', actors: [
    { meshPath: `${CUBE}.Cube`, actorName: N('Locker'), location: [x0 + 8250, y0 + 380, 100], scale: [1.6, 0.4, 2], tags: ['mcp.interior'] }] }, expected: 'success' },
  { scenario: 'COMPILE: by its shape the locker reads as a wall', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomInsideWalls', includes: N('Locker'), label: 'taken for a wall' },
  ] },
  { scenario: 'Setup: the locker declared walked to at its front', toolName: 'control_actor', arguments: { action: 'set_transform', actorNames: [N('Locker')], offset: [0, 0, 0], access: { [N('Locker')]: 'front' } }, expected: 'success' },
  { scenario: 'COMPILE: declared a piece, the locker is no wall', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Table'), mesh: CUBE, size: { x: 80, y: 120, z: 75 }, place: 'wall' }], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.roomInsideWalls', length: 5, label: 'the five walls only' },
  ] },
  { scenario: 'Cleanup: the locker', toolName: 'control_actor', arguments: { action: 'delete', actorName: N('Locker') }, expected: 'success' },
  // A chair set with its front flat against a table wider than it: a person can stand only past its corners, which is
  // not at its front.
  { scenario: 'Setup: a chair with its front flat against a table', toolName: 'control_actor', arguments: { action: 'spawn', spawnKind: 'batch', report: 'failures', actors: [
    { meshPath: `${CUBE}.Cube`, actorName: N('Armchair'), location: [x0 + 8250, y0 + 200, 40], scale: [0.85, 0.85, 0.8], tags: ['mcp.interior'] },
    { meshPath: `${CUBE}.Cube`, actorName: N('LowTable'), location: [x0 + 8322.5, y0 + 200, 40], scale: [0.6, 1.1, 0.8], tags: ['mcp.interior'] }] }, expected: 'success' },
  { scenario: 'AUDIT: a front against a table is not reached, though floor lies past its corners', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Slab'), actors: [N('Armchair'), N('LowTable')], frontAccess: [N('Armchair')] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rules.reach.failed', equals: 1, label: 'the chair not reached at its front' },
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'failed' },
  ] },
  // Given no frontAccess, the audit judges each piece as declared on it: nothing declared, the chair is walked to at a side;
  // declared used from its front, at its front, against the table.
  { scenario: 'AUDIT: given no frontAccess and nothing declared, the chair is walked to at a side', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Slab'), actors: [N('Armchair'), N('LowTable')] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rules.reach.failed', equals: 0, label: 'both reached' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'Setup: the chair declared used from its front', toolName: 'control_actor', arguments: { action: 'set_transform', actorNames: [N('Armchair')], offset: [0, 0, 0], access: { [N('Armchair')]: 'front' } }, expected: 'success' },
  { scenario: 'AUDIT: given no frontAccess, the chair is judged as declared: at its front, against the table', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Slab'), actors: [N('Armchair'), N('LowTable')] }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.rules.reach.failed', equals: 1, label: 'the chair not reached at its front' },
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'failed' },
  ] },
  { scenario: 'Setup: the declaration cleared', toolName: 'control_actor', arguments: { action: 'set_transform', actorNames: [N('Armchair')], offset: [0, 0, 0], access: { [N('Armchair')]: 'shape' } }, expected: 'success' },
  { scenario: 'COMPILE: walked to at its front and within 70 cm of the table it faces cannot both hold', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: [
    { name: N('Armchair'), actor: N('Armchair') }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 70`], correctionSeconds: 40, seed: 3 }, expected: 'success', timeoutMs: 120000, captureResult: [0, 1].flatMap((k) => ['items', 'relations', 'layoutHint'].map((f) => ({ key: `c${k}${f}`, fromField: `result.corrections.${k}.call.${f}` }))), assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'no layout: a person stands squarely before its front, not past a corner' },
    { path: 'structuredContent.result.conflict', exists: true, label: 'the rules named' },
    { path: 'structuredContent.result.navCells', exists: false, label: 'nor on finer cells: standing at the middle of its front needs a walkway (72 cm on 1 cm cells) before it' },
    { path: 'structuredContent.result.corrections.0.changes', length: 1, label: 'the nearest room loosens one rule' },
    { path: 'structuredContent.result.corrections.0.changes.0', includes: 'a 114 cm walkway further', label: 'near, by the walkway the level\'s agent needs' },
    { path: 'structuredContent.result.corrections.0.cost', equals: 2, label: 'the cheapest' },
    { path: 'structuredContent.result.corrections.0.cheapest', equals: true, label: 'proved cheapest' },
    { path: 'structuredContent.result.corrections.0.minimal', equals: true, label: 'proved minimal' },
    { path: 'structuredContent.result.corrections.0.reached', equals: 2, label: 'the nav mesh walks to both' },
    { path: 'structuredContent.result.corrections.0.call.relations.1', includes: 'within 184', label: 'the call asks near within 184' },
    { path: 'structuredContent.result.corrections.1.changes.0', includes: 'walked to beside it', label: 'next: walked to at a side' },
    { path: 'structuredContent.result.corrections.1.call.items.0.access', equals: 'side', label: 'its call asks access side' },
    { path: 'structuredContent.result.corrections.0.call.subAction', exists: false, label: 'the call as the caller writes it' },
    { path: 'structuredContent.result.corrections.0.call.layoutHint', length: 2, label: 'carrying the layout it laid and walked' },
    { path: 'structuredContent.result.correctionsTried.0', includes: 'no layout', label: 'the cheaper changes tried first held no layout' },
  ] },
  { scenario: 'COMPILE: the cheapest correction\'s call, run as given, lays the room and proves it', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: '${captured:c0items}', relations: '${captured:c0relations}', layoutHint: '${captured:c0layoutHint}', corrections: 0, seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout, in its own budget' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'COMPILE: the next correction\'s call, run as given, lays the room and proves it', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: '${captured:c1items}', relations: '${captured:c1relations}', layoutHint: '${captured:c1layoutHint}', corrections: 0, seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout, in its own budget' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'ERROR: a layoutHint that leaves a floor item out', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Armchair'), actor: N('Armchair') }, { name: N('LowTable'), actor: N('LowTable') }], layoutHint: [{ name: N('Armchair'), turn: 0, corner: [0, 0] }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'COMPILE: the brief asks the armchair walked to at its front within 70 cm; the call relabels it side and asks 184', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: [
    { name: N('Armchair'), actor: N('Armchair'), access: 'side' }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 184`],
    brief: { items: [{ name: N('Armchair'), access: 'front' }], relations: [`${N('Armchair')} near ${N('LowTable')} within 70`] }, briefReset: true, corrections: 0, seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'laid as the call asks' },
    { path: 'structuredContent.result.brief.rules', equals: 2, label: 'the brief\'s two rules' },
    { path: 'structuredContent.result.brief.entailed', equals: 0, label: 'neither entailed by the rules checked' },
    { path: 'structuredContent.result.brief.loosened.0.asChecked', includes: 'at a side', label: 'front access relabelled side, named' },
    { path: 'structuredContent.result.brief.loosened.1.asChecked', includes: 'within 184', label: 'near loosened to 184, named' },
    { path: 'structuredContent.result.brief.loosened.1.decided', equals: 'model', label: 'decided on the model: a room holding every rule checked breaks it' },
    { path: 'structuredContent.result.brief.loosened.0.holds', equals: false, label: 'its front not reached as laid' },
    { path: 'structuredContent.result.brief.loosened.1.holds', equals: true, label: 'near 70 holds as laid, yet is named: nothing checked guarantees it' },
    { path: 'structuredContent.result.proof.rules.brief.failed', gte: 1, label: 'judged on what stands' },
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'no pass: the room breaks the user\'s brief' },
  ] },
  { scenario: 'AUDIT: a later audit of the room, given no brief, is judged against the one pinned', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Slab'), actors: [N('Armchair'), N('LowTable')] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.brief.rules', equals: 2, label: 'the pinned brief' },
    { path: 'structuredContent.result.brief.loosened.0.asChecked', includes: 'at a side', label: 'this audit checks a side, named' },
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'no pass' },
  ] },
  { scenario: 'COMPILE: a call that keeps the brief is passed with nothing named', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: [
    { name: N('Armchair'), actor: N('Armchair') }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 184`],
    brief: { items: [{ name: N('Armchair'), access: 'front' }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 200`] }, briefReset: true, corrections: 0, seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.brief.rules', equals: 3, label: 'three rules' },
    { path: 'structuredContent.result.brief.entailed', equals: 3, label: 'all entailed' },
    { path: 'structuredContent.result.brief.loosened', length: 0, label: 'none loosened' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'AUDIT: briefReset with no brief unpins the room', toolName: 'build_environment', arguments: { action: 'audit_interior', roomActor: N('Slab'), actors: [N('Armchair'), N('LowTable')], briefReset: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.brief', exists: false, label: 'no brief left to judge' },
  ] },
  { scenario: 'ERROR: a brief relation that is no rule', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Armchair'), actor: N('Armchair') }], brief: { relations: [`${N('Armchair')} beside ${N('LowTable')}`] } }, expected: 'error|INVALID_ARGUMENT' },
  // 90 cm before the chair: a 70 cm wide person fits, the agent on the level's 19 cm cells (114 cm) does not.
  { scenario: 'Setup: the level\'s nav mesh over the slab', toolName: 'manage_level_structure', arguments: { action: 'create_volume', volumeClass: 'NavMeshBoundsVolume', volumeName: N('NavBounds'), location: { x: x0 + 8250, y: y0 + 200, z: 0 }, extent: { x: 500, y: 500, z: 300 } }, expected: 'success' },
  { scenario: 'COMPILE: within 90 cm holds only on finer nav cells, and says which', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), dryRun: true, items: [
    { name: N('Armchair'), actor: N('Armchair') }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 90`], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'impossible', label: 'none on 19 cm cells' },
    { path: 'structuredContent.result.navCells.levelWalkwayCm', gte: 110, label: 'the agent needs about 114 cm there' },
    { path: 'structuredContent.result.navCells.cellCm', equals: 5, label: 'it holds on 5 cm cells (10 cm cells need 100 cm)' },
    { path: 'structuredContent.result.navCells.walkwayCm', equals: 80, label: 'where the agent needs 80 cm' },
    { path: 'structuredContent.result.navCells.fixCall.action', equals: 'configure_nav_mesh_settings', label: 'the call that sets them' },
  ] },
  { scenario: 'COMPILE: navCells fit lays it on the finer cells itself', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), navCells: 'fit', items: [
    { name: N('Armchair'), actor: N('Armchair') }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 90`], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.navmesh.cellCm', equals: 5, label: 'the level set to 5 cm cells' },
    { path: 'structuredContent.result.navmesh.fittedFromCellCm', gte: 18, label: 'from its 19 cm cells' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'Setup: the level back on 19 cm cells', toolName: 'manage_ai', arguments: { action: 'configure_nav_mesh_settings', cellSize: 19 }, expected: 'success' },
  { scenario: 'FIX: the level\'s nav mesh on 5 cm cells', toolName: 'manage_ai', arguments: { action: 'configure_nav_mesh_settings', cellSize: 5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.cellSize', equals: 5, label: 'set' },
  ] },
  { scenario: 'COMPILE: on them the chair is laid within 90 cm, walked to at its front, and proved', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: [
    { name: N('Armchair'), actor: N('Armchair') }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 90`], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.navmesh.cellCm', equals: 5, label: 'walked on the level\'s new cells' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'Cleanup: the level\'s nav cells back to 19 cm', toolName: 'manage_ai', arguments: { action: 'configure_nav_mesh_settings', cellSize: 19 }, expected: 'success' },
  { scenario: 'Cleanup: the nav bounds', toolName: 'control_actor', arguments: { action: 'delete', actorName: N('NavBounds') }, expected: 'success' },
  { scenario: 'COMPILE: walked to at a side, it is pulled up to the table', toolName: 'build_environment', arguments: { action: 'compile_interior', roomActor: N('Slab'), items: [
    { name: N('Armchair'), actor: N('Armchair'), access: 'side' }, { name: N('LowTable'), actor: N('LowTable') }], relations: [`${N('Armchair')} facing ${N('LowTable')}`, `${N('Armchair')} near ${N('LowTable')} within 70`], seed: 3 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.outcome', equals: 'layout', label: 'a layout' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'ERROR: an item with no mesh', toolName: 'build_environment', arguments: { ...furnish, items: [{ name: N('Ghost'), mesh: '/Game/NoSuchMesh' }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: facing within more than 90 degrees', toolName: 'build_environment', arguments: { ...furnish, relations: [`${N('Chair')} facing ${N('Desk')} within 120`] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a relation to no item', toolName: 'build_environment', arguments: { ...furnish, relations: [`${N('Chair')} facing Nobody`] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: no room', toolName: 'build_environment', arguments: { action: 'audit_interior' }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the wall and the slab', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [N('Split'), N('Floor')] }, expected: 'success' },
  { scenario: 'Cleanup: the furniture', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: 'mcp.interior' }, expected: 'success' },
];

runToolTests('compile-interior', testCases, {});
