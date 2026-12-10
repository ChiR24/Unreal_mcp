// Copyright (c) 2025 EngineWire Contributors
//
// How lane agents are drawn: the crowd visualization trait draws each one as an instance of the profile's mesh. The
// trait's engine defaults spawn an actor for an agent near the viewer (high and medium detail), and populate_lanes gives
// it none: the engine then logged "Template actor type -1 is not referring to a valid type" for those agents on every
// frame. So every detail level that is drawn at all is the mesh instance. The editor never draws those instances outside
// Play, so it never gives the mesh's materials the instanced mesh usage: Play and a cooked game drew every agent with the
// default material (black figures walking a lit plaza). The materials get that usage, saved, when the agents are made.

#include "Agents/McpLaneAgentsAssets.h"

#if MCP_HAS_ZONEGRAPH && MCP_HAS_MASS // the engine plugin this file reads is linked (EngineWireZoneGraph.Build.cs)

#include "Domains/MaterialAuthoring/Properties/McpMatUsage.h"
#include "Engine/StaticMesh.h"
#include "MassEntityTraitBase.h"
#include "MassRepresentationTypes.h"
#include "UObject/EnumProperty.h"

namespace McpLaneAgents
{
void SetLook(UMassEntityTraitBase& Trait, UStaticMesh& Mesh, const FProfile& Profile)
{
	const UClass* Class = Trait.GetClass();
	const FStructProperty* Desc = CastField<FStructProperty>(Class->FindPropertyByName(TEXT("StaticMeshInstanceDesc")));
	if (Desc && Desc->Struct == FStaticMeshInstanceVisualizationDesc::StaticStruct())
	{
		FStaticMeshInstanceVisualizationDesc* Visual = Desc->ContainerPtrToValuePtr<FStaticMeshInstanceVisualizationDesc>(&Trait);
		Visual->Meshes.Reset();
		FMassStaticMeshInstanceVisualizationMeshDesc& Drawn = Visual->Meshes.AddDefaulted_GetRef();
		Drawn.Mesh = &Mesh;
		const FTransform Placed(FRotator::ZeroRotator, FVector(0.0, 0.0, -Mesh.GetBoundingBox().Min.Z * Profile.MeshScale.Z), Profile.MeshScale);  // its bottom on the ground
#if MCP_HAS_MASS_MESH_DESC_LOCAL_TRANSFORM
		Drawn.LocalTransform = Placed;
#else
		Visual->bUseTransformOffset = true; // one mesh, so the visualization's own offset places it
		Visual->TransformOffset = Placed;
#endif
	}
	// The representation parameters are a protected struct of the trait, not exported: their LOD table is set by reflection.
	const FStructProperty* Params = CastField<FStructProperty>(Class->FindPropertyByName(TEXT("Params")));
	// EMassRepresentationType is a uint8 enum, which reflection holds as a byte (FProperty::GetElementSize is 5.5 on).
	static_assert(sizeof(EMassRepresentationType) == 1, "the LOD table is read as one byte an entry");
	const FEnumProperty* Lods = Params ? CastField<FEnumProperty>(Params->Struct->FindPropertyByName(TEXT("LODRepresentation"))) : nullptr;
	if (!Lods || !CastField<FByteProperty>(Lods->GetUnderlyingProperty()))
	{
		return;
	}
	void* Representation = Params->ContainerPtrToValuePtr<void>(&Trait);
	for (int32 Lod = 0; Lod < Lods->ArrayDim; ++Lod)
	{
		EMassRepresentationType* Type = Lods->ContainerPtrToValuePtr<EMassRepresentationType>(Representation, Lod);
		if (*Type == EMassRepresentationType::HighResSpawnedActor || *Type == EMassRepresentationType::LowResSpawnedActor)
		{
			*Type = EMassRepresentationType::StaticMeshInstance;
		}
	}
}

int32 EnsureLookUsage(const FProfile& Profile, FJsonObject& Out)
{
	const UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, *Profile.Mesh);
	return McpMaterialUsage::EnsureForMeshes(MakeArrayView(&Mesh, 1), MATUSAGE_InstancedStaticMeshes, true, Out);
}
} // namespace McpLaneAgents

#endif // MCP_HAS_ZONEGRAPH && MCP_HAS_MASS
