#!/usr/bin/env node
// manage_pcg decompile_placement: a fence row, a grid of pillars, a ring of cones facing its centre and two stray
// spheres, placed by hand, are read back as a row, a grid and a ring rule (the strays as points), written as a PCG graph,
// regrown and proved equal to the originals; replace removes the originals once proved; too few actors are refused, by tag or by an outliner folder; named actors and explicit tolerances read the same rules.
// (tests/mcp-tools/world/decompile-placement.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const TAG = `mcp.decompile_${ts}`;
const x0 = 1600000, y0 = 600000;
const spawn = (name, shape, x, y, z, yaw, s) => ({ scenario: `Setup: ${name}`, toolName: 'control_actor', arguments: { action: 'spawn', classPath: `/Engine/BasicShapes/${shape}`, actorName: `DP${name}_${ts}`, location: { x: x0 + x, y: y0 + y, z }, rotation: { pitch: 0, yaw, roll: 0 }, scale: s, tags: [TAG] }, expected: 'success' });
const setup = [];
for (let i = 0; i < 8; i++) setup.push(spawn(`Fence${i}`, 'Cylinder', 200 * i, 600, 50, 90, { x: 0.3, y: 0.3, z: 1 }));
for (let i = 0; i < 3; i++) for (let j = 0; j < 4; j++) setup.push(spawn(`Pillar${i}${j}`, 'Cube', -2000 + 300 * j, 400 * i, 100, 0, { x: 0.5, y: 0.5, z: 2 }));
for (let i = 0; i < 8; i++) {
  const t = (45 * i * Math.PI) / 180;
  setup.push(spawn(`Chair${i}`, 'Cone', 3000 + 400 * Math.cos(t), 400 * Math.sin(t), 50, ((45 * i + 180 + 180) % 360) - 180, { x: 1, y: 1, z: 1 }));
}
setup.push(spawn('RockA', 'Sphere', 13, 777, 50, 41, { x: 1.3, y: 1.3, z: 1.3 }));
setup.push(spawn('RockB', 'Sphere', -420, 1495, 50, -160, { x: 0.8, y: 0.8, z: 0.8 }));

const R = 'structuredContent.result';
const testCases = [
  // A blank level of the suite's own, not whatever level an earlier suite left open.
  { scenario: 'Setup: a blank level of its own', toolName: 'manage_level', arguments: { action: 'create_level', levelName: `DecompileLevel_${ts}`, levelPath: '/Game/MCPTest/Levels', useWorldPartition: false, discardUnsaved: true }, expected: 'success' },
  ...setup,
  { scenario: 'DRY RUN: a row, a grid, a ring and two points', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', tag: TAG, name: `DP_${ts}`, dryRun: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.actors`, equals: 30, label: 'every actor read' },
    { path: `${R}.instancesByRule.row`, equals: 8, label: 'the fence a row' },
    { path: `${R}.instancesByRule.grid`, equals: 12, label: 'the pillars a grid' },
    { path: `${R}.instancesByRule.ring`, equals: 8, label: 'the cones a ring' },
    { path: `${R}.instancesByRule.points`, equals: 2, label: 'the strays points' },
    { path: `${R}.parts`, includesObject: { rule: 'ring', instances: 8, turn: 'along the spline' }, label: 'the ring turned along its spline' },
    { path: `${R}.graphPath`, exists: false, label: 'nothing built' },
  ] },
  { scenario: 'DRY RUN: the fence alone, named actor by actor', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', actors: Array.from({ length: 8 }, (_, i) => `DPFence${i}_${ts}`), name: `DPF_${ts}`, dryRun: true }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.actors`, equals: 8, label: 'only the actors named' },
    { path: `${R}.instancesByRule.row`, equals: 8, label: 'one row' },
  ] },
  { scenario: 'DRY RUN: the tolerances given as the defaults read the same rules', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', tag: TAG, name: `DP_${ts}`, dryRun: true, positionToleranceCm: 0.5, angleToleranceDeg: 0.1, scaleTolerance: 0.001 }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.instancesByRule.grid`, equals: 12, label: 'the grid' },
    { path: `${R}.instancesByRule.ring`, equals: 8, label: 'the ring' },
  ] },
  { scenario: 'ERROR: an outliner folder holding none of them', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', folder: `MCP_NoFolder_${ts}` }, expected: 'error|NOT_ENOUGH_ACTORS' },
  { scenario: 'COMPILE: the rules regrow what was placed', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', tag: TAG, name: `DP_${ts}` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.proof.spawned`, equals: 30, label: 'every instance regrown' },
    { path: `${R}.proof.maxPositionErrorCm`, lte: 1, label: 'within twice the position tolerance' },
    { path: `${R}.proof.maxAngleErrorDeg`, lte: 0.21, label: 'within twice the angle tolerance' },
    { path: `${R}.replaced`, equals: 0, label: 'originals kept' },
  ] },
  { scenario: 'COMPILE: again in place', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', tag: TAG, name: `DP_${ts}` }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved again' },
    { path: `${R}.proof.spawned`, equals: 30, label: 'not doubled' },
  ] },
  { scenario: 'ERROR: too few actors', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', tag: `${TAG}_none` }, expected: 'error|NOT_ENOUGH_ACTORS' },
  { scenario: 'REPLACE: the originals go once proved', toolName: 'manage_pcg', arguments: { action: 'decompile_placement', tag: TAG, name: `DPR_${ts}`, replace: true }, consent: { capability: 'manage_pcg.decompile_placement', acknowledge: 'explicit' }, expected: 'success', timeoutMs: 120000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'proved' },
    { path: `${R}.replaced`, equals: 30, label: 'originals removed' },
  ] },
  { scenario: 'LIST: no originals left', toolName: 'control_actor', arguments: { action: 'list', tag: TAG, summary: true }, expected: 'success', assertions: [
    { path: `${R}.totalCount`, equals: 0, label: 'none' },
  ] },
  { scenario: 'Cleanup: the rules', toolName: 'control_actor', arguments: { action: 'delete', actorNames: [`DP_${ts}`, `DPR_${ts}`] }, expected: 'success' },
  { scenario: 'Cleanup: the two graphs the rules were written as, and the level', toolName: 'manage_asset', arguments: { action: 'delete', paths: [`/Game/PCG/DP_${ts}_Rules`, `/Game/PCG/DPR_${ts}_Rules`, `/Game/MCPTest/Levels/DecompileLevel_${ts}`], force: true }, expected: 'success', assertions: [
    { path: 'structuredContent.data.details.deletedCount', equals: 3, label: 'all three are gone' },
  ] },
];

runToolTests('decompile-placement', testCases, {});
