#!/usr/bin/env node
// build_environment compile_floor_plan: a three-storey house (a hall, a kitchen and a living room; a bedroom and a
// landing; an attic over the landing) with doors, a window, stairs from the living room and a ramp from the landing is
// laid as floors, walls, ceilings, roofs and steps that share no volume, and every room is walked to from outside its
// front door, built of cubes or of planes; labels follow the patterns given; a dry run lays nothing; a door wider than its wall, stairs in rooms too
// small, a ramp that cuts its room apart, rooms that overlap and a mesh that is not there are refused; with solid the shell is one watertight Manifold mesh, its openings cut, walked on the level nav mesh, and a solid of planes is refused; a room program is laid by CP-SAT (every room joined to the entrance) and proved, and a program that cannot fill its footprint or be laid is refused; each opening comes back as cut, and a bath 2 m deep is walked to while a closet with no door is not. (tests/mcp-tools/world/compile-floor-plan.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const HOUSE = `FloorPlan_${ts}`;
const room = (name, x0, y0, x1, y1) => ({ name, min: { x: x0, y: y0 }, max: { x: x1, y: y1 } });
const house = {
  action: 'compile_floor_plan',
  name: HOUSE,
  location: { x: 1500000, y: -600000, z: 0 },
  storeys: [
    { heightCm: 300, rooms: [room('Hall', 0, 0, 600, 400), room('Kitchen', 600, 0, 1000, 400), room('Living', 0, 400, 1000, 900)] },
    { heightCm: 300, rooms: [room('Bed', 0, 0, 1000, 400), room('Landing', 0, 400, 1000, 900)] },
    { heightCm: 280, rooms: [room('Attic', 0, 400, 1000, 900)] },
  ],
  openings: [
    { between: ['Hall', 'Kitchen'] },
    { between: ['Hall', 'Living'] },
    { room: 'Hall', side: '-Y' },
    { room: 'Kitchen', side: '+X' },
    { room: 'Living', side: '+Y', kind: 'window', widthCm: 150, heightCm: 120, sillCm: 90 },
    { between: ['Bed', 'Landing'] },
  ],
  stairs: [{ from: 'Living', to: 'Landing' }, { from: 'Landing', to: 'Attic', kind: 'ramp', slopeDeg: 30 }],
  labels: { wall: '{name}_Wall_S{storey}_{n:03}', stairs: '{name}_Step_{room}_{n}' },
};
// A room program: the rooms each storey needs, laid by CP-SAT into the plan.
const programHouse = {
  footprint: { x: 1200, y: 800 },
  rooms: [
    { name: 'Hall', areaM2: 20, outside: true }, { name: 'Living', areaM2: 44, outside: true }, { name: 'Kitchen', areaM2: 32, outside: true },
    { name: 'Landing', storey: 1, areaM2: 30 }, { name: 'Bed1', storey: 1, areaM2: 26, outside: true }, { name: 'Bed2', storey: 1, areaM2: 24, outside: true }, { name: 'Bath', storey: 1, areaM2: 16 },
  ],
  adjacent: [['Hall', 'Living']],
  entrance: { room: 'Hall', side: '-Y' },
  stairs: [{ from: 'Living', to: 'Landing' }],
  budgetSeconds: 30,
};
const roomRow = (name) => ({ path: 'structuredContent.result.proof.rooms', includesObject: { room: name, reached: true }, label: `${name} walked to` });

const testCases = [
  { scenario: 'COMPILE: a three-storey house', toolName: 'build_environment', arguments: house, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.no_overlap.failed', equals: 0, label: 'no two pieces share volume' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every room reached' },
    { path: 'structuredContent.result.proof.fromOuterDoors', equals: true, label: 'from outside the outer doors' },
    ...['Hall', 'Kitchen', 'Living', 'Bed', 'Landing', 'Attic'].map(roomRow),
    { path: 'structuredContent.result.counts.stairs', equals: 18, label: '17 steps and one ramp' },
    { path: 'structuredContent.result.stairs.1.kind', equals: 'ramp', label: 'the ramp' },
    { path: 'structuredContent.result.counts.roof', gte: 2, label: 'a roof over the bedroom and one over the attic' },
    { path: 'structuredContent.result.pieces', includesObject: { label: `${HOUSE}_Wall_S1_001`, kind: 'wall', storey: 1 }, label: 'labelled by the pattern (the first wall laid: the footing where the stairwell meets the outer wall)' },
    { path: 'structuredContent.result.pieces', includesObject: { label: `${HOUSE}_Step_Living_1`, kind: 'stairs', room: 'Living' }, label: 'a step named for its room' },
    { path: 'structuredContent.result.openings', length: 6, label: 'every opening as cut' },
    { path: 'structuredContent.result.openings', includesObject: { kind: 'window', room: 'Living', side: '+Y', wallAlong: 'X', widthCm: 150, heightCm: 120, sillCm: 90 }, label: 'the window as asked' },
    { path: 'structuredContent.result.openings', includesObject: { kind: 'door', between: { 0: 'Hall', 1: 'Kitchen' }, widthForAgent: true, wallAlong: 'Y' }, label: 'a door given no width made as wide as the nav agent passes' },
    { path: 'structuredContent.result.openings.2.room', equals: 'Hall', label: 'the front door, in the order asked' },
    { path: 'structuredContent.result.openings.2.at.0', equals: 1500300, label: 'in the middle of the hall\'s south wall' },
    { path: 'structuredContent.result.openings.2.at.1', equals: -600000, label: 'on the wall line' },
    { path: 'structuredContent.result.openings.2.at.2', equals: 0, label: 'at the floor' },
    { path: 'structuredContent.result.navigation.holds', equals: true, label: 'the level navigation holds the shell' },
    { path: 'structuredContent.result.navigation.layersPerTile', gte: 4, label: 'three storeys and a roof stack at least 4 layers' },
    { path: 'structuredContent.result.proof.rules.level_navigation.failed', equals: 0, label: 'judged' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'Setup: the level builds its own nav mesh', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'NAV: the level nav mesh walks from the kitchen to the bedroom upstairs', toolName: 'manage_ai', arguments: { action: 'get_ai_info', info: 'path', from: { x: 1500800, y: -599800, z: 60 }, to: { x: 1500800, y: -599800, z: 360 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.reachable', equals: true, label: 'kitchen to bedroom on the level nav mesh' },
  ] },
  { scenario: 'NAV: and up the ramp to the attic', toolName: 'manage_ai', arguments: { action: 'get_ai_info', info: 'path', from: { x: 1500800, y: -599800, z: 60 }, to: { x: 1500850, y: -599200, z: 660 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.reachable', equals: true, label: 'kitchen to attic on the level nav mesh' },
  ] },
  { scenario: 'COMPILE: again, the old shell replaced', toolName: 'build_environment', arguments: house, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'LIST: one shell under its tag', toolName: 'control_actor', arguments: { action: 'list', tag: `mcp.floorplan:${HOUSE}`, summary: true }, expected: 'success' },
  { scenario: 'DRY RUN: lays nothing', toolName: 'build_environment', arguments: { ...house, name: `${HOUSE}_Dry`, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.affectedActors', exists: false, label: 'no actors' },
  ] },
  { scenario: 'COMPILE: the same house of planes, its steps and ramp still walked', toolName: 'build_environment', arguments: { ...house, name: `${HOUSE}_Planes`, meshPath: '/Engine/BasicShapes/Plane.Plane', dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every room reached, upper storeys over plane treads and a plane ramp' },
  ] },
  { scenario: 'SOLID: the house as one watertight mesh, its openings cut by Manifold', toolName: 'build_environment', arguments: { ...house, name: `${HOUSE}_Solid`, location: { x: 1500000, y: -580000, z: 0 }, solid: true }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.rules.solid.failed', equals: 0, label: 'a closed manifold equal to the cut boxes' },
    { path: 'structuredContent.result.solid.manifold', equals: true, label: 'closed, oriented, crossing nowhere' },
    { path: 'structuredContent.result.solid.openingsCut', equals: 6, label: 'six openings cut' },
    { path: 'structuredContent.result.solid.extraCm3', lte: 100, label: 'nothing the boxes lack' },
    { path: 'structuredContent.result.solid.missingCm3', lte: 100, label: 'nothing the boxes have it lacks' },
    { path: 'structuredContent.result.solid.actor', equals: `${HOUSE}_Solid_Shell`, label: 'one actor for the shell' },
  ] },
  { scenario: 'Setup: the level builds its nav mesh over the solid storeys', toolName: 'manage_ai', arguments: { action: 'rebuild_navigation' }, expected: 'success', timeoutMs: 120000 },
  { scenario: 'NAV: kitchen to bedroom through the solid storeys', toolName: 'manage_ai', arguments: { action: 'get_ai_info', info: 'path', from: { x: 1500800, y: -579800, z: 60 }, to: { x: 1500800, y: -579800, z: 360 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.reachable', equals: true, label: 'walked on the solid mesh\'s own collision' },
  ] },
  { scenario: 'NAV: and up the ramp to the attic', toolName: 'manage_ai', arguments: { action: 'get_ai_info', info: 'path', from: { x: 1500800, y: -579800, z: 60 }, to: { x: 1500850, y: -579200, z: 660 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.reachable', equals: true, label: 'kitchen to attic' },
  ] },
  { scenario: 'DRY RUN: thinner walls, no roof, lower and deeper steps, the level navigation left as it is', toolName: 'build_environment', arguments: { ...house, name: `${HOUSE}_Lean`, thicknessCm: 15, roof: false, stepRiseCm: 15, treadCm: 28, navigation: false, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.counts.roof', equals: 0, label: 'no roof laid' },
    { path: 'structuredContent.result.stairs.0.riserCm', lte: 15, label: 'no step higher than stepRiseCm' },
    { path: 'structuredContent.result.stairs.0.steps', gte: 20, label: 'so 3 m takes at least 20 steps' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every room still reached' },
    { path: 'structuredContent.result.navigation.boundsAdded', equals: false, label: 'no bounds volume added' },
  ] },
  { scenario: 'DRY RUN: a roof with wide eaves of its own thickness', toolName: 'build_environment', arguments: { ...house, name: `${HOUSE}_Eaves`, roof: { eavesCm: 60, thicknessCm: 12 }, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.counts.roof', gte: 2, label: 'the roofs laid' },
    { path: 'structuredContent.result.proof.rules.no_overlap.failed', equals: 0, label: 'eaves overlapping nothing' },
  ] },
  // A bath 2 m deep (1.8 m inside its walls) is walked to through its door; a closet with none is not.
  { scenario: 'DRY RUN: a bath 2 m deep off the hall is walked to', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', name: `${HOUSE}_Bath`, location: { x: 1500000, y: -540000, z: 0 }, storeys: [{ rooms: [room('Hall', 0, 0, 400, 300), room('Bath', 0, 300, 400, 500)] }], openings: [{ room: 'Hall', side: '-Y' }, { between: ['Hall', 'Bath'] }], dryRun: true }, expected: 'success', assertions: [
    roomRow('Bath'),
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'both rooms reached' },
  ] },
  { scenario: 'DRY RUN: a closet with no door is not walked to', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', name: `${HOUSE}_Closet`, location: { x: 1500000, y: -540000, z: 0 }, storeys: [{ rooms: [room('Hall', 0, 0, 400, 300), room('Closet', 0, 300, 400, 500)] }], openings: [{ room: 'Hall', side: '-Y' }], dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.proof.rooms', includesObject: { room: 'Closet', reached: false }, label: 'the closet shut' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 1, label: 'named as the one room not reached' },
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
  ] },
  { scenario: 'ERROR: a tread shallower than 15 cm', toolName: 'build_environment', arguments: { ...house, treadCm: 10, dryRun: true }, expected: 'error' },
  { scenario: 'ERROR: a solid house of planes', toolName: 'build_environment', arguments: { ...house, name: `${HOUSE}_SolidPlanes`, meshPath: '/Engine/BasicShapes/Plane.Plane', solid: true }, expected: 'error|SOLID_FAILED' },
  { scenario: 'ERROR: a door wider than its wall', toolName: 'build_environment', arguments: { ...house, openings: [{ between: ['Hall', 'Kitchen'], widthCm: 400 }], stairs: [], dryRun: true }, expected: 'error|OPENING_DOES_NOT_FIT' },
  { scenario: 'ERROR: stairs in rooms too small', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', storeys: [{ rooms: [room('Box', 0, 0, 300, 300)] }, { rooms: [room('Top', 0, 0, 300, 300)] }], stairs: [{ from: 'Box', to: 'Top' }], dryRun: true }, expected: 'error|STAIRS_DO_NOT_FIT' },
  { scenario: 'ERROR: a ramp placed so it cuts the landing apart', toolName: 'build_environment', arguments: { ...house, stairs: [house.stairs[0], { ...house.stairs[1], at: { x: 170, y: 600 }, direction: '+X', widthCm: 160 }], dryRun: true }, expected: 'error|STAIRS_DO_NOT_FIT' },
  { scenario: 'ERROR: rooms that overlap', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', storeys: [{ rooms: [room('A', 0, 0, 500, 500), room('B', 400, 0, 900, 500)] }], dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a mesh that is not there', toolName: 'build_environment', arguments: { ...house, meshPath: '/Game/NoSuch/Mesh.Mesh', dryRun: true }, expected: 'error|MESH_NOT_FOUND' },
  { scenario: 'PROGRAM: a two-storey house laid by CP-SAT from the rooms it needs', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', name: `${HOUSE}_Program`, location: { x: 1500000, y: -560000, z: 0 }, program: programHouse }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.layout.solver', equals: 'cp-sat', label: 'laid by CP-SAT' },
    { path: 'structuredContent.result.layout.entrance.side', equals: '-Y', label: 'the entrance on the side asked' },
    { path: 'structuredContent.result.layout.rooms', length: 7, label: 'every room laid' },
    { path: 'structuredContent.result.layout.doors', includesObject: ['Hall', 'Living'], label: 'the door asked' },
    { path: 'structuredContent.result.layout.optimal', equals: true, label: 'the least miss proved by CP-SAT' },
    { path: 'structuredContent.result.layout.missM2', lte: 12, label: 'the areas asked missed by at most 12 m2 in all (the living room and landing must hold a 9 m flight with its landings)' },
    { path: 'structuredContent.result.proof.rules.no_overlap.failed', equals: 0, label: 'no two pieces share volume' },
    { path: 'structuredContent.result.proof.rules.reach.failed', equals: 0, label: 'every room reached' },
    ...['Hall', 'Living', 'Kitchen', 'Landing', 'Bed1', 'Bed2', 'Bath'].map(roomRow),
    { path: 'structuredContent.result.stairs.0.from', equals: 'Living', label: 'the flight placed' },
    { path: 'structuredContent.result.timing.redone', equals: 0, label: 'laid off the game thread, the level still' },
    { path: 'structuredContent.result.timing.gameThread.hops', gte: 1, label: 'the probe world built in a hop back' },
    { path: 'structuredContent.result.timing.gameThread.readMs', lte: 200, label: 'the game thread only reads the call' },
  ] },
  { scenario: 'ERROR: a program whose rooms cannot fill the footprint', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', program: { ...programHouse, rooms: programHouse.rooms.map((r) => (r.name === 'Living' ? { ...r, areaM2: 90 } : r)) }, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a program no layout holds (a side longer than the footprint)', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', program: { ...programHouse, rooms: programHouse.rooms.map((r) => (r.name === 'Bath' ? { ...r, minSideCm: 900 } : r)) }, dryRun: true }, expected: 'error|NO_LAYOUT' },
  { scenario: 'ERROR: a program seed past a 32-bit whole number', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', program: { ...programHouse, seed: 2 ** 40 }, dryRun: true }, expected: 'error|OUT_OF_RANGE|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a program room larger than the footprint', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', program: { ...programHouse, rooms: programHouse.rooms.map((r) => (r.name === 'Bath' ? { ...r, areaM2: 1e300, minAreaM2: 1 } : r)) }, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a program flight deeper than the footprint', toolName: 'build_environment', arguments: { action: 'compile_floor_plan', treadCm: 1e9, program: programHouse, dryRun: true }, expected: 'error|STAIRS_DO_NOT_FIT' },
  { scenario: 'ERROR: a program and storeys both', toolName: 'build_environment', arguments: { ...house, program: programHouse, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the program house', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.floorplan:${HOUSE}_Program` }, expected: 'success' },
  { scenario: 'Cleanup: the house', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.floorplan:${HOUSE}` }, expected: 'success' },
  { scenario: 'Cleanup: the solid house', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: `mcp.floorplan:${HOUSE}_Solid` }, expected: 'success' },
];

runToolTests('compile-floor-plan', testCases, {});
