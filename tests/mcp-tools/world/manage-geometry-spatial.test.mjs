#!/usr/bin/env node
/**
 * manage_geometry spatial core: check_manifold, repair_manifold, mesh_boolean and winding_number, every optional
 * parameter at least once, the booleans' kernel, and audit_placement's buried-prop reading.
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const FOLDER = `/Game/MCPTest/Spatial_${ts}`;
const WALL = `${FOLDER}/SM_WallOpenings`;
const SOLID = `${FOLDER}/SM_PlaneSolid`;
const BOX = `SpatialBox_${ts}`;
const ROCK = `SpatialRock_${ts}`;
const PEBBLE = `SpatialPebble_${ts}`;
const PLACED = `SpatialWall_${ts}`;
const ROCK_MESH = `${FOLDER}/SM_RockComplex`;
const CUBE = '/Engine/BasicShapes/Cube';
const CYLINDER = '/Engine/BasicShapes/Cylinder';
const PLANE = '/Engine/BasicShapes/Plane';

const testCases = [
  // === mesh_boolean: a wall with a door and a round window, through Manifold ===
  { scenario: 'CREATE: mesh_boolean cuts a door and a window out of a wall', toolName: 'manage_geometry', arguments: {
    action: 'mesh_boolean', outputPath: WALL, collision: 'complex', placeActor: true, actorLabel: PLACED,
    operands: [
      { meshPath: CUBE, location: { x: 0, y: 0, z: 150 }, scale: { x: 4, y: 0.2, z: 3 } },
      { meshPath: CUBE, op: 'subtract', location: { x: -100, y: 0, z: 100 }, scale: { x: 1, y: 0.5, z: 2.02 } },
      { meshPath: CYLINDER, op: 'difference', location: { x: 100, y: 0, z: 170 }, rotation: { pitch: 0, yaw: 0, roll: 90 }, scale: { x: 0.8, y: 0.8, z: 0.5 } },
    ] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.kernel', equals: 'manifold', label: 'Manifold ran the boolean' },
    { path: 'structuredContent.result.manifold', equals: true, label: 'a closed manifold' },
    { path: 'structuredContent.result.shells', equals: 1, label: 'one solid' },
    { path: 'structuredContent.result.genus', equals: 1, label: 'the window is a through hole; the door is a notch' },
    { path: 'structuredContent.result.actorName', exists: true, label: 'placed in the level' }] },
  { scenario: 'CREATE: boolean_mesh booleanOp chain runs the same chain (mesh_boolean is its old name)', toolName: 'manage_geometry', arguments: {
    action: 'boolean_mesh', booleanOp: 'chain', outputPath: `${FOLDER}/SM_ChainWall`, collision: 'none',
    operands: [
      { meshPath: CUBE, location: { x: 0, y: 0, z: 150 }, scale: { x: 4, y: 0.2, z: 3 } },
      { meshPath: CUBE, op: 'subtract', location: { x: -100, y: 0, z: 100 }, scale: { x: 1, y: 0.5, z: 2.02 } },
    ] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.kernel', equals: 'manifold', label: 'Manifold ran the boolean' },
    { path: 'structuredContent.result.manifold', equals: true, label: 'a closed manifold' }] },
  { scenario: 'ERROR: mesh_boolean needs two operands', toolName: 'manage_geometry', arguments: { action: 'mesh_boolean', operands: [{ meshPath: CUBE }] }, expected: 'error' },
  { scenario: 'ERROR: mesh_boolean refuses an unknown op', toolName: 'manage_geometry', arguments: { action: 'mesh_boolean', operands: [{ meshPath: CUBE }, { meshPath: CUBE, op: 'xor' }] }, expected: 'error' },

  // === check_manifold ===
  { scenario: 'READ: check_manifold on the engine cube', toolName: 'manage_geometry', arguments: { action: 'check_manifold', meshPath: CUBE, weldTolerance: 0.001, selfIntersections: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.manifold', equals: true, label: 'closed and outward' },
    { path: 'structuredContent.result.insideOut', equals: false, label: 'not inside out' },
    { path: 'structuredContent.result.weldTolerance', equals: 0.001, label: 'the weld asked for' }] },
  { scenario: 'READ: check_manifold on the placed wall actor', toolName: 'manage_geometry', arguments: { action: 'check_manifold', targetActor: PLACED }, expected: 'success', assertions: [
    { path: 'structuredContent.result.manifold', equals: true, label: 'the boolean result is manifold' }] },
  { scenario: 'READ: check_manifold on the engine plane', toolName: 'manage_geometry', arguments: { action: 'check_manifold', meshPath: PLANE }, expected: 'success', assertions: [
    { path: 'structuredContent.result.manifold', equals: false, label: 'a sheet is open' },
    { path: 'structuredContent.result.boundaryEdges', gte: 4, label: 'its rim is open' }] },

  // === repair_manifold ===
  { scenario: 'UPDATE: repair_manifold solidifies the engine plane into a new asset', toolName: 'manage_geometry', arguments: {
    action: 'repair_manifold', meshPath: PLANE, mode: 'auto', resolution: 64, solidifyThickness: 4, weldTolerance: 0.01, unionShells: true, outputPath: SOLID, collision: 'box' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tier', equals: 'solidify', label: 'the sheet is thickened' },
    { path: 'structuredContent.result.after.manifold', equals: true, label: 'a closed manifold' },
    { path: 'structuredContent.result.after.selfIntersections', equals: 0, label: 'no triangle crosses another' },
    { path: 'structuredContent.result.assetPath', exists: true, label: 'written' }] },
  { scenario: 'UPDATE: repair_manifold thickens the plane by a scale-relative amount within the deviation bound', toolName: 'manage_geometry', arguments: {
    action: 'repair_manifold', meshPath: PLANE, mode: 'auto', deviationTolerance: 0.005, maxResolution: 128, outputPath: `${SOLID}_Thin` }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tier', equals: 'solidify', label: 'the sheet is thickened' },
    { path: 'structuredContent.result.withinTolerance', equals: true, label: 'within half a percent of the mesh size' },
    { path: 'structuredContent.result.relativeMaxDeviation', lte: 0.001, label: 'the surface moves by at most a tenth of a percent' },
    { path: 'structuredContent.result.after.manifold', equals: true, label: 'a closed manifold' }] },
  { scenario: 'UPDATE: repair_manifold remeshes the shader ball and keeps both UV channels and all three material slots', toolName: 'manage_geometry', arguments: {
    action: 'repair_manifold', meshPath: '/Engine/EditorMeshes/EditorShaderBall', outputPath: `${FOLDER}/SM_ShaderBall`, collision: 'none' }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tier', equals: 'remesh', label: 'rebuilt from its winding number' },
    { path: 'structuredContent.result.attributes.before.uvChannels', equals: 2, label: 'the source has two UV channels' },
    { path: 'structuredContent.result.attributes.after.uvChannels', equals: 2, label: 'the repaired asset has both' },
    { path: 'structuredContent.result.attributes.before.materialSlots', equals: 3, label: 'the source has three material slots' },
    { path: 'structuredContent.result.attributes.after.materialSlots', equals: 3, label: 'the repaired asset has all three' },
    { path: 'structuredContent.result.withinTolerance', equals: true, label: 'within half a percent of the mesh size' }] },
  { scenario: 'ERROR: repair_manifold exact cannot close a sheet', toolName: 'manage_geometry', arguments: { action: 'repair_manifold', meshPath: PLANE, mode: 'exact', outputPath: SOLID }, expected: 'error|NOT_REPAIRABLE_EXACTLY' },
  { scenario: 'ERROR: repair_manifold refuses engine content as the output', toolName: 'manage_geometry', arguments: { action: 'repair_manifold', meshPath: PLANE, outputPath: '/Engine/BasicShapes/' }, expected: 'error|ENGINE_CONTENT' },
  { scenario: 'Setup: a dynamic mesh box', toolName: 'manage_geometry', arguments: { action: 'create_box', name: BOX, width: 100, height: 100, depth: 100 }, expected: 'success' },
  { scenario: 'Setup: paint the box red', toolName: 'manage_geometry', arguments: { action: 'set_vertex_color', actorName: BOX, r: 1, g: 0, b: 0, a: 1, setAll: true }, expected: 'success' },
  { scenario: 'READ: repair_manifold on a sound actor changes nothing', toolName: 'manage_geometry', arguments: { action: 'repair_manifold', actorName: BOX }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tier', equals: 'already_manifold', label: 'nothing to repair' }] },
  { scenario: 'UPDATE: repair_manifold remesh rebuilds the actor from its winding number', toolName: 'manage_geometry', arguments: { action: 'repair_manifold', targetActor: BOX, mode: 'remesh', resolution: 16, unionShells: false }, expected: 'success', assertions: [
    { path: 'structuredContent.result.tier', equals: 'remesh', label: 'remeshed' },
    { path: 'structuredContent.result.after.manifold', equals: true, label: 'still a closed manifold' },
    { path: 'structuredContent.result.remeshEdgeLength', gte: 1, label: 'a cell size is reported' },
    { path: 'structuredContent.result.attributes.before.vertexColors', equals: true, label: 'the box is painted' },
    { path: 'structuredContent.result.attributes.after.vertexColors', equals: true, label: 'the remeshed box keeps its colour' }] },
  { scenario: 'ERROR: repair_manifold refuses an unknown mode', toolName: 'manage_geometry', arguments: { action: 'repair_manifold', actorName: BOX, mode: 'magic' }, expected: 'error' },

  // === winding_number ===
  { scenario: 'READ: winding_number classifies points against a placed cube asset', toolName: 'manage_geometry', arguments: {
    action: 'winding_number', meshPath: CUBE, location: { x: 1000, y: 0, z: 0 }, rotation: { pitch: 0, yaw: 45, roll: 0 }, scale: { x: 2, y: 2, z: 2 }, threshold: 0.5, exact: true,
    points: [{ x: 1000, y: 0, z: 100 }, { x: 1000, y: 0, z: 300 }, { x: 1130, y: 0, z: 100 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.results.0.inside', equals: true, label: 'the centre is inside' },
    { path: 'structuredContent.result.results.1.inside', equals: false, label: 'above the cube is outside' },
    { path: 'structuredContent.result.results.2.inside', equals: true, label: 'a corner reached only by the 45 degree turn is inside' },
    { path: 'structuredContent.result.insideCount', equals: 2, label: 'two inside' }] },
  { scenario: 'READ: winding_number reads the door opening as outside the wall', toolName: 'manage_geometry', arguments: {
    action: 'winding_number', actorName: PLACED, points: [{ x: -100, y: 0, z: 100 }, { x: 150, y: 0, z: 60 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.results.0.inside', equals: false, label: 'the doorway is empty' },
    { path: 'structuredContent.result.results.1.inside', equals: true, label: 'the wall is solid' }] },
  { scenario: 'READ: winding_number keeps the tree for the next batch on the same mesh', toolName: 'manage_geometry', arguments: {
    action: 'winding_number', actorName: PLACED, points: [{ x: 150, y: 0, z: 60 }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.treeReused', equals: true, label: 'the second call on the wall reuses its tree' },
    { path: 'structuredContent.result.results.0.inside', equals: true, label: 'and reads the same' }] },
  { scenario: 'ERROR: winding_number takes at most 1000 points a call', toolName: 'manage_geometry', arguments: { action: 'winding_number', meshPath: CUBE, points: Array.from({ length: 1001 }, (_, i) => ({ x: i, y: 0, z: 0 })) }, expected: 'error' },
  { scenario: 'ERROR: winding_number needs points', toolName: 'manage_geometry', arguments: { action: 'winding_number', meshPath: CUBE, points: [] }, expected: 'error' },

  // === audit_placement: a prop buried in a rock that collides by its own triangles ===
  { scenario: 'Setup: a rock asset with complex collision', toolName: 'manage_geometry', arguments: {
    action: 'mesh_boolean', outputPath: ROCK_MESH, collision: 'complex',
    operands: [{ meshPath: '/Engine/BasicShapes/Sphere', scale: { x: 4, y: 4, z: 3 } }, { meshPath: CUBE, op: 'subtract', location: { x: 0, y: 0, z: -150 }, scale: { x: 5, y: 5, z: 1 } }] }, expected: 'success' },
  { scenario: 'Setup: the rock placed', toolName: 'control_actor', arguments: { action: 'spawn', classPath: 'StaticMeshActor', meshPath: ROCK_MESH, actorName: ROCK, location: [0, 6000, 0] }, expected: 'success' },
  { scenario: 'Setup: a pebble inside the rock', toolName: 'control_actor', arguments: { action: 'spawn', classPath: 'StaticMeshActor', meshPath: '/Engine/BasicShapes/Sphere', actorName: PEBBLE, location: [0, 6000, 30], scale: [0.3, 0.3, 0.3] }, expected: 'success' },
  { scenario: 'READ: audit_placement finds the pebble buried though no collision touches it', toolName: 'control_actor', arguments: { action: 'audit_placement', nameFilter: PEBBLE, full: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.problems.0.overlappingActors', includesObject: { insideShare: 1 }, label: 'all of its surface is inside the rock' }] },

  // === CLEANUP ===
  { scenario: 'Cleanup: pebble', toolName: 'control_actor', arguments: { action: 'delete', actorName: PEBBLE }, expected: 'success|not found' },
  { scenario: 'Cleanup: rock', toolName: 'control_actor', arguments: { action: 'delete', actorName: ROCK }, expected: 'success|not found' },
  { scenario: 'Cleanup: box', toolName: 'control_actor', arguments: { action: 'delete', actorName: BOX }, expected: 'success|not found' },
  { scenario: 'UPDATE: mesh_boolean writes the same asset again in place (after the wall reads)', toolName: 'manage_geometry', arguments: {
    action: 'mesh_boolean', outputPath: WALL, collision: 'none',
    operands: [{ meshPath: CUBE, scale: { x: 4, y: 0.2, z: 3 } }, { meshPath: CUBE, op: 'intersect', location: { x: 50, y: 0, z: 0 } }] }, expected: 'success', assertions: [
    { path: 'structuredContent.result.replaced', equals: true, label: 'replaced in place' }] },
  { scenario: 'ERROR: a spatial read names one mesh, not an actor and an asset', toolName: 'manage_geometry', arguments: { action: 'check_manifold', targetActor: PLACED, meshPath: PLANE }, expected: 'error' },
  { scenario: 'Cleanup: wall actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: PLACED }, expected: 'success|not found' },
  { scenario: 'Cleanup: assets', toolName: 'manage_asset', arguments: { action: 'delete', path: FOLDER, force: true }, expected: 'success|not found' },
];

runToolTests('manage-geometry-spatial', testCases);
