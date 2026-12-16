// A material draws on a kind of mesh only with that usage flag, and the editor shows a missing one nowhere outside Play:
// a cooked game draws the default material instead. The audit (system_control validate_assets materialUsage) and the
// tools that hand a mesh its materials read two usages a component's class does not tell: MorphTargets for a slot a
// morph target moves (a face, once a morph plays), and Nanite for a static mesh with Nanite on that a Blueprint gives a
// material at run time.

import { readFileSync } from 'node:fs';

import { describe, expect, it } from 'vitest';

const read = (path: string): string =>
  readFileSync(`plugins/EngineWire/Source/EngineWire/Private/Domains/${path}`, 'utf8').replace(/\r\n/gu, '\n');

const audit = read('SystemControl/McpSystemMaterialUsage.cpp');
const graph = read('MaterialAuthoring/Properties/McpMatUsageGraph.cpp');

describe('material usage a component\'s class does not tell', () => {
  it('is audited for the slots a morph target moves, on a mesh and on a component', () => {
    expect(audit).toContain('McpMorphNeed{MATUSAGE_MorphTargets, TEXT("MorphTargets"), TEXT("bUsedWithMorphTargets")}');
    expect(audit).toContain('McpMaterialUsage::MorphSlots(Skeletal)');
    expect(audit).toContain('McpMaterialUsage::MorphSlots(Skinned ? MCP_SKELETAL_MESH_ASSET(Skinned) : nullptr)');
  });

  it('is read for a run-time material from the component the node acts on', () => {
    expect(graph).toMatch(/if \(DrawsNanite\(Part, Meshes\)\)\s*\{\s*Use\.Usage = MATUSAGE_Nanite;/u);
    expect(graph).toMatch(/if \(MorphsSlot\(Part, SlotOf\(Call\)\)\)\s*\{\s*Use\.Usage = MATUSAGE_MorphTargets;/u);
  });

  it('is named by the audit for every usage a run-time material can need', () => {
    // A usage RunTimeUses emits and McpNeedFor does not know would be listed as InstancedStaticMeshes, its fallback.
    const emitted = new Set([...graph.matchAll(/MATUSAGE_(\w+)/gu)].map((match) => match[1]));
    emitted.delete('MAX');
    emitted.delete('InstancedStaticMeshes');
    const needFor = audit.slice(audit.indexOf('McpNeedFor(EMaterialUsage Usage)'), audit.indexOf('#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS'));
    expect([...emitted].sort()).toEqual(['MorphTargets', 'Nanite', 'SkeletalMesh', 'SplineMesh']);
    expect([...emitted].filter((usage) => !needFor.includes(`MATUSAGE_${usage}`))).toEqual([]);
    expect(audit).toContain('McpCheckUsage(Use.Material, McpNeedFor(Use.Usage), Use.Node, Out)');
  });

  it('is set by the tools that give a skeletal mesh a morph target or a material', () => {
    expect(read('Skeleton/MorphTargets/McpSkeletonMorphTargetEditing.cpp')).toContain('McpMaterialUsage::EnsureForMorphSlots(Mesh,');
    expect(read('Skeleton/MorphTargets/McpSkeletonMorphTargetImport.cpp')).toContain('McpMaterialUsage::EnsureForMorphSlots(TargetMesh,');
    const assign = read('AssetWorkflow/Materials/McpAssetMeshMats.cpp');
    expect(assign.indexOf('McpMaterialUsage::MorphSlots(Slots.Skeletal)')).toBeGreaterThan(-1);
    expect(assign.indexOf('McpMaterialUsage::MorphSlots(Slots.Skeletal)')).toBeLessThan(assign.indexOf('ApplyToSkeletalMesh(Slots.Skeletal, Assignments);'));
    expect(assign).toContain('McpMaterialUsage::Ensure(GivenMorphed, MATUSAGE_MorphTargets)');
  });

  it('names a missing flag where the engine sets it: the instance from 5.8, the base material before', () => {
    expect(audit).toContain('const FString Material = Unsaved ? Unsaved->GetPathName() : Owner->GetPathName();');
  });

  it('is read back by get_material_info, for a material and for an instance', () => {
    const info = read('MaterialAuthoring/Queries/McpMatGetMatInfo.cpp');
    expect(info).toContain('McpMaterialUsage::UsageNames(Material)');
    expect(info).toContain('McpMaterialUsage::UsageNames(Instance)');
  });
});
