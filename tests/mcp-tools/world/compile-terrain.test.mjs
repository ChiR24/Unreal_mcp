#!/usr/bin/env node
// build_environment compile_terrain and audit_terrain: a landscape shaped from a peak, a valley, a flat pad and a path
// down from it, roughened and eroded; its proof (read back from the landscape) holds the pad flat and the path under
// its grade, audit_terrain agrees, a stricter grade fails, a place off the landscape is inconclusive, a region keeps its
// border, and malformed landforms are refused. Landform tiles laid by wave function collapse pull the ground to their
// levels, the tile map is proved and audited, a peak over it fails, and an impossible tiling is refused. (tests/mcp-tools/world/compile-terrain.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const LANDSCAPE = `TerrainLandscape_${ts}`;
const at = { x: 900000, y: 700000, z: 0 };
// 2 x 2 components of 63 quads: vertices 0 to 126 each way, a metre apart.
const w = (x, y, z) => (z === undefined ? { x: at.x + x * 100, y: at.y + y * 100 } : { x: at.x + x * 100, y: at.y + y * 100, z });
const pad = { location: w(90, 90, 1500), radiusCm: 800 };
const path = { points: [w(90, 90), w(60, 118)], widthCm: 300, maxGrade: 0.2 };
const landforms = {
  peaks: [{ location: w(30, 30, 4000), radiusCm: 2500 }],
  valleys: [{ points: [w(10, 120), w(120, 120)], z: -500, widthCm: 1000 }],
  pads: [pad],
  paths: [path],
  roughnessCm: 300,
  featureCm: 3000,
  seed: 4,
};
// Landform tiles: three levels 6 m apart on 16 m tiles (8 x 8 of them), low in one corner, high in the other.
const tiles = { levels: 3, levelStepCm: 600, baseZ: 0, tileCm: 1600, pins: [{ location: w(8, 8), level: 0 }, { location: w(118, 118), level: 2 }], seed: 2 };

const testCases = [
  { scenario: 'Setup: a landscape', toolName: 'build_environment', arguments: { action: 'create_landscape', name: LANDSCAPE, location: at, componentCount: { x: 2, y: 2 }, quadsPerSection: 63, sectionsPerComponent: 1 }, expected: 'success' },
  { scenario: 'DRY RUN: shaped and proved, nothing written', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, ...landforms, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the pad and path would hold' },
    { path: 'structuredContent.result.changedCells', gte: 1000, label: 'the ground would change' },
    { path: 'structuredContent.result.undo', exists: false, label: 'nothing written' },
  ] },
  { scenario: 'COMPILE: noise and erosion, the pad and path put back', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, ...landforms, erosion: { droplets: 5000, talusAngle: 40 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved on what was written' },
    { path: 'structuredContent.result.eroded', equals: true, label: 'eroded' },
    { path: 'structuredContent.result.proof.pads.0.status', equals: 'pass', label: 'the pad is flat at its floor' },
    { path: 'structuredContent.result.proof.paths.0.status', equals: 'pass', label: 'the path keeps its grade' },
    { path: 'structuredContent.result.maxRaisedCm', gte: 2000, label: 'the peak rose' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'AUDIT: the same rules, and the path\'s end reached from the pad', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, pads: [pad], paths: [path], reach: [{ from: w(90, 90), to: w(61, 117), maxGrade: 0.25 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.reach.0.status', equals: 'pass', label: 'walkable to' },
    { path: 'structuredContent.result.slopeHistogram', minLength: 9, label: 'slopes binned' },
  ] },
  { scenario: 'AUDIT: nothing counted walkable at a hair of slope, the pad and path still judged', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, pads: [pad], walkableSlopeDeg: 0.01 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.walkableShare', lte: 0.5, label: 'only the flat pad and little else' },
  ] },
  { scenario: 'AUDIT: everything walkable at 90 degrees', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, walkableSlopeDeg: 90 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.walkableShare', equals: 1, label: 'every vertex' },
  ] },
  { scenario: 'AUDIT: a pad on the peak fails at its own mean, and passes at a tolerance of a kilometre', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, pads: [{ location: w(30, 30), radiusCm: 800 }], padToleranceCm: 100000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.pads.0.status', equals: 'pass', label: 'within the tolerance given' },
    { path: 'structuredContent.result.pads.0.maxDeviationCm', gte: 50, label: 'though the peak is far from flat' },
  ] },
  { scenario: 'AUDIT: drainage required is a rule of its own, so the verdict is judged', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, requireDrainage: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', notIncludes: 'inconclusive', label: 'pass or fail, not inconclusive' },
    { path: 'structuredContent.result.undrainedCells', gte: 0, label: 'the undrained vertices counted' },
    { path: 'structuredContent.result.drains', exists: true, label: 'drainage measured' },
  ] },
  { scenario: 'AUDIT: a stricter grade than the path was built to fails', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, paths: [{ ...path, maxGrade: 0.005 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.paths.0.status', equals: 'fail', label: 'on the path' },
  ] },
  { scenario: 'AUDIT: a place off the landscape is inconclusive', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, reach: [{ from: w(90, 90), to: w(400, 400) }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'inconclusive', label: 'inconclusive' },
    { path: 'structuredContent.result.reach.0.status', equals: 'outside_region', label: 'outside the region' },
  ] },
  { scenario: 'COMPILE: a region keeps its border', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, region: { minX: 0, minY: 60, maxX: 50, maxY: 110 }, pads: [{ location: w(25, 85, 800), radiusCm: 600 }], roughnessCm: 200 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the pad holds' },
    { path: 'structuredContent.result.cells', equals: 2601, label: '51 x 51 vertices' },
  ] },
  { scenario: 'DRY RUN: a ridge across the landscape, its border held, the pad blended back over 4 m', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, ridges: [{ points: [w(10, 60), w(60, 10)], z: 3000, widthCm: 1500 }], pads: [pad], holdBorder: true, blendCm: 400, roughnessCm: 100, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the pad holds' },
    { path: 'structuredContent.result.maxRaisedCm', gte: 500, label: 'the ridge rose' },
    { path: 'structuredContent.result.dryRun', equals: true, label: 'nothing written' },
  ] },
  { scenario: 'ERROR: a ridge with no height', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, ridges: [{ points: [w(10, 60), w(60, 10)] }], dryRun: true }, expected: 'error' },
  { scenario: 'TILES: laid by WFC, the ground pulled to them, proved', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, fromZ: 0, tiles, tileToleranceCm: 200, pads: [{ location: w(8, 8, 0), radiusCm: 500 }] }, expected: 'success', captureResult: { key: 'tileMap', fromField: 'result.tileMap' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the tiles and the pad hold on what was written' },
    { path: 'structuredContent.result.proof.tiles.status', equals: 'pass', label: 'every tile corner at its level' },
    { path: 'structuredContent.result.proof.tiles.mismatched', equals: 0, label: 'every shared corner agreed' },
    { path: 'structuredContent.result.proof.tiles.corners', gte: 64, label: 'the corners judged' },
    { path: 'structuredContent.result.proof.tiles.toleranceCm', approximately: 200, tolerance: 1, label: 'judged to the tolerance given' },
    { path: 'structuredContent.result.tileMap.width', equals: 8, label: '8 x 8 tiles' },
    { path: 'structuredContent.result.tileMap.tiles.63.2', equals: 2, label: 'the high pin is up' },
    { path: 'structuredContent.result.tileMap.tiles.0.0', equals: 0, label: 'the low pin is down' },
    { path: 'structuredContent.result.maxRaisedCm', gte: 1000, label: 'the ground rose to the upper levels' },
  ] },
  { scenario: 'AUDIT TILES: the map handed back holds on the ground as it stands', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, tileMap: '${captured:tileMap}' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.tiles.status', equals: 'pass', label: 'tiles hold' },
  ] },
  { scenario: 'Setup: a peak raised over the middle tiles', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, region: { minX: 30, minY: 30, maxX: 96, maxY: 96 }, peaks: [{ location: w(63, 63, 4000), radiusCm: 2500 }] }, expected: 'success' },
  { scenario: 'AUDIT TILES: the peak takes the middle corners off their levels', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, tileMap: '${captured:tileMap}' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.tiles.status', equals: 'fail', label: 'on tiles' },
    { path: 'structuredContent.result.tiles.maxDeviationCm', gte: 1000, label: 'by metres' },
  ] },
  { scenario: 'AUDIT TILES: with a tolerance past the peak the same corners pass', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, tileMap: '${captured:tileMap}', tileToleranceCm: 100000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tiles.status', equals: 'pass', label: 'tiles hold at a kilometre' },
    { path: 'structuredContent.result.tiles.toleranceCm', approximately: 100000, tolerance: 1, label: 'the tolerance given' },
  ] },
  { scenario: 'ERROR: pins two levels apart on side by side tiles', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, tiles: { ...tiles, pins: [{ location: w(8, 8), level: 0 }, { location: w(24, 8), level: 2 }] }, dryRun: true }, expected: 'error|TILES_UNSOLVED' },
  { scenario: 'ERROR: levels that do not rise', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, tiles: { levelsZ: [0, 0] }, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: nothing to compile', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a peak with no height', toolName: 'build_environment', arguments: { action: 'compile_terrain', landscapeName: LANDSCAPE, peaks: [{ location: w(30, 30), radiusCm: 1000 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a region past the landscape', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapeName: LANDSCAPE, region: { minX: 0, minY: 0, maxX: 400, maxY: 10 } }, expected: 'error|INVALID_REGION' },
  { scenario: 'ERROR: no such landscape', toolName: 'build_environment', arguments: { action: 'audit_terrain', landscapePath: '/Game/MCPTest/NoSuchLandscape' }, expected: 'error|LANDSCAPE_NOT_FOUND' },
  { scenario: 'Cleanup: the landscape', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [LANDSCAPE] }, expected: 'success' },
];

runToolTests('compile-terrain', testCases, {});
