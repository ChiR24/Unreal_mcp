#!/usr/bin/env node
// Sculpt and bake: the engine's sphere solidified by winding number and sculpted with strokes (a tapering horn,
// a drilled hole, an inflated bump), extracted over Kuhn tetrahedra and Taubin-smoothed, proved closed and true to the
// sculpt while plain Laplacian smoothing would have shrunk it. Maps baked from sculpts onto the engine's sphere and cube;
// a bake long enough to outlast the answer window is answered as a task and its result read, and the same bake cancelled
// while it bakes stops within seconds with no texture written. Refused, with their
// sources left as they were: a sculpt or a repacked mesh over its own source, smoothing that would grow the finest
// wrinkles, a bake over its memory budget.
// (tests/mcp-tools/world/sculpt-bake.test.mjs)

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/Sculpt_${ts}`;
const SPHERE = '/Engine/BasicShapes/Sphere';
const CUBE = '/Engine/BasicShapes/Cube';
const R = 'structuredContent.result';
const HORN = { op: 'add', points: [{ x: 0, y: 0, z: 45 }, { x: 0, y: 10, z: 70 }, { x: 0, y: 25, z: 85 }], radii: [14, 8, 2], blend: 6, material: 1 };
const DRILL = { op: 'carve', points: [{ x: -80, y: 0, z: 0 }, { x: 80, y: 0, z: 0 }], radius: 12, blend: 4 };
const BUMP = { op: 'inflate', points: [{ x: 0, y: -50, z: 0 }], radius: 25, amount: 6 };
// The bake's high mesh: the sphere with bumps, a ridge in its own slot and a dent, all within reach of the sphere's cage.
const HIGH_STROKES = [
  { op: 'inflate', points: [{ x: 50, y: 0, z: 0 }], radius: 20, amount: 2.5 },
  { op: 'inflate', points: [{ x: 0, y: -50, z: 0 }], radius: 25, amount: -2 },
  { op: 'add', points: [{ x: -35, y: 0, z: 35 }, { x: -35, y: 35, z: 0 }], radius: 2.5, blend: 1.5, material: 1 },
  { op: 'carve', points: [{ x: 0, y: 0, z: 52 }], radius: 6, blend: 1 },
];
const LOW = `${DIR}/SM_Ball_Low`;

const testCases = [
  { scenario: 'unit: field, extraction and smoothing', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Character.Sculpt', maxTests: 5, timeoutSeconds: 60 }, expected: 'success', timeoutMs: 100000, assertions: [{ path: `${R}.allPassed`, equals: true, label: 'every check passed' }] },

  { scenario: 'SCULPT: the sphere with a horn, a drilled hole and a bump', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: SPHERE, strokes: [HORN, DRILL, BUMP], resolution: 128, smoothIterations: 60, outputPath: `${DIR}/SM_Sculpt` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.rules.manifold.failed`, equals: 0, label: 'closed manifold, no crossing faces' },
    { path: `${R}.rules.strokes.checked`, gte: 4, label: 'stroke points checked' },
    { path: `${R}.rules.stored.failed`, equals: 0, label: 'the stored asset is the same solid' },
    { path: `${R}.materialSlots`, equals: 2, label: 'the horn has its own slot' },
    { path: `${R}.volumeChange`, gte: -0.005, label: 'Taubin keeps the volume (no shrinking)' },
    { path: `${R}.laplacianVolumeChange`, lte: -0.005, label: 'the same steps of plain Laplacian smoothing would have shrunk it' },
  ] },
  { scenario: 'SCULPT: strokes alone at a set voxel size, longer smoothing and a tighter tolerance, box collision', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [{ points: [{ x: 0, y: 0, z: 0 }], radius: 40 }, { points: [{ x: 0, y: 0, z: 30 }, { x: 0, y: 0, z: 90 }], radius: 12, blend: 10 }], voxelSize: 1.5, smoothIterations: 30, lambda: 0.6, passBand: 0.08, tolerance: 1.2, maxVolumeChange: 0.02, collision: 'box', outputPath: `${DIR}/` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.voxelSize`, equals: 1.5, label: 'the voxel size asked for' },
    { path: `${R}.assetPath`, equals: `${DIR}/SM_Sculpt.SM_Sculpt`, label: 'the folder took the default name' },
  ] },
  { scenario: 'SCULPT: paint marks an eye and a band on a ball and leaves its shape', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [
    { points: [{ x: 0, y: 0, z: 0 }], radius: 30, material: 0 },
    { op: 'paint', points: [{ x: 29, y: 0, z: 8 }], radius: 7, material: 1 },
    { op: 'paint', points: [{ x: 31, y: 0, z: 8 }], radius: 2.5, material: 2 },
    { op: 'paint', points: [{ x: -40, y: 0, z: -12 }, { x: 40, y: 0, z: -12 }], radius: 2, material: 3 },
  ], voxelSize: 0.75, outputPath: `${DIR}/SM_Painted` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.rules.paint.checked`, equals: 3, label: 'three paint strokes' },
    { path: `${R}.rules.paint.failed`, equals: 0, label: 'each reached the surface' },
    { path: `${R}.materialSlots`, equals: 4, label: 'the ball, the eye, its pupil and the band' },
    { path: `${R}.painted.0`, gte: 50, label: 'the eye painted' },
    { path: `${R}.painted.1`, gte: 5, label: 'the pupil painted over the eye' },
    { path: `${R}.painted.2`, gte: 50, label: 'the band painted' },
    { path: `${R}.volume`, approximately: 113097, tolerance: 1700, label: 'the shape is the ball alone (4/3 pi 30^3 within 1.5%)' },
    { path: `${R}.grid.0`, lte: 95, label: 'paint strokes do not grow the grid' },
  ] },
  { scenario: 'SCULPT: a paint stroke that reaches no surface fails its rule', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [
    { points: [{ x: 0, y: 0, z: 0 }], radius: 20, material: 0 },
    { op: 'paint', points: [{ x: 0, y: 0, z: 200 }], radius: 5, material: 1 },
  ], voxelSize: 1, outputPath: `${DIR}/SM_PaintMiss` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'fail', label: 'the verdict fails' },
    { path: `${R}.rules.paint.failed`, equals: 1, label: 'the stroke that touched nothing is named' },
    { path: `${R}.painted.0`, equals: 0, label: 'it painted no triangle' },
    { path: `${R}.reached.0`, equals: 0, label: 'and reached none' },
  ] },
  { scenario: 'SCULPT: two inflates stacked 15 cm off a ball move empty space 12 cm and leave it empty', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [
    { points: [{ x: 0, y: 0, z: 0 }], radius: 5 },
    { op: 'inflate', points: [{ x: 20, y: 0, z: 0 }], radius: 8, amount: 6 },
    { op: 'inflate', points: [{ x: 20, y: 0, z: 0 }], radius: 8, amount: 6 },
  ], voxelSize: 1, smoothIterations: 0, outputPath: `${DIR}/SM_StackedInflate` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.volume`, approximately: 523.6, tolerance: 26, label: 'the ball alone (4/3 pi 5^3 within 5%): no solid where the inflates met' },
  ] },
  { scenario: 'SCULPT: two bars 0.6 voxel apart: smoothing does not pull the sheets of the gap through each other', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [
    { points: [{ x: -10, y: 0, z: 0 }, { x: 10, y: 0, z: 0 }], radius: 3 },
    { points: [{ x: -10, y: 0, z: 6.6 }, { x: 10, y: 0, z: 6.6 }], radius: 3 },
  ], voxelSize: 1, smoothIterations: 40, outputPath: `${DIR}/SM_Gap` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.rules.manifold.failed`, equals: 0, label: 'no faces cross (unguarded, 40 steps cross 24 pairs here)' },
    { path: `${R}.unsmoothed`, gte: 1, label: 'the gap\'s sheets kept where the extraction put them' },
    { path: `${R}.rules.manifold.text`, includes: '2 shells', label: 'the two bars still apart' },
    { path: `${R}.rules.field.failed`, equals: 0, label: 'every vertex on the sculpted surface' },
  ] },
  { scenario: 'SCULPT: a paint stroke painted over whole by a later one reached the surface: told, not failed', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [
    { points: [{ x: 0, y: 0, z: 0 }], radius: 20, material: 0 },
    { op: 'paint', points: [{ x: 20, y: 0, z: 0 }], radius: 2, material: 1 },
    { op: 'paint', points: [{ x: 20, y: 0, z: 0 }], radius: 6, material: 2 },
  ], voxelSize: 1, outputPath: `${DIR}/SM_PaintCovered` }, expected: 'success', timeoutMs: 600000, assertions: [
    { path: `${R}.rules.paint.failed`, equals: 0, label: 'both strokes reached the surface' },
    { path: `${R}.rules.paint.text`, includes: '1 painted over whole', label: 'the hidden stroke is told' },
    { path: `${R}.reached.0`, gte: 1, label: 'the small stroke reached the surface' },
    { path: `${R}.painted.0`, equals: 0, label: 'and holds none of it' },
    { path: `${R}.painted.1`, gte: 1, label: 'the later stroke holds its triangles' },
  ] },
  { scenario: 'ERROR: a sculpt written over its own source is refused', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: `${DIR}/SM_Gap`, strokes: [{ points: [{ x: 0, y: 0, z: 30 }], radius: 5 }], voxelSize: 1, outputPath: `${DIR}/SM_Gap` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'AUDIT: the source is still the two bars', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/SM_Gap` }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.topology.shells`, equals: 2, label: 'two shells, no ball added' },
  ] },
  { scenario: 'ERROR: lambda 1 would grow the finest wrinkles each step', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [{ points: [{ x: 0, y: 0, z: 0 }], radius: 20 }], voxelSize: 1, lambda: 1, outputPath: `${DIR}/SM_Unstable` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a pass band of 1 over 10 steps would swell the waves under it about 3 times', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [{ points: [{ x: 0, y: 0, z: 0 }], radius: 20 }], voxelSize: 1, lambda: 0.5, passBand: 1, smoothIterations: 10, outputPath: `${DIR}/SM_Swell` }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'unit: atlas packing, curvature, hemisphere rays, dilation', toolName: 'system_control', arguments: { action: 'run_tests', filter: 'EngineWire.Character.Bake', maxTests: 5, timeoutSeconds: 60 }, expected: 'success', timeoutMs: 100000, assertions: [{ path: `${R}.allPassed`, equals: true, label: 'every check passed' }] },
  { scenario: 'Setup: the high mesh to bake from', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: SPHERE, strokes: HIGH_STROKES, resolution: 160, outputPath: `${DIR}/SM_Ball_High` }, expected: 'success', timeoutMs: 600000, assertions: [{ path: `${R}.verdict`, equals: 'pass', label: 'a proved sculpt' }] },
  { scenario: 'BAKE: six maps onto the sphere, its chart repacked at one texel density', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, name: 'Ball', outputPath: DIR, resolution: 256, padding: 4, aoRays: 16 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.lowMeshPath`, equals: `${LOW}.SM_Ball_Low`, label: 'the repacked low mesh' },
    { path: `${R}.rules.no_overlap.failed`, equals: 0, label: 'no texel in two charts' },
    { path: `${R}.coverage`, gte: 0.99, label: 'the rays found the high mesh' },
    { path: `${R}.normalErrorP99`, lte: 2, label: 'the stored normal map decodes to the high mesh\'s normals' },
    { path: `${R}.textures.Normal`, equals: `${DIR}/T_Ball_Normal.T_Ball_Normal`, label: 'the normal map' },
    { path: `${R}.textures.ID`, equals: `${DIR}/T_Ball_ID.T_Ball_ID`, label: 'the ID map' },
    { path: `${R}.meanAo`, lte: 0.999, label: 'the dent and ridge occlude' },
  ] },
  { scenario: 'BAKE: the painted ball\'s slots baked as colour beside the six maps', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Painted`, name: 'Painted', outputPath: `${DIR}/Painted`, resolution: 128, rear: 25, slotColors: ['#F4C7A1', '#FAFAFA', '#141420', '#E64640'] }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.textures.BaseColor`, equals: `${DIR}/Painted/T_Painted_BaseColor.T_Painted_BaseColor`, label: 'the base colour map' },
    { path: `${R}.rules.stored.checked`, equals: 7, label: 'seven maps read back' },
    { path: `${R}.coverage`, gte: 0.99, label: 'the rays found the ball inside the sphere' },
  ] },
  { scenario: 'ERROR: fewer slot colours than the high mesh has slots', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Painted`, outputPath: `${DIR}/Painted`, resolution: 64, rear: 25, slotColors: ['#FFFFFF', '#000000'] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'Setup: a sculpted cube to bake from', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: CUBE, strokes: [{ op: 'carve', points: [{ x: 0, y: 0, z: 50 }], radius: 15, blend: 4 }, { op: 'add', points: [{ x: 50, y: -20, z: 0 }, { x: 50, y: 20, z: 0 }], radius: 4, blend: 3, material: 1 }], resolution: 128, outputPath: `${DIR}/SM_Box_High` }, expected: 'success', timeoutMs: 600000, assertions: [{ path: `${R}.verdict`, equals: 'pass', label: 'a proved sculpt' }] },
  { scenario: 'BAKE: the cube\'s charts equalized and packed over two UDIM tiles', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: CUBE, highMeshPath: `${DIR}/SM_Box_High`, name: 'Box', outputPath: DIR, tiles: 2, resolution: 256, rear: 20 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.tiles`, equals: 2, label: 'two UDIM tiles' },
    { path: `${R}.rules.texel_density.failed`, equals: 0, label: 'every chart at one texel density' },
    { path: `${R}.rules.no_overlap.failed`, equals: 0, label: 'no texel in two charts' },
    { path: `${R}.normalErrorP99`, lte: 2, label: 'the stored normal map decodes to the high mesh\'s normals' },
  ] },
  { scenario: 'BAKE: again onto the packed low mesh\'s own UVs, with a set cage, AO reach and curvature scale', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: `${DIR}/SM_Box_Low`, highMeshPath: `${DIR}/SM_Box_High`, repack: false, name: 'BoxOwn', outputPath: `${DIR}/Own/`, resolution: 128, front: 4, rear: 4, aoDistance: 20, curvatureScale: 0.2, minCoverage: 0.98, maxNormalError: 2.5 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.tiles`, equals: 2, label: 'its UVs reach two tiles' },
    { path: `${R}.heightRange`, equals: 4, label: 'height spans the cage' },
    { path: `${R}.curvatureScale`, equals: 0.2, label: 'the curvature scale asked for' },
  ] },
  { scenario: 'BAKE: repacked to a set mesh path over one tile', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/SM_Ball_One`, outputPath: `${DIR}/One`, resolution: 128 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.tiles`, equals: 1, label: 'one tile' },
    { path: `${R}.lowMeshPath`, equals: `${DIR}/SM_Ball_One.SM_Ball_One`, label: 'the mesh path asked for' },
  ] },
  { scenario: 'ERROR: the repacked low mesh written over the high mesh is refused', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/SM_Ball_High`, outputPath: `${DIR}/Over`, resolution: 64 }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'is the asset this compile reads from', label: 'refused as the bake\'s own source, not for another reason' },
  ] },
  { scenario: 'ERROR: the repacked low mesh written where the bake writes its normal map is refused', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/Clash/T_Clash_Normal`, outputPath: `${DIR}/Clash`, name: 'Clash', resolution: 64 }, expected: 'error|INVALID_ARGUMENT', assertions: [
    { path: 'structuredContent.message', includes: 'is where this bake writes its Normal map', label: 'refused as the normal map\'s path' },
  ] },
  { scenario: 'ERROR: the refused bake wrote no mesh where the normal map goes', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/Clash/T_Clash_Normal` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'AUDIT: the high mesh is still the sculpt', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/SM_Ball_High` }, expected: 'success', timeoutMs: 180000, assertions: [
    { path: `${R}.triangles`, gte: 20000, label: 'the sculpt\'s triangles, not the sphere\'s' },
  ] },
  { scenario: 'ERROR: a cube\'s six charts packed over six of ten 4096 tiles are over the bake\'s memory budget, refused before the repacked mesh is written', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: CUBE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/SM_Cube_Huge`, outputPath: `${DIR}/Huge`, tiles: 10, resolution: 4096 }, expected: 'error|BUDGET_EXCEEDED' },
  { scenario: 'ERROR: the refused bake wrote no mesh', toolName: 'manage_geometry', arguments: { action: 'audit_hard_surface', meshPath: `${DIR}/SM_Cube_Huge` }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'LONG: a one-chart sphere allowed ten 4096 tiles is charted for the one tile its plan uses, and bakes', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/SM_Ball_Huge`, outputPath: `${DIR}/Huge`, name: 'Huge', tiles: 10, resolution: 4096, aoRays: 1 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: `${R}.tiles`, equals: 1, label: 'one tile used of the ten allowed' },
    { path: `${R}.resolution`, equals: 4096, label: 'at 4096' },
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
  ] },
  { scenario: 'LONG: a 2048 bake with 128 AO rays outlasts the answer window: answered as a task, its result read', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/SM_Ball_Long`, outputPath: `${DIR}/Long`, name: 'Long', resolution: 2048, aoRays: 128 }, expected: 'success', timeoutMs: 900000, assertions: [
    { path: 'answeredAsTask.taskId', exists: true, label: 'answered first with its task (receipt.task), not inline' },
    { path: `${R}.verdict`, equals: 'pass', label: 'every rule held' },
    { path: `${R}.resolution`, equals: 2048, label: 'at 2048' },
    { path: `${R}.textures.Normal`, equals: `${DIR}/Long/T_Long_Normal.T_Long_Normal`, label: 'the normal map written' },
  ] },
  { scenario: 'CANCEL: the same bake cancelled once its tile is baking stops within seconds, with no texture written', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputMeshPath: `${DIR}/SM_Ball_Stopped`, outputPath: `${DIR}/Stopped`, name: 'Stopped', resolution: 2048, aoRays: 128 }, cancelTask: { atProgress: 0.05, pollMs: 1000 }, expected: 'error|CANCELLED', timeoutMs: 900000, assertions: [
    { path: 'answeredAsTask.cancelledAtProgress', gte: 0.05, label: 'cancelled once the tile was baking, not before the bake began' },
    { path: 'answeredAsTask.cancelledAtProgress', lte: 0.89, label: 'cancelled while the tile was baking (below 0.90), not once its proof had begun' },
    { path: 'answeredAsTask.stoppedWithinMs', lte: 30000, label: 'the stopped work answered within 30 s of the cancel (the whole bake takes minutes)' },
    { path: 'structuredContent.message', includes: 'no texture was written', label: 'the stopped work says no texture was written' },
    { path: 'structuredContent.message', includes: `${DIR}/SM_Ball_Stopped`, label: 'and names the repacked low mesh that stays' },
  ] },
  { scenario: 'VERIFY: the cancelled bake wrote no normal map', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/Stopped/T_Stopped_Normal` }, expected: 'success', assertions: [{ path: `${R}.exists`, equals: false, label: 'no T_Stopped_Normal' }] },
  { scenario: 'VERIFY: the cancelled bake wrote no AO map', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/Stopped/T_Stopped_AO` }, expected: 'success', assertions: [{ path: `${R}.exists`, equals: false, label: 'no T_Stopped_AO' }] },
  { scenario: 'VERIFY: the repacked low mesh, written before the bake, stays', toolName: 'manage_asset', arguments: { action: 'exists', assetPath: `${DIR}/SM_Ball_Stopped` }, expected: 'success', assertions: [{ path: `${R}.exists`, equals: true, label: 'SM_Ball_Stopped stays' }] },
  { scenario: 'ERROR: padding too wide for the tile', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputPath: DIR, resolution: 64, padding: 64 }, expected: 'error|ATLAS_FULL' },
  { scenario: 'ERROR: no high mesh', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: '/Game/Nope/SM_Nope' }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'ERROR: maps outside the project', toolName: 'manage_geometry', arguments: { action: 'bake_mesh_maps', lowMeshPath: SPHERE, highMeshPath: `${DIR}/SM_Ball_High`, outputPath: '/Engine/Baked' }, expected: 'error|INVALID_PATH' },
  { scenario: 'ERROR: only carving leaves nothing to sculpt', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [DRILL] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: a paint stroke without a material', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [{ points: [{ x: 0, y: 0, z: 0 }], radius: 20 }, { op: 'paint', points: [{ x: 20, y: 0, z: 0 }], radius: 5 }] }, expected: 'error|INVALID_ARGUMENT' },
  { scenario: 'ERROR: an unknown stroke op', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', strokes: [{ op: 'smear', points: [{ x: 0, y: 0, z: 0 }] }] }, expected: 'error|INVALID_PARAMETER_VALUE' },
  { scenario: 'ERROR: output outside the project', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: SPHERE, outputPath: '/Engine/SM_Sculpt' }, expected: 'error|INVALID_PATH' },
  { scenario: 'ERROR: a grid too large', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: SPHERE, voxelSize: 0.1 }, expected: 'error|GRID_TOO_LARGE' },
  { scenario: 'ERROR: a missing source', toolName: 'manage_geometry', arguments: { action: 'compile_sculpt', meshPath: '/Game/Nope/SM_Nope' }, expected: 'error|ASSET_NOT_FOUND' },
  { scenario: 'Cleanup', toolName: 'manage_asset', arguments: { action: 'delete', path: DIR, force: true }, expected: 'success|not found' },
];

await runToolTests('sculpt-bake', testCases);
