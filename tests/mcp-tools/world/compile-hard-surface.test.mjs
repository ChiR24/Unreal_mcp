#!/usr/bin/env node
// manage_geometry compile_hard_surface and audit_hard_surface: hard-surface props built from programs of parts (a
// bevelled panel with a ring of bolt holes and a slot, a creased subdivision cage on a cylinder, an engine mesh cut by a
// sphere), each written as a static mesh and proved against its program's exact signed distance. The same audit fails a
// program the mesh does not match and a wall thinner than asked. On a coplanar fixture (two blocks sharing a face, a
// pocket flush with the top) the engine's own boolean is audited beside Manifold's. Bad programs are refused: one
// that would write over its own mesh part (the part left as it was), one over the budget (nothing written). A rerun
// with placeActor reuses only the actor a compile placed, where it stands, and leaves a user's actor of the label asked
// for where it was.
// (tests/mcp-tools/world/compile-hard-surface.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/HardSurface_${ts}`;
const PANEL = `${DIR}/SM_Panel`;
const CAGE = `${DIR}/SM_Cage`;
const CUT = `${DIR}/SM_CubeCut`;
const FLUSH_M = `${DIR}/SM_FlushManifold`;
const FLUSH_E = `${DIR}/SM_FlushEngine`;
const LABEL = `HS_Panel_${ts}`;
const USER = `HS_UserCube_${ts}`;
const R = 'structuredContent.result';

const panelParts = [
  { name: 'body', shape: 'box', size: { x: 120, y: 80, z: 30 }, bevel: 6 },
  { name: 'bolts', shape: 'cylinder', op: 'subtract', radius: 3, height: 60, location: { x: 0, y: 30, z: 0 }, radialCount: 6, radialAxis: { x: 0, y: 0, z: 1 }, radialCenter: { x: 0, y: 0, z: 0 }, material: 1 },
  { name: 'slot', shape: 'prism', op: 'subtract', profile: [[-40, -6], [-10, -6], [-10, 6], [-40, 6]], height: 12, location: { x: 0, y: 0, z: 15 } },
  { name: 'vents', shape: 'box', op: 'subtract', size: { x: 4, y: 20, z: 10 }, location: { x: 20, y: 0, z: 15 }, count: 4, step: { x: 10, y: 0, z: 0 } },
];

// A cube cage with its top rim creased hard and its vertical edges creased for one level.
const cube = [[-30, -30, -30], [30, -30, -30], [-30, 30, -30], [30, 30, -30], [-30, -30, 30], [30, -30, 30], [-30, 30, 30], [30, 30, 30]];
const faces = [[0, 2, 3, 1], [4, 5, 7, 6], [0, 1, 5, 4], [2, 6, 7, 3], [0, 4, 6, 2], [1, 3, 7, 5]];
const creases = [[4, 5, 10], [5, 7, 10], [7, 6, 10], [6, 4, 10], [0, 4, 1.5], [1, 5, 1.5], [2, 6, 1.5], [3, 7, 1.5]];
const cageParts = [
  { name: 'cap', shape: 'cage', cageVertices: cube, cageFaces: faces, creases, corners: [7], levels: 3, location: { x: 0, y: 0, z: 40 }, rotation: { pitch: 0, yaw: 15, roll: 0 } },
  { name: 'post', shape: 'cylinder', radius: 12, height: 60 },
];

// Two cylinders a thousandth of a degree apart, and a gear (teeth around a hub, a bore and three keyways): the compiler's
// own chain (Manifold, then the repair the audit's rules call for) beside the engine's plain boolean, audited alike.
const twinParts = [
  { shape: 'cylinder', radius: 30, height: 80 },
  { shape: 'cylinder', radius: 30, height: 80, rotation: { pitch: 0, yaw: 0.001, roll: 0 } },
];
const gearParts = [
  { shape: 'cylinder', radius: 40, height: 20 },
  { shape: 'box', size: { x: 10, y: 12, z: 20 }, location: { x: 0, y: 44, z: 0 }, radialCount: 24 },
  { shape: 'cylinder', op: 'subtract', radius: 10, height: 40 },
  { shape: 'box', op: 'subtract', size: { x: 4, y: 24, z: 40 }, radialCount: 3 },
];

// The cube cut by a sphere, as SM_CubeFine was compiled.
const cubeCutParts = [{ shape: 'mesh', meshPath: '/Engine/BasicShapes/Cube' }, { shape: 'sphere', op: 'subtract', radius: 40, location: { x: 50, y: 50, z: 50 } }];

const flushParts = [
  { shape: 'box', size: { x: 100, y: 100, z: 50 } },
  { shape: 'box', size: { x: 100, y: 100, z: 50 }, location: { x: 100, y: 0, z: 0 } },
  { shape: 'box', op: 'subtract', size: { x: 40, y: 40, z: 20 }, location: { x: 50, y: 0, z: 15 } },
];

const testCases = [
  { scenario: 'COMPILE: a bevelled panel with a ring of bolt holes, a slot and vents, proved', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: panelParts, tolerance: 0.05, hardAngle: 30, uvScale: 50, materials: ['/Engine/BasicShapes/BasicShapeMaterial', '/Engine/EngineMaterials/DefaultMaterial'], outputPath: PANEL, collision: 'complex', placeActor: true, location: { x: -42000, y: 42000, z: 500 }, actorLabel: LABEL, minThickness: 2, surfaceSamples: 6000, volumeSamples: 30000, minAngle: 0.5, maxSliverShare: 0.1 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.kernel', equals: 'manifold', label: 'through Manifold' },
    { path: 'structuredContent.result.instances', equals: 12, label: 'body, six bolts, slot and four vents' },
    { path: 'structuredContent.result.proof.rules.manifold.failed', equals: 0, label: 'closed manifold as stored' },
    { path: 'structuredContent.result.proof.rules.program_surface.failed', equals: 0, label: 'on the program\'s surface' },
    { path: 'structuredContent.result.proof.rules.program_solid.failed', equals: 0, label: 'solid where the program is' },
    { path: 'structuredContent.result.proof.rules.hard_edges.failed', equals: 0, label: 'hard edges split, gentle ones shared' },
    { path: 'structuredContent.result.proof.rules.thickness.checked', gte: 1, label: 'walls measured' },
    { path: 'structuredContent.result.proof.topology.genus', equals: 6, label: 'six through holes' },
    { path: 'structuredContent.result.materialSlots', equals: 2, label: 'two slots' },
    { path: 'structuredContent.result.actorName', equals: LABEL, label: 'placed' },
  ] },
  { scenario: 'AUDIT: the panel against its own program', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: PANEL, parts: panelParts, tolerance: 0.05, hardAngle: 30, auditTolerance: 0.2, minThickness: 2 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'pass' },
    { path: 'structuredContent.result.programChecked', equals: true, label: 'program checked' },
  ] },
  { scenario: 'AUDIT: the placed panel against a program with no bolt holes', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', actorName: LABEL, parts: [panelParts[0], panelParts[2], panelParts[3]] }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.program_solid.failed', gte: 1, label: 'the holes are empty where the program is solid' },
    { path: 'structuredContent.result.rules.program_surface.failed', gte: 1, label: 'the hole walls lie off the program\'s surface' },
  ] },
  { scenario: 'AUDIT: the panel with a wall minimum it cannot meet', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: PANEL, minThickness: 40 }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'fail' },
    { path: 'structuredContent.result.rules.thickness.failed', gte: 1, label: 'thinner than 40 cm' },
    { path: 'structuredContent.result.programChecked', equals: false, label: 'no program' },
  ] },
  { scenario: 'COMPILE AGAIN: placeActor without a location reuses the panel\'s own actor where it stands', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: panelParts, tolerance: 0.05, hardAngle: 30, uvScale: 50, materials: ['/Engine/BasicShapes/BasicShapeMaterial', '/Engine/EngineMaterials/DefaultMaterial'], outputPath: PANEL, placeActor: true, actorLabel: LABEL, minAngle: 0.5, maxSliverShare: 0.1 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: `${R}.actorName`, equals: LABEL, label: 'the same actor' },
    { path: `${R}.actorSpawned`, equals: false, label: 'reused, not spawned again' },
    { path: `${R}.replaced`, equals: true, label: 'the panel replaced in place' },
  ] },
  { scenario: 'READ: the reused panel actor did not move', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: LABEL }, expected: 'success', assertions: [
    { path: `${R}.location.0`, approximately: -42000, tolerance: 1, label: 'x where it was placed' },
    { path: `${R}.location.1`, approximately: 42000, tolerance: 1, label: 'y where it was placed' },
    { path: `${R}.location.2`, approximately: 500, tolerance: 1, label: 'z where it was placed' },
  ] },
  { scenario: 'Setup: a user\'s cube actor', toolName: 'control_actor', arguments: { action: 'spawn', classPath: '/Script/Engine.StaticMeshActor', meshPath: '/Engine/BasicShapes/Cube.Cube', actorName: USER, location: { x: -42000, y: 42600, z: 500 } }, expected: 'success' },
  { scenario: 'ERROR: placeActor under the user\'s actor\'s label is refused before anything is built', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'box', size: { x: 50, y: 50, z: 50 } }], outputPath: `${DIR}/SM_Crate`, placeActor: true, actorLabel: USER, location: { x: 0, y: 0, z: 0 } }, expected: 'error|ACTOR_NAME_TAKEN' },
  { scenario: 'READ: the user\'s actor stands where it was', toolName: 'control_actor', arguments: { action: 'get_transform', actorName: USER }, expected: 'success', assertions: [
    { path: `${R}.location.0`, approximately: -42000, tolerance: 1, label: 'x kept' },
    { path: `${R}.location.1`, approximately: 42600, tolerance: 1, label: 'y kept' },
  ] },
  { scenario: 'AUDIT: the user\'s actor still shows its cube', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', actorName: USER }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.mesh`, includes: '/Engine/BasicShapes/Cube', label: 'its own mesh' },
  ] },
  { scenario: 'ERROR: the refused placement wrote no mesh', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/SM_Crate` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'COMPILE: a creased subdivision cap on a post', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: cageParts, outputPath: CAGE }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.topology.shells', equals: 1, label: 'one solid' },
    { path: 'structuredContent.result.proof.rules.hard_edges.failed', equals: 0, label: 'the creased rim shades hard' },
  ] },
  { scenario: 'COMPILE: an engine cube cut by a sphere, as a mesh part', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'mesh', meshPath: '/Engine/BasicShapes/Cube' }, { shape: 'sphere', op: 'subtract', radius: 40, location: { x: 50, y: 50, z: 50 } }], outputPath: `${DIR}/`, collision: 'box' }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.assetPath', includes: 'SM_HardSurface', label: 'the default name in the folder' },
  ] },
  { scenario: 'COMPILE: the cube cut by a sphere with a tighter boolean tolerance', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'mesh', meshPath: '/Engine/BasicShapes/Cube' }, { shape: 'sphere', op: 'subtract', radius: 40, location: { x: 50, y: 50, z: 50 } }], outputPath: `${DIR}/SM_CubeFine`, precision: 0.0001 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.precision', equals: 0.0001, label: 'the booleans took the tolerance given' },
  ] },
  { scenario: 'COMPILE: the coplanar fixture through Manifold', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: flushParts, outputPath: FLUSH_M, kernel: 'manifold' }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.topology.shells', equals: 1, label: 'one block' },
  ] },
  { scenario: 'COMPILE: the coplanar fixture through the engine\'s boolean, audited the same way', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: flushParts, outputPath: FLUSH_E, kernel: 'engine' }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.kernel', equals: 'engine', label: 'the engine kernel ran' },
    { path: 'structuredContent.result.proof.rules.manifold.checked', gte: 1, label: 'audited' },
  ] },
  { scenario: 'GATE: near-coincident twins, compiled, are proved', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: twinParts, outputPath: `${DIR}/SM_TwinManifold` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.kernel', equals: 'manifold', label: 'through Manifold' },
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
  ] },
  { scenario: 'GATE: the same twins through the engine\'s plain boolean fail the audit', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: twinParts, outputPath: `${DIR}/SM_TwinEngine`, kernel: 'engine', repair: false }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.kernel', equals: 'engine', label: 'the engine kernel ran' },
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'the plain engine boolean fails' },
    { path: 'structuredContent.result.proof.rules.slivers.failed', gte: 1, label: 'it leaves seam slivers' },
  ] },
  { scenario: 'GATE: a gear, compiled, is proved', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: gearParts, outputPath: `${DIR}/SM_GearManifold` }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'pass', label: 'proved' },
    { path: 'structuredContent.result.proof.topology.genus', equals: 1, label: 'one bore' },
  ] },
  { scenario: 'GATE: the gear through the engine\'s plain boolean fails the audit', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: gearParts, outputPath: `${DIR}/SM_GearEngine`, kernel: 'engine', repair: false }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.verdict', equals: 'fail', label: 'the plain engine boolean fails' },
    { path: 'structuredContent.result.proof.rules.hard_edges.failed', gte: 1, label: 'its seams shade wrong' },
  ] },
  { scenario: 'COMPILE AGAIN: the finer cube compiled again at its own path replaces it', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'mesh', meshPath: '/Engine/BasicShapes/Cube' }, { shape: 'sphere', op: 'subtract', radius: 40, location: { x: 50, y: 50, z: 50 } }], outputPath: `${DIR}/SM_CubeFine`, precision: 0.0001 }, expected: 'success', timeoutMs: 240000, assertions: [
    { path: 'structuredContent.result.replaced', equals: true, label: 'the static mesh there replaced in place' },
  ] },
  { scenario: 'ERROR: a compile over its own mesh part is refused', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'mesh', meshPath: `${DIR}/SM_CubeFine` }, { shape: 'sphere', op: 'subtract', radius: 20, location: { x: -50, y: -50, z: -50 } }], outputPath: `${DIR}/SM_CubeFine` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'AUDIT: the part is still the cube with one cut, as compiled', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/SM_CubeFine`, parts: cubeCutParts }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'it matches its own program' },
    { path: `${R}.rules.program_solid.failed`, equals: 0, label: 'no second cut' },
  ] },
  { scenario: 'ERROR: a program over its budget is refused before anything is built', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'sphere', radius: 1000, count: 16, step: { x: 100, y: 0, z: 0 } }], tolerance: 0.001, outputPath: `${DIR}/SM_TooBig` }, expected: 'error|BUDGET_EXCEEDED' },
  { scenario: 'ERROR: the refused program wrote nothing', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/SM_TooBig` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Setup: a material where a mesh could be written', toolName: 'manage_asset', arguments: { action: 'create_material', name: `M_Taken_${ts}`, path: DIR }, expected: 'success' },
  { scenario: 'ERROR: an output path holding a material is refused, the material kept', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'box', size: { x: 50, y: 50, z: 50 } }], outputPath: `${DIR}/M_Taken_${ts}` }, expected: 'error|ASSET_EXISTS' },
  { scenario: 'ERROR: an open cage', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'cage', cageVertices: cube, cageFaces: faces.slice(0, 5) }], outputPath: `${DIR}/SM_Open` }, expected: 'error|INVALID_CAGE' },
  { scenario: 'ERROR: a program that leaves nothing', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'sphere', radius: 10 }, { shape: 'sphere', op: 'intersect', radius: 10, location: { x: 500, y: 0, z: 0 } }], outputPath: `${DIR}/SM_Empty` }, expected: 'error|EMPTY_RESULT' },
  { scenario: 'ERROR: a mesh part that is not there', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'mesh', meshPath: `${DIR}/Missing` }], outputPath: `${DIR}/SM_Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: writing into engine content', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'box' }], outputPath: '/Engine/BasicShapes/SM_Nope' }, expected: 'error|INVALID_PATH' },
  { scenario: 'ERROR: a profile that crosses itself', toolName: 'manage_geometry', arguments: { action: 'compile_hard_surface', parts: [{ shape: 'prism', profile: [[0, 0], [10, 10], [10, 0], [0, 10]], height: 5 }], outputPath: `${DIR}/SM_Bow` }, expected: 'error|INVALID_PROFILE' },
  { scenario: 'ERROR: an audit naming no mesh', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/Missing` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Cleanup: the panel actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: LABEL }, expected: 'success' },
  { scenario: 'Cleanup: the user\'s actor', toolName: 'control_actor', arguments: { action: 'delete', actorName: USER }, expected: 'success' },
  { scenario: 'Cleanup: the assets', toolName: 'manage_asset', arguments: { action: 'delete', paths: [DIR] }, expected: 'success' },
];

runToolTests('compile-hard-surface', testCases);
