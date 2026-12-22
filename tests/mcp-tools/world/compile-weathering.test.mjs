#!/usr/bin/env node
// build_environment compile_weathering and audit_decals: a block standing on a floor is weathered by slanting rain,
// splash from the ground and dust from the sky; each layer's decals land on the block where its agent gathered (splash
// low, dust on the roof), and the laid decals are proved by audit_decals (on a surface, square to it, each layer at its
// own sort order). A decal lifted off its surface and two decals of one sort order with different materials overlapping
// fail their rules, and a missing actor, a material that is no decal and a dry run are handled. Wear laid as a map by
// wave function collapse keeps layers kept apart out of side by side cells, proved by audit_decals' wear rule.
// (tests/mcp-tools/world/compile-weathering.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = '/Game/MCPTest';
const GRIME = `${FOLDER}/M_Grime_${ts}`;
const DIRT = `${FOLDER}/M_Dirt_${ts}`;
const FLOOR = `WeatherFloor_${ts}`;
const RUIN = `WeatherRuin_${ts}`;
const LABEL = `W_${ts}`;
const at = { x: 400000, y: 400000, z: 0 };
// The floor's top is at z 10; the block is 4 m x 4 m x 3 m on it, from z 10 to 310.
const layers = [
  { materialPath: GRIME, agent: 'rain', count: 6, widthCm: 80, heightCm: 160 },
  { materialPath: DIRT, agent: 'splash', count: 4, widthCm: 100, heightCm: 60 },
  { materialPath: DIRT, agent: 'dust', count: 3, widthCm: 100, heightCm: 100 },
];
const weather = { action: 'compile_weathering', actors: [RUIN], layers, rainDirection: { x: 0.5, y: 0, z: -1 }, particles: 4000, seed: 3, label: LABEL };
// Wear as a map: streaks never side by side nor beside dirt, required in the cell rain gathered most in.
const wearLayers = [
  { name: 'streak', materialPath: GRIME, agent: 'rain', widthCm: 80, heightCm: 90, requireShare: 1 },
  { name: 'dirt', materialPath: DIRT, agent: 'splash', widthCm: 90, heightCm: 60 },
];
const wear = { cellCm: 100, apart: [['streak', 'streak'], ['streak', 'dirt']], seed: 2 };
const worn = { action: 'compile_weathering', actors: [RUIN], layers: wearLayers, wear, rainDirection: { x: 0.5, y: 0, z: -1 }, particles: 4000, seed: 3, label: `WL_${ts}` };
const box = { min: { x: at.x - 600, y: at.y - 600, z: -100 }, max: { x: at.x + 600, y: at.y + 600, z: 600 } };

const testCases = [
  { scenario: 'Setup: a grime decal material', toolName: 'manage_asset', arguments: { action: 'create_material', kind: 'decal', name: `M_Grime_${ts}`, path: FOLDER }, expected: 'success' },
  { scenario: 'Setup: a dirt decal material', toolName: 'manage_asset', arguments: { action: 'create_material', kind: 'decal', name: `M_Dirt_${ts}`, path: FOLDER }, expected: 'success' },
  { scenario: 'Setup: a 30 m floor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: FLOOR, location: at, scale: { x: 30, y: 30, z: 0.2 } }, expected: 'success' },
  { scenario: 'Setup: a block on it', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: RUIN, location: { x: at.x, y: at.y, z: 160 }, scale: { x: 4, y: 4, z: 3 } }, expected: 'success' },
  { scenario: 'DRY RUN: spots found, nothing laid', toolName: 'build_environment', arguments: { ...weather, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.placed', equals: 0, label: 'nothing laid' },
    { path: 'structuredContent.result.verdict', equals: 'not_run', label: 'nothing to prove' },
    { path: 'structuredContent.result.layers.0.count', gte: 1, label: 'rain spots found' },
  ] },
  { scenario: 'COMPILE: weathered and proved', toolName: 'build_environment', arguments: weather, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every decal proved' },
    { path: 'structuredContent.result.placed', gte: 6, label: 'decals laid' },
    { path: 'structuredContent.result.layers.0.spots.0.on', equals: RUIN, label: 'rain marks the block' },
    { path: 'structuredContent.result.layers.1.spots.0.location.2', approximately: 85, tolerance: 75, label: 'splash stays low (10-160 cm)' },
    { path: 'structuredContent.result.layers.2.spots.0.normal.2', gte: 0.9, label: 'dust settles on what faces up' },
    { path: 'structuredContent.result.agents.rain.landed', gte: 100, label: 'rain reached it' },
    { path: 'structuredContent.result.proof.rules.surface.failed', equals: 0, label: 'every decal on a surface' },
    { path: 'structuredContent.result.proof.rules.facing.failed', equals: 0, label: 'square to it' },
    { path: 'structuredContent.result.proof.rules.sort.failed', equals: 0, label: 'no draw order left to chance' },
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'one undo step' },
  ] },
  { scenario: 'AUDIT: the decals in the box pass', toolName: 'build_environment', arguments: { action: 'audit_decals', area: box }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.decals', gte: 6, label: 'all judged' },
  ] },
  { scenario: 'AUDIT: the same decals judged square to within 89 degrees', toolName: 'build_environment', arguments: { action: 'audit_decals', area: box, maxFacingDeg: 89 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.rules.facing.failed', equals: 0, label: 'none smears' },
    { path: 'structuredContent.result.rules.facing.checked', gte: 6, label: 'each that met a surface judged' },
  ] },
  { scenario: 'Setup: lift one decal 50 m up', toolName: 'control_actor', arguments: { action: 'set_actor_location', actorName: `${LABEL}_01`, location: { x: at.x, y: at.y, z: 5000 } }, expected: 'success' },
  { scenario: 'AUDIT: the lifted decal projects onto nothing', toolName: 'build_environment', arguments: { action: 'audit_decals', decals: [`${LABEL}_01`] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.surface.failed', equals: 1, label: 'on the surface rule' },
  ] },
  { scenario: 'Setup: a grime decal on the floor', toolName: 'build_environment', arguments: { action: 'place_decals', materialPath: GRIME, points: [{ x: at.x + 1000, y: at.y, z: 200 }], label: `SortA_${ts}` }, expected: 'success' },
  { scenario: 'Setup: a dirt decal over it at the same sort order', toolName: 'build_environment', arguments: { action: 'place_decals', materialPath: DIRT, points: [{ x: at.x + 1050, y: at.y, z: 200 }], label: `SortB_${ts}` }, expected: 'success' },
  { scenario: 'AUDIT: their draw order is left to chance', toolName: 'build_environment', arguments: { action: 'audit_decals', decals: [`SortA_${ts}_01`, `SortB_${ts}_01`] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.sort.failed', equals: 1, label: 'on sort' },
    { path: 'structuredContent.result.violations.0.rule', equals: 'sort', label: 'named' },
  ] },
  { scenario: 'ERROR: an actor that is not there', toolName: 'build_environment', arguments: { ...weather, actors: [`NoRuin_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: a material that is no decal', toolName: 'build_environment', arguments: { ...weather, layers: [{ materialPath: '/Engine/BasicShapes/BasicShapeMaterial', agent: 'rain' }] }, expected: 'error|DECAL_MATERIAL_REQUIRED' },
  { scenario: 'ERROR: a decal that is not there', toolName: 'build_environment', arguments: { action: 'audit_decals', decals: [`NoDecal_${ts}`] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: the decals', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: 'mcp.decal' }, expected: 'success' },
  { scenario: 'WEAR: laid as a map by WFC and proved', toolName: 'build_environment', arguments: worn, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every decal proved, wear too' },
    { path: 'structuredContent.result.wear.laid', gte: 2, label: 'decals laid from the map' },
    { path: 'structuredContent.result.wear.required', gte: 1, label: 'cells required worn' },
    { path: 'structuredContent.result.wear.planes', gte: 2, label: 'several face planes' },
    { path: 'structuredContent.result.proof.rules.wear.failed', equals: 0, label: 'no streak beside a streak or dirt' },
    { path: 'structuredContent.result.proof.rules.wear.checked', gte: 2, label: 'judged' },
  ] },
  { scenario: 'AUDIT WEAR: the wear in the box passes on its own', toolName: 'build_environment', arguments: { action: 'audit_decals', area: box, wear, layers: [{ name: 'streak', materialPath: GRIME }, { name: 'dirt', materialPath: DIRT }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.rules.wear.failed', equals: 0, label: 'wear holds' },
  ] },
  { scenario: 'Setup: two grime decals side by side on the roof', toolName: 'build_environment', arguments: { action: 'place_decals', materialPath: GRIME, points: [{ x: at.x + 30, y: at.y + 30, z: 400 }, { x: at.x + 130, y: at.y + 30, z: 400 }], label: `Beside_${ts}` }, expected: 'success' },
  { scenario: 'AUDIT WEAR: two streaks side by side fail', toolName: 'build_environment', arguments: { action: 'audit_decals', decals: [`Beside_${ts}_01`, `Beside_${ts}_02`], wear: { cellCm: 100, apart: [['streak', 'streak']] }, layers: [{ name: 'streak', materialPath: GRIME }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.wear.failed', equals: 1, label: 'on wear' },
    { path: 'structuredContent.result.rules.wear.checked', equals: 2, label: 'both judged' },
  ] },
  { scenario: 'ERROR: an audit whose apart names a layer not given', toolName: 'build_environment', arguments: { action: 'audit_decals', decals: [`Beside_${ts}_01`], wear, layers: [{ name: 'streak', materialPath: GRIME }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: streaks required wherever rain fell, never side by side', toolName: 'build_environment', arguments: { ...worn, layers: [{ ...wearLayers[0], minShare: 0.01, requireShare: 0.01 }], wear: { cellCm: 100, apart: [['streak', 'streak']] }, dryRun: true }, expected: 'error|WEAR_UNSOLVED' },
  { scenario: 'ERROR: apart names a layer not given', toolName: 'build_environment', arguments: { ...worn, wear: { apart: [['streak', 'moss']] }, dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Cleanup: the wear decals', toolName: 'control_actor', arguments: { action: 'delete', deleteScope: 'by_tag', tag: 'mcp.decal' }, expected: 'success' },
  { scenario: 'Cleanup: floor and block', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [FLOOR, RUIN] }, expected: 'success' },
  { scenario: 'Cleanup: the decal materials', toolName: 'manage_asset', arguments: { action: 'delete', paths: [GRIME, DIRT], force: true }, expected: 'success' },
];

runToolTests('compile-weathering', testCases, {});
