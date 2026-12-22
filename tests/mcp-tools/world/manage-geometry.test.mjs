#!/usr/bin/env node
/**
 * manage_geometry Tool Integration Tests
 * Covers all 74 actions with proper setup/teardown sequencing.
 */

import { runToolTests } from '../../test-runner.mjs';

const TEST_FOLDER = '/Game/MCPTest/WorldAssets';
const TEST_FOLDER_ALIAS = TEST_FOLDER.slice(1);
const ts = Date.now();
const EDIT_ACTOR = 'TestBox';
const TOOL_ACTOR = 'TestSphere';
const SPLINE_ACTOR = 'TestSpline';
const LOD_ACTOR = `LodActor_${ts}`;
const DISPLACE_TEXTURE = `T_GeometryDisplace_${ts}`;

const testCases = [
  // === SETUP ===
  { scenario: 'Setup: spawn test actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Engine/BasicShapes/Cube', actorName: `TestActor_${ts}`, location: { x: 0, y: 0, z: 100 } }, expected: 'success' },

  // === CREATE ===
  // NOTE: primitive create_* actions spawn LEVEL actors and do not take a `path`
  // (the param was declared historically but silently ignored by the handlers;
  // removed from the schema, so it must not be sent here either).
  { scenario: 'CREATE: create_box', toolName: 'manage_geometry', arguments: {"action": "create_box", "name": `Testbox_${ts}`, "width": 120, "height": 80, "depth": 60, "widthSegments": 2, "heightSegments": 2, "depthSegments": 2, "rotation": {"pitch": 0, "yaw": 15, "roll": 0}, "scale": {"x": 1, "y": 1, "z": 1}}, expected: 'success|already exists', assertions: [
    { path: 'structuredContent.result.undo.undoable', equals: true, label: 'the spawn is one undo step' },
  ] },
  // A second actor under a name one already answers to would leave later calls by it reaching either: refused, as
  // control_actor spawn refuses it.
  { scenario: 'ERROR: a second box under the box\'s name', toolName: 'manage_geometry', arguments: { action: 'create_box', name: `Testbox_${ts}`, width: 50 }, expected: 'error|ACTOR_NAME_TAKEN' },
  { scenario: 'ERROR: a procedural mesh under the box\'s name, by actorName', toolName: 'manage_geometry', arguments: { action: 'create_procedural_mesh', actorName: `testbox_${ts}` }, expected: 'error|ACTOR_NAME_TAKEN' },
  { scenario: 'CREATE: create_sphere', toolName: 'manage_geometry', arguments: {"action": "create_sphere", "name": `Testsphere_${ts}`, "radius": 45, "radialSegments": 12}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_cylinder', toolName: 'manage_geometry', arguments: {"action": "create_cylinder", "name": `Testcylinder_${ts}`, "radius": 40, "height": 120, "numSides": 12}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_cone', toolName: 'manage_geometry', arguments: {"action": "create_cone", "name": `Testcone_${ts}`, "radius": 45, "baseRadius": 50, "topRadius": 20, "height": 110, "numSides": 12}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_capsule', toolName: 'manage_geometry', arguments: {"action": "create_capsule", "name": `Testcapsule_${ts}`, "radius": 35, "length": 120, "radialSegments": 12, "numRings": 4}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_torus', toolName: 'manage_geometry', arguments: {"action": "create_torus", "name": `Testtorus_${ts}`, "radius": 70, "innerRadius": 20, "angle": 270, "numSides": 18, "radialSegments": 8}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_plane', toolName: 'manage_geometry', arguments: {"action": "create_plane", "name": "Testplane"}, expected: 'success|already exists' },
  // A sign: stood up facing -X, one texture covering its face whatever its shape.
  { scenario: 'CREATE: create_plane facing a direction with the texture fitted', toolName: 'manage_geometry', arguments: { action: 'create_plane', name: `Testsign_${ts}`, width: 200, depth: 100, facing: { x: -1, y: 0, z: 0 }, fitTexture: true }, expected: 'success', assertions: [
    { path: 'structuredContent.result.fitTexture', equals: true, label: 'UVs fitted 0-1 across the face' },
    { path: 'structuredContent.result.facing.0', approximately: -1, tolerance: 0.01, label: 'its front faces -X' },
    { path: 'structuredContent.result.facing.2', approximately: 0, tolerance: 0.01, label: 'stood upright' },
    { path: 'structuredContent.result.rotation', exists: true, label: 'the rotation it used' },
  ] },
  { scenario: 'ERROR: create_plane facing no direction', toolName: 'manage_geometry', arguments: { action: 'create_plane', name: `Testsign_zero_${ts}`, facing: { x: 0, y: 0, z: 0 } }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'CREATE: create_disc', toolName: 'manage_geometry', arguments: {"action": "create_disc", "name": `Testdisc_${ts}`, "radius": 55, "innerRadius": 10, "numSides": 24}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_stairs', toolName: 'manage_geometry', arguments: {"action": "create_stairs", "name": `Teststairs_${ts}`, "numSteps": 5, "stepWidth": 90, "stepHeight": 18, "stepDepth": 28, "floating": false}, expected: 'success|already exists' },
  { scenario: 'ERROR: create_stairs refuses a step count past the mesh budget', toolName: 'manage_geometry', arguments: {"action": "create_stairs", "name": `Teststairs_big_${ts}`, "numSteps": 600, "floating": false}, expected: 'error' },
  { scenario: 'CREATE: create_spiral_stairs', toolName: 'manage_geometry', arguments: {"action": "create_spiral_stairs", "name": `Testspiral_stairs_${ts}`, "numSteps": 6, "stepWidth": 80, "stepHeight": 16, "innerRadius": 120, "numTurns": 0.5}, expected: 'success|already exists' },
  { scenario: 'Reset: cleanup geometry actors', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'GeoTest' }, expected: 'success|not found' },
  { scenario: 'CREATE: create_ring', toolName: 'manage_geometry', arguments: {"action": "create_ring", "name": `Testring_${ts}`, "radius": 55, "innerRadius": 25, "outerRadius": 55, "numSides": 24}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_arch', toolName: 'manage_geometry', arguments: {"action": "create_arch", "name": `Testarch_${ts}`, "radius": 90, "innerRadius": 20, "radialSegments": 12, "numRings": 6}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_pipe', toolName: 'manage_geometry', arguments: {"action": "create_pipe", "name": `Testpipe_${ts}`, "radius": 55, "innerRadius": 35, "height": 110, "numSides": 18, "heightSegments": 2}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_ramp', toolName: 'manage_geometry', arguments: {"action": "create_ramp", "name": "Testramp", "width": 100, "length": 200, "height": 50}, expected: 'success|already exists' },
  { scenario: 'CREATE: create_sdf blends every shape kind into one mesh with per-shape slots', toolName: 'manage_geometry', arguments: {
    action: 'create_sdf', name: `TestSdf_${ts}`, resolution: 64, location: { x: 0, y: 900, z: 100 }, rotation: { pitch: 0, yaw: 0, roll: 0 }, scale: { x: 1, y: 1, z: 1 },
    shapes: [
      { type: 'ellipsoid', radii: { x: 30, y: 25, z: 28 } },
      { type: 'box', operation: 'subtract', center: { x: 26, y: 0, z: 2 }, extent: { x: 8, y: 16, z: 9 }, rounding: 3, blend: 2, materialId: 1 },
      { type: 'capsule', operation: 'union', center: { x: 0, y: 0, z: -30 }, radius: 10, length: 12, blend: 4, materialId: 2 },
      { type: 'cylinder', center: { x: 0, y: 0, z: 30 }, radius: 6, length: 10, rounding: 2, blend: 3 },
      { type: 'torus', center: { x: 0, y: 0, z: -20 }, rotation: { pitch: 0, yaw: 0, roll: 0 }, radius: 18, thickness: 3, blend: 2 },
      { type: 'cone', center: { x: 0, y: 30, z: 0 }, rotation: { pitch: 0, yaw: 0, roll: 90 }, radius: 6, topRadius: 2, length: 14, blend: 3 },
      { type: 'sphere', operation: 'intersect', radius: 60, blend: 1 },
    ] }, expected: 'success' },
  { scenario: 'CONFIG: set_material fills a slot the SDF material ids use', toolName: 'control_actor', arguments: { action: 'set_material', actorName: `TestSdf_${ts}`, materialPath: '/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial', materialSlot: 2 }, expected: 'success', assertions: [{ path: 'structuredContent.result.components.0.materialSlots', equals: 3, label: 'material ids 0-2 are three slots' }] },
  { scenario: 'CONFIG: set_material materials fills every SDF slot in one call', toolName: 'control_actor', arguments: { action: 'set_material', actorName: `TestSdf_${ts}`, materials: ['/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial', '', '/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial'] }, expected: 'success', assertions: [{ path: 'structuredContent.result.slots', length: 2, label: 'slots 0 and 2 take a material, the empty entry leaves slot 1' }] },
  { scenario: 'CREATE: create_sdf mirrors and repeats shapes in rows and rings', toolName: 'manage_geometry', arguments: {
    action: 'create_sdf', name: `TestSdfCopies_${ts}`, resolution: 64, location: { x: 0, y: 1100, z: 100 },
    shapes: [
      { type: 'box', extent: { x: 20, y: 30, z: 15 }, rounding: 4 },
      { type: 'sphere', center: { x: 20, y: 12, z: 5 }, radius: 3, blend: 1, materialId: 1, mirror: ['y'] },
      { type: 'capsule', center: { x: 20.5, y: -18, z: -10 }, radius: 0.4, length: 1, materialId: 2, repeat: { count: 10, offset: { x: 0, y: 4, z: 0 } } },
      { type: 'sphere', center: { x: 0, y: 26, z: 15 }, radius: 1.2, blend: 0.4, repeat: { count: 8, axis: 'z', angle: 360, pivot: { x: 0, y: 0, z: 15 } }, mirror: ['x'] },
    ] }, expected: 'success', assertions: [{ path: 'structuredContent.result.parts.2.copies', equals: 10, label: 'a repeated shape reports its copies under its own entry' }] },
  { scenario: 'CREATE: create_sdf places shapes on a tilted shape with relativeTo', toolName: 'manage_geometry', arguments: {
    action: 'create_sdf', name: `TestSdfRelative_${ts}`, resolution: 64, location: { x: 0, y: 1300, z: 100 },
    shapes: [
      { type: 'box', center: { x: 0, y: 0, z: 30 }, extent: { x: 15, y: 12, z: 30 }, rounding: 3, rotation: { pitch: -15, yaw: 0, roll: 0 } },
      { type: 'sphere', relativeTo: 0, center: { x: 6, y: 12, z: 20 }, radius: 4, materialId: 1, mirror: ['y'] },
    ] }, expected: 'success', assertions: [{ path: 'structuredContent.result.parts.1.copies', equals: 2, label: 'the mirrored pair is placed on the tilted box' }] },
  { scenario: 'ERROR: create_sdf refuses relativeTo a later shape', toolName: 'manage_geometry', arguments: { action: 'create_sdf', name: `TestSdfBadRelative_${ts}`, shapes: [{ type: 'sphere', radius: 10 }, { type: 'sphere', relativeTo: 1, radius: 2 }] }, expected: 'error' },
  { scenario: 'ERROR: create_sdf refuses a subtract as the base shape', toolName: 'manage_geometry', arguments: { action: 'create_sdf', name: `TestSdfBad_${ts}`, shapes: [{ type: 'sphere', operation: 'subtract', radius: 10 }] }, expected: 'error' },
  // === ACTION ===
  { scenario: 'ACTION: boolean_union', toolName: 'manage_geometry', arguments: {"action": "boolean_union", "targetActor": EDIT_ACTOR, "toolActor": TOOL_ACTOR, "keepTool": true}, expected: 'success' },
  { scenario: 'ACTION: boolean_subtract', toolName: 'manage_geometry', arguments: {"action": "boolean_subtract", "targetActor": EDIT_ACTOR, "toolActor": TOOL_ACTOR, "keepTool": true}, expected: 'success' },
  { scenario: 'Setup: reset boolean target', toolName: 'control_actor', arguments: { action: 'delete', actorName: EDIT_ACTOR }, expected: 'success' },
  { scenario: 'Setup: reset boolean tool', toolName: 'control_actor', arguments: { action: 'delete', actorName: TOOL_ACTOR }, expected: 'success' },
  { scenario: 'Setup: recreate boolean target', toolName: 'manage_geometry', arguments: { action: 'create_box', name: EDIT_ACTOR, width: 100, height: 100, depth: 100 }, expected: 'success' },
  { scenario: 'Setup: recreate boolean tool', toolName: 'manage_geometry', arguments: { action: 'create_sphere', name: TOOL_ACTOR, radius: 50 }, expected: 'success' },
  { scenario: 'ACTION: boolean_intersection', toolName: 'manage_geometry', arguments: {"action": "boolean_intersection", "targetActor": EDIT_ACTOR, "toolActor": TOOL_ACTOR, "keepTool": true}, expected: 'success' },
  { scenario: 'Setup: reset trim target', toolName: 'control_actor', arguments: { action: 'delete', actorName: EDIT_ACTOR }, expected: 'success' },
  { scenario: 'Setup: reset trim tool', toolName: 'control_actor', arguments: { action: 'delete', actorName: TOOL_ACTOR }, expected: 'success' },
  { scenario: 'Setup: recreate trim target', toolName: 'manage_geometry', arguments: { action: 'create_box', name: EDIT_ACTOR, width: 100, height: 100, depth: 100 }, expected: 'success' },
  { scenario: 'Setup: recreate trim tool', toolName: 'manage_geometry', arguments: { action: 'create_sphere', name: TOOL_ACTOR, radius: 50 }, expected: 'success' },
  { scenario: 'ACTION: boolean_trim', toolName: 'manage_geometry', arguments: {"action": "boolean_trim", "actorName": EDIT_ACTOR, "trimActorName": TOOL_ACTOR, "keepInside": false}, expected: 'success' },
  { scenario: 'ACTION: self_union', toolName: 'manage_geometry', arguments: {"action": "self_union", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: extrude', toolName: 'manage_geometry', arguments: {"action": "extrude", "actorName": EDIT_ACTOR, "amount": 8}, expected: 'success' },
  { scenario: 'ACTION: extrude selected triangles', toolName: 'manage_geometry', arguments: {"action": "extrude", "actorName": EDIT_ACTOR, "amount": 4, "triangleIndices": [0, 1]}, expected: 'success' },
  { scenario: 'ACTION: inset selected triangles', toolName: 'manage_geometry', arguments: {"action": "inset", "actorName": EDIT_ACTOR, "distance": 2, "triangleIndices": [0, 1]}, expected: 'success' },
  { scenario: 'ACTION: outset selected triangles', toolName: 'manage_geometry', arguments: {"action": "outset", "actorName": EDIT_ACTOR, "triangleIndices": [0, 1]}, expected: 'success' },
  { scenario: 'ACTION: bevel selected triangles', toolName: 'manage_geometry', arguments: {"action": "bevel", "actorName": EDIT_ACTOR, "triangleIndices": [0, 1]}, expected: 'success' },
  { scenario: 'ACTION: offset_faces selected triangles', toolName: 'manage_geometry', arguments: {"action": "offset_faces", "actorName": EDIT_ACTOR, "triangleIndices": [0, 1]}, expected: 'success' },
  { scenario: 'ACTION: chamfer selected triangles', toolName: 'manage_geometry', arguments: {"action": "chamfer", "actorName": EDIT_ACTOR, "triangleIndices": [0, 1]}, expected: 'success' },
  { scenario: 'Reset: cleanup geometry actors', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'GeoTest' }, expected: 'success|not found' },
  { scenario: 'ERROR: inset of a whole closed mesh is refused', toolName: 'manage_geometry', arguments: {"action": "inset", "actorName": EDIT_ACTOR, "distance": 4}, expected: 'error|NO_REGION_BOUNDARY' },
  { scenario: 'ERROR: outset of a whole closed mesh is refused', toolName: 'manage_geometry', arguments: {"action": "outset", "actorName": EDIT_ACTOR, "distance": 3}, expected: 'error|NO_REGION_BOUNDARY' },
  { scenario: 'ACTION: bevel', toolName: 'manage_geometry', arguments: {"action": "bevel", "actorName": EDIT_ACTOR, "distance": 3, "segments": 2}, expected: 'success' },
  { scenario: 'ACTION: offset_faces', toolName: 'manage_geometry', arguments: {"action": "offset_faces", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: shell', toolName: 'manage_geometry', arguments: {"action": "shell", "actorName": EDIT_ACTOR, "thickness": 5}, expected: 'success' },
  { scenario: 'ACTION: revolve with no profile uses the built-in vase', toolName: 'manage_geometry', arguments: { action: 'revolve', name: `Testvase_${ts}` }, expected: 'success', assertions: [{ path: 'structuredContent.result.usedDefaultProfile', equals: true, label: 'default profile reported' }] },
  { scenario: 'ACTION: revolve an open tower profile', toolName: 'manage_geometry', arguments: { action: 'revolve', name: `Testtower_${ts}`, profile: [{ radius: 60, height: 0 }, { radius: 38, height: 140 }, { radius: 44, height: 180 }, { radius: 40, height: 180 }, { radius: 34, height: 140 }, { radius: 56, height: 0 }], angle: 360, steps: 48, cap: false, location: { x: 400, y: 0, z: 0 }, rotation: { pitch: 0, yaw: 0, roll: 0 }, scale: { x: 1, y: 1, z: 1 } }, expected: 'success', assertions: [{ path: 'structuredContent.result.profilePoints', equals: 6, label: 'every profile point used' }, { path: 'structuredContent.result.capped', equals: false, label: 'ends left open' }, { path: 'structuredContent.result.usedDefaultProfile', equals: false, label: 'the given profile' }] },
  { scenario: 'ACTION: revolve refuses a one-point profile', toolName: 'manage_geometry', arguments: { action: 'revolve', profile: [{ radius: 10, height: 0 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ACTION: chamfer', toolName: 'manage_geometry', arguments: {"action": "chamfer", "actorName": EDIT_ACTOR, "distance": 2, "segments": 0}, expected: 'success' },
  { scenario: 'ACTION: extrude_along_spline', toolName: 'manage_geometry', arguments: {"action": "extrude_along_spline", "actorName": EDIT_ACTOR, "splineActorName": SPLINE_ACTOR, "segments": 8, "cap": true}, expected: 'success' },
  { scenario: 'ACTION: bridge', toolName: 'manage_geometry', arguments: {"action": "bridge", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: loft', toolName: 'manage_geometry', arguments: {"action": "loft", "actorName": EDIT_ACTOR, "splineActorName": SPLINE_ACTOR, "segments": 8, "cap": true}, expected: 'success' },
  { scenario: 'Reset: cleanup geometry actors', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'GeoTest' }, expected: 'success|not found' },
  { scenario: 'ACTION: sweep', toolName: 'manage_geometry', arguments: {"action": "sweep", "actorName": EDIT_ACTOR, "splineActorName": SPLINE_ACTOR, "steps": 8, "cap": false}, expected: 'success' },
  { scenario: 'ACTION: duplicate_along_spline', toolName: 'manage_geometry', arguments: {"action": "duplicate_along_spline", "actorName": EDIT_ACTOR, "splineActorName": SPLINE_ACTOR, "count": 3}, expected: 'success' },
  { scenario: 'ACTION: loop_cut', toolName: 'manage_geometry', arguments: {"action": "loop_cut", "actorName": EDIT_ACTOR, "axis": "Z", "numCuts": 2}, expected: 'success' },
  { scenario: 'ACTION: edge_split', toolName: 'manage_geometry', arguments: {"action": "edge_split", "actorName": EDIT_ACTOR, "edges": [0, 1]}, expected: 'success' },
  { scenario: 'ACTION: poke pushes a spike out of two faces', toolName: 'manage_geometry', arguments: { action: 'poke', actorName: EDIT_ACTOR, triangleIndices: [0, 1], distance: 10 }, expected: 'success', assertions: [{ path: 'structuredContent.result.trianglesPoked', equals: 2, label: 'both selected triangles poked' }, { path: 'structuredContent.result.verticesAdded', equals: 2, label: 'one centre vertex each' }] },
  { scenario: 'ACTION: poke every face', toolName: 'manage_geometry', arguments: { action: 'poke', actorName: EDIT_ACTOR }, expected: 'success', assertions: [{ path: 'structuredContent.result.trianglesPoked', gte: 1, label: 'faces poked' }] },
  { scenario: 'ACTION: poke with triangle ids the mesh lacks is refused', toolName: 'manage_geometry', arguments: { action: 'poke', actorName: EDIT_ACTOR, triangleIndices: [99999999] }, expected: 'error|INVALID_SELECTION' },
  { scenario: 'ACTION: quadrangulate groups triangle pairs', toolName: 'manage_geometry', arguments: { action: 'quadrangulate', actorName: 'Testplane', respectUVSeams: true, respectHardNormals: false }, expected: 'success', assertions: [{ path: 'structuredContent.result.quadsFormed', gte: 1, label: 'at least one quad PolyGroup' }] },
  { scenario: 'ACTION: quadrangulate a missing actor is refused', toolName: 'manage_geometry', arguments: { action: 'quadrangulate', actorName: `NoSuchMesh_${ts}` }, expected: 'error|ACTOR_NOT_FOUND' },
  { scenario: 'ACTION: bend', toolName: 'manage_geometry', arguments: {"action": "bend", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ERROR: bend refuses an axis that is not X, Y or Z', toolName: 'manage_geometry', arguments: { action: 'bend', actorName: EDIT_ACTOR, axis: 'Q' }, expected: 'error|axis must be' },
  { scenario: 'ERROR: smooth refuses a strength of 0', toolName: 'manage_geometry', arguments: { action: 'smooth', actorName: EDIT_ACTOR, strength: 0 }, expected: 'error|iterations must be at least 1' },
  { scenario: 'ACTION: twist', toolName: 'manage_geometry', arguments: {"action": "twist", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: taper', toolName: 'manage_geometry', arguments: {"action": "taper", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: noise_deform', toolName: 'manage_geometry', arguments: {"action": "noise_deform", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: noise_deform frequency', toolName: 'manage_geometry', arguments: {"action": "noise_deform", "actorName": EDIT_ACTOR, "strength": 4, "frequency": 0.02}, expected: 'success' },
  { scenario: 'ACTION: smooth', toolName: 'manage_geometry', arguments: {"action": "smooth", "actorName": EDIT_ACTOR, "strength": 0.5}, expected: 'success' },
  { scenario: 'Reset: cleanup geometry actors', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'GeoTest' }, expected: 'success|not found' },
  { scenario: 'ACTION: relax', toolName: 'manage_geometry', arguments: {"action": "relax", "actorName": EDIT_ACTOR, "iterations": 2, "strength": 0.35}, expected: 'success' },
  { scenario: 'ACTION: stretch', toolName: 'manage_geometry', arguments: {"action": "stretch", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: spherify', toolName: 'manage_geometry', arguments: {"action": "spherify", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: cylindrify', toolName: 'manage_geometry', arguments: {"action": "cylindrify", "actorName": EDIT_ACTOR, "axis": "Z"}, expected: 'success' },
  { scenario: 'ACTION: lattice_deform', toolName: 'manage_geometry', arguments: {"action": "lattice_deform", "actorName": EDIT_ACTOR, "latticeResolution": 3, "position": {"x": 0, "y": 0, "z": 0}, "weight": 0.35, "axis": "Z"}, expected: 'success' },
  { scenario: 'Setup: create texture for displacement', toolName: 'manage_asset', arguments: { action: 'create_noise_texture', name: DISPLACE_TEXTURE, path: TEST_FOLDER, width: 32, height: 32, scale: 2, octaves: 2 }, expected: 'success|already exists' },
  { scenario: 'ACTION: displace_by_texture', toolName: 'manage_geometry', arguments: {"action": "displace_by_texture", "actorName": EDIT_ACTOR, "texturePath": `${TEST_FOLDER_ALIAS}/${DISPLACE_TEXTURE}`, "heightScale": 12, "midpoint": 0.5, "axis": "Z"}, expected: 'success' },
  { scenario: 'ACTION: mirror', toolName: 'manage_geometry', arguments: {"action": "mirror", "actorName": EDIT_ACTOR, "axis": "X"}, expected: 'success' },
  { scenario: 'ACTION: array_linear', toolName: 'manage_geometry', arguments: {"action": "array_linear", "actorName": EDIT_ACTOR, "count": 3, "offset": {"x": 125, "y": 0, "z": 0}}, expected: 'success' },
  { scenario: 'ACTION: array_radial', toolName: 'manage_geometry', arguments: {"action": "array_radial", "actorName": EDIT_ACTOR, "count": 4, "center": {"x": 0, "y": 0, "z": 0}, "angle": 180}, expected: 'success' },
  { scenario: 'ACTION: simplify_mesh', toolName: 'manage_geometry', arguments: {"action": "simplify_mesh", "actorName": EDIT_ACTOR, "reductionPercent": 25}, expected: 'success' },
  { scenario: 'Reset: cleanup geometry actors', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'GeoTest' }, expected: 'success|not found' },
  { scenario: 'ACTION: subdivide', toolName: 'manage_geometry', arguments: {"action": "subdivide", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: remesh_uniform', toolName: 'manage_geometry', arguments: {"action": "remesh_uniform", "actorName": EDIT_ACTOR, "targetTriangleCount": 256}, expected: 'success' },
  { scenario: 'ACTION: merge_vertices', toolName: 'manage_geometry', arguments: {"action": "merge_vertices", "actorName": EDIT_ACTOR, "weldDistance": 0.01}, expected: 'success' },
  { scenario: 'ACTION: remesh_voxel', toolName: 'manage_geometry', arguments: {"action": "remesh_voxel", "actorName": EDIT_ACTOR, "targetEdgeLength": 12}, expected: 'success' },
  { scenario: 'ACTION: remesh_voxel to a triangle budget', toolName: 'manage_geometry', arguments: {"action": "remesh_voxel", "actorName": EDIT_ACTOR, "targetTriangleCount": 500}, expected: 'success' },
  { scenario: 'ACTION: weld_vertices', toolName: 'manage_geometry', arguments: {"action": "weld_vertices", "actorName": EDIT_ACTOR, "weldDistance": 0.001}, expected: 'success' },
  { scenario: 'ACTION: fill_holes', toolName: 'manage_geometry', arguments: {"action": "fill_holes", "actorName": EDIT_ACTOR}, expected: 'success' },
  // === DELETE ===
  { scenario: 'DELETE: remove_degenerates', toolName: 'manage_geometry', arguments: {"action": "remove_degenerates", "actorName": EDIT_ACTOR}, expected: 'success' },
  // === ACTION ===
  { scenario: 'ACTION: auto_uv', toolName: 'manage_geometry', arguments: {"action": "auto_uv", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: project_uv', toolName: 'manage_geometry', arguments: {"action": "project_uv", "actorName": EDIT_ACTOR, "uvChannel": 0}, expected: 'success' },
  { scenario: 'ACTION: project_uv tiles a texture every metre', toolName: 'manage_geometry', arguments: {"action": "project_uv", "actorName": EDIT_ACTOR, "uvChannel": 0, "tileSize": 100}, expected: 'success', assertions: [{ path: 'structuredContent.result.projectionSize.0', equals: 100, label: 'one repeat per 100 cm' }] },
  { scenario: 'ERROR: project_uv refuses a tileSize of 0', toolName: 'manage_geometry', arguments: {"action": "project_uv", "actorName": EDIT_ACTOR, "tileSize": 0}, expected: 'error' },
  { scenario: 'ERROR: project_uv refuses a UV channel past 7', toolName: 'manage_geometry', arguments: {"action": "project_uv", "actorName": EDIT_ACTOR, "uvChannel": 8}, expected: 'error' },
  { scenario: 'ACTION: transform_uvs', toolName: 'manage_geometry', arguments: {"action": "transform_uvs", "actorName": EDIT_ACTOR, "uvChannel": 0, "uvOffset": {"u": 0.1, "v": 0.2}, "uvScale": {"u": 1.1, "v": 0.9}, "rotation": 15}, expected: 'success' },
  { scenario: 'Reset: cleanup geometry actors', toolName: 'control_actor', arguments: { action: 'delete_by_tag', tag: 'GeoTest' }, expected: 'success|not found' },
  { scenario: 'ACTION: unwrap_uv', toolName: 'manage_geometry', arguments: {"action": "unwrap_uv", "actorName": EDIT_ACTOR, "uvChannel": 0}, expected: 'success' },
  { scenario: 'ACTION: pack_uv_islands', toolName: 'manage_geometry', arguments: {"action": "pack_uv_islands", "actorName": EDIT_ACTOR, "uvChannel": 0}, expected: 'success' },
  { scenario: 'ACTION: recalculate_normals', toolName: 'manage_geometry', arguments: {"action": "recalculate_normals", "actorName": EDIT_ACTOR, "computeWeightedNormals": true, "hardEdgeAngle": 45}, expected: 'success' },
  { scenario: 'ACTION: flip_normals', toolName: 'manage_geometry', arguments: {"action": "flip_normals", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: recompute_tangents', toolName: 'manage_geometry', arguments: {"action": "recompute_tangents", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'ACTION: generate_collision', toolName: 'manage_geometry', arguments: {"action": "generate_collision", "actorName": EDIT_ACTOR, "collisionType": "convex"}, expected: 'success|already exists' },
  { scenario: 'ACTION: generate_collision convex decomposition', toolName: 'manage_geometry', arguments: {"action": "generate_collision", "actorName": EDIT_ACTOR, "collisionType": "convex_decomposition", "maxHullCount": 6}, expected: 'success' },
  { scenario: 'ACTION: generate_complex_collision', toolName: 'manage_geometry', arguments: {"action": "generate_complex_collision", "actorName": EDIT_ACTOR, "hullCount": 8, "maxHullCount": 8}, expected: 'success|already exists' },
  { scenario: 'ACTION: simplify_collision', toolName: 'manage_geometry', arguments: {"action": "simplify_collision", "actorName": EDIT_ACTOR, "targetHullCount": 4, "simplificationFactor": 0.5}, expected: 'success' },
  // === ACTION ===
  { scenario: 'ACTION: convert_to_nanite', toolName: 'manage_geometry', arguments: {"action": "convert_to_nanite", "actorName": EDIT_ACTOR, "outputPath": `Game/GeneratedMeshes/TestBox_Nanite_${ts}`}, expected: 'success' },
  { scenario: 'ACTION: convert_to_static_mesh', toolName: 'manage_geometry', arguments: {"action": "convert_to_static_mesh", "actorName": EDIT_ACTOR, "outputPath": `Game/GeneratedMeshes/TestBox_Static_${ts}`}, expected: 'success' },
  // LOD actions work on a placed static mesh actor: place the mesh just baked.
  { scenario: 'Setup: place baked static mesh', toolName: 'control_actor', arguments: { action: 'spawn', classPath: `/Game/GeneratedMeshes/TestBox_Static_${ts}`, actorName: LOD_ACTOR, location: { x: 400, y: 0, z: 100 } }, expected: 'success' },
  { scenario: 'ACTION: generate_lods', toolName: 'manage_geometry', arguments: {"action": "generate_lods", "actorName": LOD_ACTOR, "lodCount": 3, "outputPath": `${TEST_FOLDER}/`}, expected: 'success' },
  { scenario: 'CONFIG: set_lod_settings', toolName: 'manage_geometry', arguments: {"action": "set_lod_settings", "actorName": LOD_ACTOR, "lodIndex": 1, "reductionPercent": 50, "recomputeNormals": false, "recomputeTangents": false}, expected: 'success' },
  { scenario: 'CONFIG: set_lod_settings triangle percent', toolName: 'manage_geometry', arguments: {"action": "set_lod_settings", "actorName": LOD_ACTOR, "lodIndex": 1, "trianglePercent": 75}, expected: 'success' },
  { scenario: 'CONFIG: set_lod_settings keeps the reduction it was not sent', toolName: 'manage_geometry', arguments: {"action": "set_lod_settings", "actorName": LOD_ACTOR, "lodIndex": 1, "recomputeNormals": true}, expected: 'success', assertions: [{ path: 'structuredContent.result.trianglePercent', equals: 75, label: 'the percent set before' }] },
  { scenario: 'CONFIG: set_lod_screen_sizes', toolName: 'manage_geometry', arguments: {"action": "set_lod_screen_sizes", "actorName": LOD_ACTOR, "screenSizes": [1.0, 0.5, 0.25]}, expected: 'success' },
  { scenario: 'Cleanup: delete LOD actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: LOD_ACTOR }, expected: 'success|not found' },
  // === INFO ===
  { scenario: 'INFO: get_mesh_info', toolName: 'manage_geometry', arguments: {"action": "get_mesh_info", "actorName": EDIT_ACTOR}, expected: 'success' },
  { scenario: 'INFO: get_mesh_info via params passthrough', toolName: 'manage_geometry', arguments: { action: 'get_mesh_info', params: { actorName: EDIT_ACTOR } }, expected: 'success' },

  // === CLEANUP ===
  { scenario: 'Cleanup: delete test actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: `TestActor_${ts}` }, expected: 'success|not found' },
  { scenario: 'Cleanup: delete the sign', toolName: 'control_actor', arguments: { action: 'delete', actorName: `Testsign_${ts}` }, expected: 'success|not found' },
];

runToolTests('manage-geometry', testCases, { folder: TEST_FOLDER });
