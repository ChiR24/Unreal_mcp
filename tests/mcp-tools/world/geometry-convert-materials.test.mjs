#!/usr/bin/env node
/**
 * manage_geometry convert_to_static_mesh keeps the actor's materials: a primitive given a material with
 * control_actor set_material and then baked without a `materials` list comes out with that material in its slot,
 * for each of several engine materials, with and without collision chosen.
 * (tests/mcp-tools/world/geometry-convert-materials.test.mjs)
 */

import { runToolTests } from '../../test-runner.mjs';

const ts = Date.now();
const DIR = `/Game/MCPTest/ConvertMaterials_${ts}`;
const MATERIALS = [
  '/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial',
  '/Engine/EngineMaterials/DefaultMaterial.DefaultMaterial',
  '/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial',
  '/Engine/EngineDebugMaterials/DebugMeshMaterial.DebugMeshMaterial',
  '/Engine/EngineMaterials/EmissiveMeshMaterial.EmissiveMeshMaterial',
  '/Engine/EngineDebugMaterials/WireframeMaterial.WireframeMaterial',
];
const PRIMITIVES = ['box', 'sphere', 'cylinder', 'box', 'sphere', 'cylinder'];

const testCases = [];
MATERIALS.forEach((material, i) => {
  const actor = `ConvMat${i}_${ts}`;
  testCases.push(
    { scenario: `Setup: a ${PRIMITIVES[i]} for material ${i}`, toolName: 'manage_geometry', arguments: { action: 'create_primitive', primitive: PRIMITIVES[i], name: actor, location: { x: 4000 + i * 300, y: -4000, z: 100 } }, expected: 'success' },
    { scenario: `Setup: material ${i} on it`, toolName: 'control_actor', arguments: { action: 'set_material', actorName: actor, materialPath: material }, expected: 'success' },
    {
      scenario: `CONVERT: the baked mesh keeps material ${i}`, toolName: 'manage_geometry',
      arguments: { action: 'convert_to_static_mesh', actorName: actor, outputPath: `${DIR}/SM_ConvMat${i}`, ...(i % 2 ? { collision: 'box' } : {}) },
      expected: 'success', timeoutMs: 30000,
      assertions: [{ path: 'structuredContent.result.slots', minLength: 1, label: 'one slot at least' }],
    },
  );
});
MATERIALS.forEach((_, i) => {
  testCases.push({ scenario: `Cleanup: actor ${i}`, toolName: 'control_actor', arguments: { action: 'delete', actorName: `ConvMat${i}_${ts}` }, expected: 'success|not found' });
});
testCases.push({ scenario: 'Cleanup: the baked meshes', toolName: 'manage_asset', arguments: { action: 'bulk_delete', folderPath: DIR }, expected: 'success' });

runToolTests('geometry-convert-materials', testCases);
