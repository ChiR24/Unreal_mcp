#!/usr/bin/env node
// manage_pcg compile_biome and verify_biome: trees and shrubs grown over a landscape with a hill and a road through it,
// a sightline kept open across it; the PCG generation is proved by verify_biome (every rule on every instance), a wider
// road clearance than the biome kept fails on the road rule, a density no spacing can hold stops short as no_room, and
// bad species, meshes, roads, actors and names are refused. Landmarks are laid by their relations first (CP-SAT, the walk in
// the loop, annealing) and proved where they stand with the plants grown round them; a layout that cannot exist is refused.
// (tests/mcp-tools/world/compile-biome.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Biome_${ts}`;
const LANDSCAPE = `BiomeLandscape_${ts}`;
const ROAD = `BiomeRoad_${ts}`;
const BIOME = `Biome_${ts}`;
const PILLAR = `BiomePillar_${ts}`;
const WALL = `BiomeWall_${ts}`;
const DECK = `BiomeDeck_${ts}`;
const BIOME3 = `BiomeDeckPlants_${ts}`;
const at = { x: 700000, y: 700000, z: 0 };
// 2 x 2 components of 63 quads: 126 m a side, a metre a quad; a hill in one corner, the road across the middle.
const bounds = { min: { x: at.x + 500, y: at.y + 500 }, max: { x: at.x + 12100, y: at.y + 12100 } };
const tree = { name: 'Tree', meshPath: '/Engine/BasicShapes/Cone.Cone', densityPerHa: 60, slope: [0, 25], scale: [2, 3] };
const shrub = { name: 'Shrub', meshPath: '/Engine/BasicShapes/Sphere.Sphere', densityPerHa: 400, spacingCm: 150, scale: [0.3, 0.6] };
const sightline = { from: { x: at.x + 1000, y: at.y + 9500, z: 150 }, to: { x: at.x + 11600, y: at.y + 9500, z: 150 }, radiusCm: 50 };
const rules = { bounds, species: [tree, shrub], roads: [{ actor: ROAD, clearanceCm: 400 }], sightlines: [sightline] };
// A camp by the road facing it, a tower 40 m from the camp seen from the road, a well beside the camp; the plants grow round them.
const BIOME2 = `BiomeLandmarks_${ts}`;
const camp = { name: 'Camp', meshPath: '/Engine/BasicShapes/Cylinder.Cylinder', radiusCm: 250, near: [{ to: 'road', withinCm: 1500 }], faces: 'road' };
const tower = { name: 'Tower', meshPath: '/Engine/BasicShapes/Cube.Cube', radiusCm: 200, far: [{ to: 'Camp', atLeastCm: 4000 }], seenFrom: [{ x: at.x + 6000, y: at.y + 6300, z: 200 }] };
const well = { name: 'Well', meshPath: '/Engine/BasicShapes/Plane.Plane', radiusCm: 150, near: [{ to: 'Camp', withinCm: 900 }] };
const laid = { ...rules, landmarks: [camp, tower, well] };

const testCases = [
  { scenario: 'Setup: a landscape', toolName: 'build_environment', arguments: { action: 'create_landscape', name: LANDSCAPE, location: at, componentCount: { x: 2, y: 2 }, quadsPerSection: 63, sectionsPerComponent: 1 }, expected: 'success' },
  { scenario: 'Setup: a hill in one corner', toolName: 'build_environment', arguments: { action: 'sculpt', landscapeName: LANDSCAPE, tool: 'Raise', location: { x: at.x + 9500, y: at.y + 3000, z: 0 }, radius: 2500, falloff: 0.5, strength: 20 }, expected: 'success' },
  { scenario: 'Setup: a road across the middle', toolName: 'build_environment', arguments: { action: 'create_road_spline', name: ROAD, points: [{ position: { x: at.x + 300, y: at.y + 6300, z: 10 } }, { position: { x: at.x + 12300, y: at.y + 6300, z: 10 } }], width: 600 }, expected: 'success' },
  { scenario: 'DRY RUN: solved, nothing built', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...rules, actorName: BIOME, dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.instances', gte: 100, label: 'trees and shrubs solved' },
    { path: 'structuredContent.result.species.0.stop', equals: 'reached', label: 'the trees reach their density' },
    { path: 'structuredContent.result.ground.obstacleSamples', gte: 1, label: 'the road slab is an obstacle' },
  ] },
  { scenario: 'COMPILE: built as a PCG graph and proved', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...rules, actorName: BIOME, graphPath: `${FOLDER}/PCG_Biome`, seed: 3, cellCm: 100, maxInstances: 5000, save: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.generated', equals: true, label: 'the PCG generation finished' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every rule holds on every spawned instance' },
    { path: 'structuredContent.result.proof.instances', gte: 100, label: 'the spawned instances were judged' },
    { path: 'structuredContent.result.proof.rules.road.failed', equals: 0, label: 'none on the road\'s verge' },
    { path: 'structuredContent.result.proof.rules.spacing.failed', equals: 0, label: 'none too near another' },
    { path: 'structuredContent.result.proof.sightlines.0.status', equals: 'clear', label: 'the sightline stays open' },
    { path: 'structuredContent.result.graphSaved', equals: false, label: 'save false leaves the graph unsaved' },
  ] },
  { scenario: 'VERIFY: the same rules hold', toolName: 'manage_pcg', arguments: { action: 'verify_biome', ...rules, actorName: BIOME }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
  ] },
  // A sightline from a 6 m pillar's top over a 5 m wall: from its pivot (3 m up) the wall would be in the way.
  { scenario: 'Setup: a pillar to look from', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: PILLAR, location: { x: at.x + 1000, y: at.y + 9500, z: 300 }, scale: { x: 1, y: 1, z: 6 } }, expected: 'success' },
  { scenario: 'Setup: a wall across the view, 5 m high', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: WALL, location: { x: at.x + 6300, y: at.y + 9500, z: 250 }, scale: { x: 0.5, y: 4, z: 5 } }, expected: 'success' },
  { scenario: 'VERIFY: a sightline from an actor starts on its top and passes through it', toolName: 'manage_pcg', arguments: { action: 'verify_biome', ...rules, sightlines: [{ from: PILLAR, to: { x: at.x + 11600, y: at.y + 9500, z: 600 }, radiusCm: 20 }], actorName: BIOME }, expected: 'success', assertions: [
    { path: 'structuredContent.result.sightlines.0.status', equals: 'clear', label: 'over the wall, the pillar not in its own way' },
  ] },
  // A 40 cm deck as ground, 12 m wide, sampled only every 5 m: at its edges the samples' blend is off the ground by up to
  // 40 cm, so the plants solved there are dropped on the ground traced under them before the graph is written.
  { scenario: 'Setup: a low deck that counts as ground', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: DECK, location: { x: at.x + 4000, y: at.y + 3000, z: 20 }, scale: { x: 12, y: 12, z: 0.4 } }, expected: 'success' },
  { scenario: 'COMPILE: on ground sampled coarser than its edges, the plants the real ground fails are dropped', toolName: 'manage_pcg', arguments: { action: 'compile_biome', bounds: { min: { x: at.x + 1500, y: at.y + 500 }, max: { x: at.x + 6500, y: at.y + 5500 } }, species: [{ ...shrub, densityPerHa: 2000, spacingCm: 60 }], groundActors: [LANDSCAPE, DECK], actorName: BIOME3, graphPath: `${FOLDER}/PCG_Deck`, cellCm: 500, seed: 2, save: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.species.0.offGround', gte: 1, label: 'some dropped at the deck\'s edges' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every one left stands on the ground' },
  ] },
  { scenario: 'Cleanup: deck and its biome', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [DECK, BIOME3] }, expected: 'success' },
  { scenario: 'Cleanup: pillar and wall', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [PILLAR, WALL] }, expected: 'success' },
  { scenario: 'VERIFY: a wider road clearance than the biome kept fails', toolName: 'manage_pcg', arguments: { action: 'verify_biome', ...rules, roads: [{ actor: ROAD, clearanceCm: 3000 }], actorName: BIOME, groundActors: [LANDSCAPE] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.road.failed', gte: 1, label: 'on the road rule' },
    { path: 'structuredContent.result.violations.0.rule', equals: 'road', label: 'named in violations' },
  ] },
  { scenario: 'COMPILE AGAIN: the same actor, compiled in place', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...rules, species: [{ ...tree, alignToNormal: true, clumping: 0.5, clumpSizeCm: 3000, height: [-1000, 5000], radiusCm: 60, spacingCm: 400 }], actorName: BIOME, graphPath: `${FOLDER}/PCG_Biome`, groundActors: [LANDSCAPE], save: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.graphSaved', equals: true, label: 'saved' },
  ] },
  // The landmark biome grows on the same ground: the first one goes, so no plant of it stands among the new.
  { scenario: 'Setup: the first biome goes', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [BIOME] }, expected: 'success' },
  { scenario: 'COMPILE: landmarks laid by their relations, the plants round them', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, actorName: BIOME2, graphPath: `${FOLDER}/PCG_Landmarks`, seed: 5, cellCm: 100, maxInstances: 5000, save: false }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.layout.placed', equals: true, label: 'a layout holds' },
    { path: 'structuredContent.result.layout.solver', equals: 'cp-sat', label: 'laid by CP-SAT' },
    { path: 'structuredContent.result.layout.gridOptimal', equals: true, label: 'proved the flattest grid choice' },
    { path: 'structuredContent.result.layout.landmarks.1.candidates', gte: 10, label: 'the tower had spots of its own' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'every rule holds, landmarks and plants' },
    { path: 'structuredContent.result.proof.rules.landmark_placed.failed', equals: 0, label: 'one of each' },
    { path: 'structuredContent.result.proof.rules.landmark_rules.failed', equals: 0, label: 'their own rules where they stand' },
    { path: 'structuredContent.result.proof.rules.landmark_pair.failed', equals: 0, label: 'apart, the well near the camp, the tower far' },
    { path: 'structuredContent.result.proof.rules.landmark_clear.failed', equals: 0, label: 'no plant on one' },
    { path: 'structuredContent.result.proof.rules.landmark_reach.checked', equals: 3, label: 'each walked to' },
    { path: 'structuredContent.result.proof.rules.landmark_reach.failed', equals: 0, label: 'round the plants' },
    { path: 'structuredContent.result.layout.navmesh.reached', equals: true, label: 'walked to on a Recast nav mesh of the ground' },
    { path: 'structuredContent.result.layout.navmesh.rounds', gte: 1, label: 'the nav mesh asked' },
    { path: 'structuredContent.result.layout.navmesh.polysReached', gte: 1, label: 'from the road' },
    { path: 'structuredContent.result.proof.rules.landmark_faces.failed', equals: 0, label: 'the camp faces the road' },
    { path: 'structuredContent.result.proof.rules.landmark_seen.failed', equals: 0, label: 'the tower seen from the road' },
  ] },
  { scenario: 'VERIFY: the landmarks hold where they stand', toolName: 'manage_pcg', arguments: { action: 'verify_biome', ...laid, actorName: BIOME2 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.landmarks', length: 3, label: 'all three judged' },
  ] },
  { scenario: 'VERIFY: a tower asked 200 m from the camp (past the far corner) fails the pair rule', toolName: 'manage_pcg', arguments: { action: 'verify_biome', ...laid, landmarks: [camp, { ...tower, far: [{ to: 'Camp', atLeastCm: 20000 }] }, well], actorName: BIOME2 }, expected: 'success', assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.landmark_pair.failed', gte: 1, label: 'on the pair rule' },
  ] },
  { scenario: 'DRY RUN: a post within 1.2 m of a spot between the coarse candidates is laid on a finer grid', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...rules, landmarks: [{ name: 'Post', meshPath: '/Engine/BasicShapes/Cylinder.Cylinder', radiusCm: 50, near: [{ to: { x: at.x + 2630, y: at.y + 2630 }, withinCm: 120 }] }], dryRun: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.layout.placed', equals: true, label: 'laid' },
    { path: 'structuredContent.result.layout.refinements', gte: 1, label: 'on a finer grid than the first' },
    { path: 'structuredContent.result.layout.stride', lte: 3, label: 'candidates closer than the first grid' },
  ] },
  // The point is on open ground 10 m off the road: a walk starts only from ground it can stand on, not the road slab.
  { scenario: 'DRY RUN: walked from a point of its own on a gentler slope, a wider gap and walkway, no annealing, two nav rounds at most', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, walkFrom: [{ x: at.x + 3000, y: at.y + 7300, z: 50 }], walkSlopeDeg: 25, walkwayCm: 150, landmarkGapCm: 300, landmarkSeconds: 20, landmarkAnnealSteps: 0, navRounds: 2, dryRun: true }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.layout.placed', equals: true, label: 'a layout holds' },
    { path: 'structuredContent.result.layout.annealAccepted', equals: 0, label: 'left on the grid spots' },
    { path: 'structuredContent.result.layout.navmesh.rounds', lte: 2, label: 'no more nav rounds than asked' },
    { path: 'structuredContent.result.layout.navmesh.maxSlopeDeg', approximately: 25, tolerance: 0.01, label: 'the agent climbs no steeper than walkSlopeDeg' },
  ] },
  { scenario: 'DRY RUN: navRounds 0 walks the grid alone', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, navRounds: 0, landmarkSeconds: 10, dryRun: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: 'structuredContent.result.layout.placed', equals: true, label: 'a layout holds' },
    { path: 'structuredContent.result.layout.navmesh', exists: false, label: 'no nav mesh asked' },
  ] },
  { scenario: 'ERROR: walkFrom an actor the level has not', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, walkFrom: [`NoStart_${ts}`], dryRun: true }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: walkSlopeDeg past 90', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, walkSlopeDeg: 120, dryRun: true }, expected: 'error' },
  { scenario: 'ERROR: a well 1 m from the camp has no layout', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, landmarks: [camp, tower, { ...well, near: [{ to: 'Camp', withinCm: 100 }] }], actorName: BIOME2, dryRun: true }, expected: 'error|LANDMARKS_INFEASIBLE' },
  { scenario: 'ERROR: a landmark on a species mesh', toolName: 'manage_pcg', arguments: { action: 'compile_biome', ...laid, landmarks: [{ ...camp, meshPath: tree.meshPath }], dryRun: true }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'DRY RUN: a density 10 m spacing cannot hold stops short', toolName: 'manage_pcg', arguments: { action: 'compile_biome', bounds, species: [{ ...shrub, densityPerHa: 5000, spacingCm: 1000 }], dryRun: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.species.0.stop', equals: 'no_room', label: 'no_room' },
  ] },
  { scenario: 'ERROR: no species', toolName: 'manage_pcg', arguments: { action: 'compile_biome', bounds, species: [] }, expected: 'error|OUT_OF_RANGE' },
  { scenario: 'ERROR: not a mesh', toolName: 'manage_pcg', arguments: { action: 'compile_biome', bounds, species: [{ meshPath: '/Game/NoSuchMesh' }] }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: no such road', toolName: 'manage_pcg', arguments: { action: 'compile_biome', bounds, species: [tree], roads: [{ actor: `NoRoad_${ts}` }] }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ERROR: an actor that is no biome', toolName: 'manage_pcg', arguments: { action: 'compile_biome', bounds, species: [tree], actorName: LANDSCAPE }, expected: 'error|NAME_TAKEN' },
  { scenario: 'ERROR: verify an actor not in the level', toolName: 'manage_pcg', arguments: { action: 'verify_biome', bounds, species: [tree], actorName: `NoBiome_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'Cleanup: biome, road and landscape', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [BIOME2, ROAD, LANDSCAPE] }, expected: 'success' },
];

runToolTests('compile-biome', testCases, { folder: FOLDER, absentOn: ['PCG_PLUGIN_NOT_AVAILABLE'] });
