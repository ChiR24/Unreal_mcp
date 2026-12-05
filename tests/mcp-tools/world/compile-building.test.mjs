#!/usr/bin/env node
// build_environment compile_building, compile_city_block and audit_building: a two-storey building of cubes on a 3 x 2
// footprint is built and proved (on the grid, one per cell, every face matched, no gaps, no Z-fighting); judged with
// only the ground open its outer walls are gaps; with solid the house is one watertight Manifold shell of 12 m3 (a court
// round an empty cell has genus 1, cells wider than the piece leave its pieces apart); an L-shaped footprint leaves its missing corner empty; a kit whose
// inside piece cannot meet the walls has no solution; a block is cut into lots and each lot's building proved; and an
// actor that is no kit, a missing actor, a footprint too large and a cell outside it are refused. (tests/mcp-tools/world/compile-building.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const HOUSE = `House_${ts}`;
const ELL = `Ell_${ts}`;
const BLOCK = `Block_${ts}`;
const STREET = `StreetBlock_${ts}`;
const SOLID = `SolidHouse_${ts}`;
const COURT = `Court_${ts}`;
const at = { x: 1300000, y: 600000, z: 0 };
const cube = { meshPath: '/Engine/BasicShapes/Cube.Cube' };
const kit = { modules: [cube], cellSize: { x: 100, y: 100, z: 100 }, pivot: 'center', openSides: ['+X', '-X', '+Y', '-Y', '+Z', '-Z'], roofLayers: 0 };

const testCases = [
  { scenario: 'COMPILE: a two-storey building of cubes', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, footprint: { x: 3, y: 2 }, floors: 2, location: at, name: HOUSE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.instances', equals: 12, label: 'twelve cells filled' },
    { path: 'structuredContent.result.proof.rules.socket.failed', equals: 0, label: 'every face matched' },
    { path: 'structuredContent.result.proof.rules.gap.failed', equals: 0, label: 'no gaps' },
    { path: 'structuredContent.result.proof.rules.coplanar.failed', equals: 0, label: 'no Z-fighting' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'AUDIT: the same building passes', toolName: 'build_environment', arguments: { action: 'audit_building', actorName: HOUSE, cellSize: kit.cellSize, pivot: 'center', openSides: kit.openSides }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.grid.z', equals: 2, label: 'two storeys' },
  ] },
  { scenario: 'AUDIT: with only the ground open, its outer walls are gaps', toolName: 'build_environment', arguments: { action: 'audit_building', actorName: HOUSE, cellSize: kit.cellSize, pivot: 'center' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.gap.failed', equals: 26, label: 'the 20 wall faces and the 6 roof faces' },
    { path: 'structuredContent.result.violations.0.rule', equals: 'gap', label: 'named' },
  ] },
  { scenario: 'AUDIT: coplanar left out, reach judged for the engine Character', toolName: 'build_environment', arguments: { action: 'audit_building', actorName: HOUSE, cellSize: kit.cellSize, pivot: 'center', openSides: kit.openSides, coplanar: false, pawnClass: '/Script/Engine.Character', reach: { from: { x: at.x, y: at.y, z: 300 }, to: [{ x: at.x + 100, y: at.y, z: 300 }] } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rules.coplanar', exists: false, label: 'no coplanar rule' },
    { path: 'structuredContent.result.rules.reach', length: 1, label: 'the one place judged' },
    { path: 'structuredContent.result.rules.socket.failed', equals: 0, label: 'the other rules as before' },
  ] },
  { scenario: 'COMPILE: an L-shaped footprint', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, footprint: { x: 2, y: 2 }, footprintCells: [[0, 0], [1, 0], [0, 1]], floors: 1, location: { ...at, y: at.y + 1000 }, name: ELL }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.instances', equals: 3, label: 'the missing corner left empty' },
  ] },
  { scenario: 'ERROR: an inside piece that cannot meet the walls', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, modules: [{ ...cube, place: 'edge' }, { meshPath: '/Engine/BasicShapes/Cylinder.Cylinder', place: 'inside' }], footprint: { x: 3, y: 3 }, floors: 1, dryRun: true }, expected: 'error|NO_SOLUTION' },
  { scenario: 'COMPILE: a city block of lots', toolName: 'build_environment', arguments: { action: 'compile_city_block', ...kit, block: { center: { x: at.x + 5000, y: at.y, z: 0 }, size: { x: 1200, y: 800 } }, maxLotAreaM2: 30, minLotSideCm: 300, floors: [1, 2], seed: 5, name: BLOCK }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every lot built and proved' },
    { path: 'structuredContent.result.lots', gte: 3, label: 'cut into lots' },
    { path: 'structuredContent.result.buildings.0.verdict', equals: 'pass', label: 'the first building proved' },
  ] },
  { scenario: 'COMPILE: a city block with a street round it and each building set back on its lot, coplanar not checked', toolName: 'build_environment', arguments: { action: 'compile_city_block', ...kit, block: { center: { x: at.x + 9000, y: at.y, z: 0 }, size: { x: 1400, y: 1000 } }, streetCm: 100, setbackCm: 50, coplanar: false, maxLotAreaM2: 40, minLotSideCm: 300, floors: [1, 1], seed: 5, name: STREET }, expected: 'success', assertions: [
    { path: 'structuredContent.result.lots', gte: 2, label: 'cut into lots' },
    { path: 'structuredContent.result.buildings.0.status', equals: 'built', label: 'the first lot built' },
    { path: 'structuredContent.result.buildings.0.proof.rules.coplanar', exists: false, label: 'no coplanar rule in its proof' },
    { path: 'structuredContent.result.buildings.0.proof.rules.gap.failed', equals: 0, label: 'no gaps' },
  ] },
  { scenario: 'SOLID: the house as one watertight shell', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, footprint: { x: 3, y: 2 }, floors: 2, location: { ...at, y: at.y + 2000 }, name: SOLID, solid: true, solidPath: `/Game/MCPTest/Buildings/${SOLID}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the kit proved before it gave way' },
    { path: 'structuredContent.result.solid.holds', equals: true, label: 'holds' },
    { path: 'structuredContent.result.solid.manifold', equals: true, label: 'a closed manifold' },
    { path: 'structuredContent.result.solid.shells', equals: 1, label: 'one shell' },
    { path: 'structuredContent.result.solid.genus', equals: 0, label: 'no handle' },
    { path: 'structuredContent.result.solid.pieces', equals: 12, label: 'twelve pieces united' },
    { path: 'structuredContent.result.solid.volumeM3', gte: 11.99, lte: 12.01, label: 'twelve cubic metres' },
    { path: 'structuredContent.result.solid.overlapCm3', lte: 12, label: 'the pieces share no volume' },
    { path: 'structuredContent.result.solid.asset', equals: `/Game/MCPTest/Buildings/${SOLID}/SM_${SOLID}_Shell`, label: 'its asset' },
    { path: 'structuredContent.result.actorName', equals: SOLID, label: 'the shell stands as the building' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'SOLID: a court round an empty cell, turned 37 degrees, has a handle (dry run)', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, footprint: { x: 3, y: 3 }, footprintCells: [[0, 0], [1, 0], [2, 0], [0, 1], [2, 1], [0, 2], [1, 2], [2, 2]], floors: 1, yaw: 37, name: COURT, solid: true, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.solid.genus', equals: 1, label: 'genus 1' },
    { path: 'structuredContent.result.solid.holds', equals: true, label: 'holds' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  ] },
  { scenario: 'SOLID: cells wider than the piece leave it apart (dry run)', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, cellSize: { x: 120, y: 100, z: 100 }, footprint: { x: 3, y: 1 }, floors: 1, name: COURT, solid: true, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.solid.shells', equals: 3, label: 'three shells' },
  ] },
  { scenario: 'ERROR: an actor that is no kit', toolName: 'build_environment', arguments: { action: 'audit_building', actorName: HOUSE, cellSize: { x: 50, y: 50, z: 50 }, pivot: 'center' }, expected: 'error|NOT_A_KIT' },
  { scenario: 'ERROR: no such actor', toolName: 'build_environment', arguments: { action: 'audit_building', actorName: `NoHouse_${ts}`, cellSize: kit.cellSize, pivot: 'center' }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a building past 4096 cells', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, footprint: { x: 40, y: 40 }, floors: 3 }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a footprint cell outside the footprint', toolName: 'build_environment', arguments: { action: 'compile_building', ...kit, footprint: { x: 2, y: 2 }, footprintCells: [[0, 0], [2, 0]], dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the street block', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [0, 1, 2, 3, 4, 5, 6, 7].map((i) => `${STREET}_Lot${i}`) }, expected: 'success|not found' },
  { scenario: 'Cleanup: the buildings', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [HOUSE, ELL, SOLID, ...[0, 1, 2, 3].map((i) => `${BLOCK}_Lot${i}`)] }, expected: 'success' },
];

runToolTests('compile-building', testCases, { absentOn: ['SOLID_UNAVAILABLE'] });
