#!/usr/bin/env node
// build_environment compile_vegetation and audit_vegetation: trees, shrubs and shade-loving ferns grown by competition
// over a flat landscape with a rock in the middle; the growth is proved by audit_vegetation (no two of a layer
// colliding, no shrub in a tree's shade, every instance on the ground and none on the rock), a wider footprint, a
// density ceiling, a floating instance and a cull budget each fail their rule, and bad areas and species are refused.
// (tests/mcp-tools/world/compile-vegetation.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const LANDSCAPE = `VegLandscape_${ts}`;
const ROCK = `VegRock_${ts}`;
const WIND = `VegWind_${ts}`;
const TREE = `VegTree_${ts}`;
const SHRUB = `VegShrub_${ts}`;
const FERN = `VegFern_${ts}`;
const at = { x: 900000, y: 900000, z: 0 };
// 2 x 2 components of 63 quads: 126 m a side, a metre a quad; the rock is a 4 m x 4 m block in its middle.
const area = { min: { x: at.x + 300, y: at.y + 300 }, max: { x: at.x + 12300, y: at.y + 12300 } };
const tree = { foliageType: TREE, layer: 1, collisionRadiusCm: 250, shadeRadiusCm: 300, minScale: 1, maxScale: 1.5, maxAge: 8, seedsPerYear: 2, spreadCm: 600, spreadVarianceCm: 200, initialPerHectare: 30, cullDistanceCm: { min: 8000, max: 9000 } };
const shrub = { foliageType: SHRUB, layer: 0, collisionRadiusCm: 60, shadeRadiusCm: 0, minScale: 0.5, maxScale: 1, maxAge: 4, seedsPerYear: 3, spreadCm: 150, spreadVarianceCm: 60, initialPerHectare: 600 };
const fern = { foliageType: FERN, layer: 0, collisionRadiusCm: 40, shadeRadiusCm: 0, growsInShade: true, priority: -1, minScale: 0.4, maxScale: 0.8, maxAge: 3, seedsPerYear: 3, spreadCm: 100, spreadVarianceCm: 40, initialPerHectare: 400 };
const grow = { action: 'compile_vegetation', area, species: [tree, shrub, fern], years: 15, seed: 4 };
const judged = { area, species: [{ foliageType: TREE, layer: 1, collisionRadiusCm: 250, shadeRadiusCm: 300 }, { foliageType: SHRUB, layer: 0, collisionRadiusCm: 60, shadeRadiusCm: 0 }, { foliageType: FERN, layer: 0, collisionRadiusCm: 40, shadeRadiusCm: 0, growsInShade: true }] };
// Zones laid by wave function collapse: woodland needs 6 m from the rock, woodland and meadow never touch (heath between).
const zones = { zones: [{ name: 'woodland', minClearanceCm: 600 }, { name: 'heath' }, { name: 'meadow' }], apart: [['woodland', 'meadow']], cellCm: 400, seed: 3 };
const zoned = { action: 'compile_vegetation', area, zones, clear: true, years: 15, seed: 4,
  species: [{ ...tree, zones: ['woodland'] }, { ...shrub, zones: ['heath', 'meadow'] }, { ...fern, zones: ['woodland', 'heath'] }] };
const zonedJudged = { area, zones, zoneMap: '${captured:zoneMap}',
  species: [{ ...judged.species[0], zones: ['woodland'] }, { ...judged.species[1], zones: ['heath', 'meadow'] }, { ...judged.species[2], zones: ['woodland', 'heath'] }] };
const corner = { min: { x: at.x + 400, y: at.y + 400 }, max: { x: at.x + 600, y: at.y + 600 } };

const testCases = [
  { scenario: 'Setup: a landscape', toolName: 'build_environment', arguments: { action: 'create_landscape', name: LANDSCAPE, location: at, componentCount: { x: 2, y: 2 }, quadsPerSection: 63, sectionsPerComponent: 1 }, expected: 'success' },
  { scenario: 'Setup: a rock in the middle', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: ROCK, location: { x: at.x + 6300, y: at.y + 6300, z: 100 }, scale: { x: 4, y: 4, z: 2 } }, expected: 'success' },
  { scenario: 'Setup: a tree type', toolName: 'build_environment', arguments: { action: 'create_foliage_type', name: TREE, meshPath: '/Engine/BasicShapes/Cone.Cone' }, expected: 'success' },
  { scenario: 'Setup: a shrub type', toolName: 'build_environment', arguments: { action: 'create_foliage_type', name: SHRUB, meshPath: '/Engine/BasicShapes/Sphere.Sphere' }, expected: 'success' },
  { scenario: 'Setup: a fern type', toolName: 'build_environment', arguments: { action: 'create_foliage_type', name: FERN, meshPath: '/Engine/BasicShapes/Cylinder.Cylinder' }, expected: 'success' },
  { scenario: 'DRY RUN: grown and judged, nothing written', toolName: 'build_environment', arguments: { ...grow, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'the growth passes its own rules' },
    { path: 'structuredContent.result.placed', equals: 0, label: 'nothing written' },
    { path: 'structuredContent.result.proof.instances', gte: 100, label: 'plants grown' },
  ] },
  { scenario: 'DRY RUN: at most 50 plants, the ground traced every 2 m', toolName: 'build_environment', arguments: { ...grow, maxPlants: 50, groundCellCm: 200, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.capped', equals: true, label: 'maxPlants held seeds back' },
    { path: 'structuredContent.result.groundCellCm', equals: 200, label: 'traced at the spacing given' },
    { path: 'structuredContent.result.proof.instances', lte: 50, label: 'no more than 50 grown' },
  ] },
  { scenario: 'COMPILE: grown, written and proved', toolName: 'build_environment', arguments: { ...grow, wind: { name: WIND, yawDeg: 45, strength: 0.4, speed: 0.2 } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every rule holds on what was written' },
    { path: 'structuredContent.result.placed', gte: 100, label: 'instances written' },
    { path: 'structuredContent.result.crowdedOut', gte: 1, label: 'competition thinned them' },
    { path: 'structuredContent.result.proof.rules.overlap.failed', equals: 0, label: 'no two of a layer collide' },
    { path: 'structuredContent.result.proof.rules.shade.failed', equals: 0, label: 'no shrub in a tree\'s shade' },
    { path: 'structuredContent.result.proof.rules.grounded.failed', equals: 0, label: 'every instance on the ground, none on the rock' },
    { path: 'structuredContent.result.proof.rules.grounded.checked', gte: 100, label: 'each one traced' },
    { path: 'structuredContent.result.proof.species.0.cullDistanceCm', equals: 9000, label: 'the tree\'s cull distance written' },
    { path: 'structuredContent.result.windSource', equals: WIND, label: 'the wind set' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'AUDIT: the same rules pass on what stands', toolName: 'build_environment', arguments: { action: 'audit_vegetation', ...judged }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.windSources', gte: 1, label: 'the wind source is seen' },
  ] },
  { scenario: 'AUDIT: a wider shrub footprint than grown collides', toolName: 'build_environment', arguments: { action: 'audit_vegetation', area, species: [{ foliageType: SHRUB, collisionRadiusCm: 300 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.overlap.failed', gte: 1, label: 'on the overlap rule' },
    { path: 'structuredContent.result.violations.0.rule', equals: 'overlap', label: 'named' },
  ] },
  { scenario: 'AUDIT: a density ceiling of one shrub a hectare', toolName: 'build_environment', arguments: { action: 'audit_vegetation', area, species: [{ foliageType: SHRUB, collisionRadiusCm: 60, maxPerHectare: 1 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.density.failed', equals: 1, label: 'on density' },
  ] },
  { scenario: 'Setup: a shrub floating 5 m up in a corner', toolName: 'build_environment', arguments: { action: 'add_foliage_instances', foliageType: SHRUB, transforms: [{ location: { x: at.x + 500, y: at.y + 500, z: 500 } }] }, expected: 'success' },
  { scenario: 'AUDIT: the floating shrub is off the ground', toolName: 'build_environment', arguments: { action: 'audit_vegetation', area: corner, species: [{ foliageType: SHRUB }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.grounded.failed', gte: 1, label: 'on grounded' },
    { path: 'structuredContent.result.rules.grounded.inconclusive', equals: 0, label: 'the ground under it was found' },
  ] },
  { scenario: 'AUDIT: 10 m of grounding tolerance takes the floating shrub', toolName: 'build_environment', arguments: { action: 'audit_vegetation', area: corner, species: [{ foliageType: SHRUB }], groundToleranceCm: 1000 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rules.grounded.failed', equals: 0, label: '5 m up is within 10 m' },
    { path: 'structuredContent.result.rules.grounded.checked', gte: 1, label: 'it was judged' },
  ] },
  { scenario: 'AUDIT: shrubs as grown (away from the floating one) with half their footprints allowed to overlap', toolName: 'build_environment', arguments: { action: 'audit_vegetation', area: { min: { x: at.x + 1000, y: at.y + 1000 }, max: area.max }, species: [{ foliageType: SHRUB, collisionRadiusCm: 60 }], allowedOverlap: 0.5 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rules.overlap.failed', equals: 0, label: 'none collide' },
    { path: 'structuredContent.result.rules.overlap.checked', gte: 1, label: 'the shrubs judged' },
  ] },
  { scenario: 'Setup: a 100 m cull budget', toolName: 'system_control', arguments: { action: 'set_budgets', budgets: { maxFoliageCullDistanceCm: 10000 } }, expected: 'success' },
  { scenario: 'AUDIT: shrubs and ferns are never culled, over the budget', toolName: 'build_environment', arguments: { action: 'audit_vegetation', ...judged }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rules.cull.failed', equals: 2, label: 'the two never culled' },
    { path: 'structuredContent.result.rules.cull.checked', equals: 3, label: 'all three judged' },
  ] },
  { scenario: 'AUDIT: judged for a platform the manifest does not list, the budget rules are undecided', toolName: 'build_environment', arguments: { action: 'audit_vegetation', ...judged, platform: `NoPlatform_${ts}` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rules.cull.inconclusive', equals: 1, label: 'cull not judged' },
    { path: 'structuredContent.result.rules.cull.failed', equals: 0, label: 'nor failed' },
  ] },
  { scenario: 'AUDIT BUDGETS: the level\'s foliage over its cull budget', toolName: 'system_control', arguments: { action: 'audit_budgets', checks: ['foliage_cull', 'foliage_instances'] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.checks.0.status', equals: 'over', label: 'foliage_cull over' },
    { path: 'structuredContent.result.checks.1.status', equals: 'not_budgeted', label: 'instances not budgeted' },
    { path: 'structuredContent.result.checks.1.measured', gte: 100, label: 'but counted' },
  ] },
  { scenario: 'Cleanup: the cull budget', toolName: 'system_control', arguments: { action: 'set_budgets', budgets: { maxFoliageCullDistanceCm: null } }, expected: 'success' },
  { scenario: 'ZONES: laid by WFC, each species grown only in its zones, proved', toolName: 'build_environment', arguments: zoned, expected: 'success', captureResult: { key: 'zoneMap', fromField: 'result.zoneMap' }, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every rule holds, zones too' },
    { path: 'structuredContent.result.placed', gte: 100, label: 'instances written' },
    { path: 'structuredContent.result.proof.rules.zones.failed', equals: 0, label: 'no plant outside its zones, no apart pair touching' },
    { path: 'structuredContent.result.proof.rules.zones.inconclusive', equals: 0, label: 'the map was judged' },
    { path: 'structuredContent.result.proof.rules.zones.checked', gte: 100, label: 'cells and plants checked' },
    { path: 'structuredContent.result.zoneMap.width', equals: 30, label: 'a 30 x 30 cell map' },
    { path: 'structuredContent.result.zoneMap.cellsPerZone.0', gte: 1, label: 'woodland laid' },
    { path: 'structuredContent.result.zoneMap.cellsPerZone.2', gte: 1, label: 'meadow laid' },
  ] },
  { scenario: 'AUDIT ZONES: the map handed back passes on the ground read again', toolName: 'build_environment', arguments: { action: 'audit_vegetation', ...zonedJudged }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.zones.failed', equals: 0, label: 'zones hold' },
  ] },
  { scenario: 'AUDIT ZONES: trees judged as meadow plants are outside their zone', toolName: 'build_environment', arguments: { action: 'audit_vegetation', ...zonedJudged, species: [{ ...zonedJudged.species[0], zones: ['meadow'] }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.zones.failed', gte: 1, label: 'on zones' },
  ] },
  { scenario: 'AUDIT ZONES: heath kept apart from woodland too, which the map lays side by side', toolName: 'build_environment', arguments: { action: 'audit_vegetation', ...zonedJudged, zones: { ...zones, apart: [['woodland', 'meadow'], ['woodland', 'heath']] } }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.zones.failed', gte: 1, label: 'on zones' },
  ] },
  { scenario: 'AUDIT ZONES: zones without the map are undecided', toolName: 'build_environment', arguments: { action: 'audit_vegetation', area, zones, species: zonedJudged.species }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'inconclusive', label: 'inconclusive' },
    { path: 'structuredContent.result.rules.zones.inconclusive', equals: 1, label: 'on zones' },
  ] },
  { scenario: 'ERROR: a zoning no ground suits', toolName: 'build_environment', arguments: { ...zoned, zones: { zones: [{ name: 'peak', heightCm: { min: 50000, max: 60000 } }] }, species: [tree], dryRun: true }, expected: 'error|ZONES_UNSOLVED' },
  { scenario: 'ERROR: a species naming a zone not asked for', toolName: 'build_environment', arguments: { ...zoned, species: [{ ...tree, zones: ['swamp'] }], dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: an area with no ground under it', toolName: 'build_environment', arguments: { ...grow, area: { min: { x: -9000000, y: -9000000 }, max: { x: -8990000, y: -8990000 } }, dryRun: true }, expected: 'error|NO_GROUND' },
  { scenario: 'ERROR: a species that does not exist', toolName: 'build_environment', arguments: { ...grow, species: [{ foliageType: `NoSuchType_${ts}` }], dryRun: true }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: no area', toolName: 'build_environment', arguments: { action: 'compile_vegetation', species: [tree] }, expected: 'error' },
  { scenario: 'ERROR: an area too small', toolName: 'build_environment', arguments: { ...grow, area: { min: { x: 0, y: 0 }, max: { x: 10, y: 10 } } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: tree instances', toolName: 'build_environment', arguments: { action: 'remove_foliage', foliageType: TREE }, expected: 'success' },
  { scenario: 'Cleanup: shrub instances', toolName: 'build_environment', arguments: { action: 'remove_foliage', foliageType: SHRUB }, expected: 'success' },
  { scenario: 'Cleanup: fern instances', toolName: 'build_environment', arguments: { action: 'remove_foliage', foliageType: FERN }, expected: 'success' },
  { scenario: 'Cleanup: the landscape, rock and wind', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [LANDSCAPE, ROCK, WIND] }, expected: 'success' },
];

runToolTests('compile-vegetation', testCases, {});
