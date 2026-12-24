// Copyright (c) 2025 EngineWire Contributors
//
// The surface of a static mesh's first LOD, for allocate_budgets (McpBudgetAllocate.h): the summed area of its source
// triangles (the mesh description) per material slot, by the slot each triangle's polygon group names, and the
// triangles' centres and areas for what the views see of it. A box shared among the slots by triangle count is a poor
// stand-in on a large mesh: an atrium's floor and its few-triangle curtains would weigh alike per triangle. A mesh of
// many triangles keeps an even stride of each slot's, each sample weighted so the slot's area is kept.

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"

#include "Engine/StaticMesh.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"

namespace McpBudgetAllocate
{
namespace
{
constexpr int32 MostSamples = 4096;
}

const FSurface& SurfaceOf(const UStaticMesh& Mesh, TMap<const UStaticMesh*, FSurface>& Cache)
{
	if (const FSurface* Known = Cache.Find(&Mesh))
	{
		return *Known;
	}
	FSurface& Out = Cache.Add(&Mesh);
	Out.SlotAreas.Init(0.0, Mesh.GetStaticMaterials().Num());
#if WITH_EDITOR
	const FMeshDescription* Description = McpHandlerUtils::MeshSource(&Mesh);
	if (!Description)
	{
		return Out;
	}
	const FStaticMeshConstAttributes Attributes(*Description);
	const TVertexAttributesConstRef<FVector3f> Positions = Attributes.GetVertexPositions();
	const TPolygonGroupAttributesConstRef<FName> SlotNames = Attributes.GetPolygonGroupMaterialSlotNames();
	TMap<FPolygonGroupID, int32> SlotOf;
	for (const FPolygonGroupID Group : Description->PolygonGroups().GetElementIDs())
	{
		const int32 Named = Mesh.GetMaterialIndexFromImportedMaterialSlotName(SlotNames[Group]);
		SlotOf.Add(Group, Named != INDEX_NONE ? Named : Group.GetValue()); // unnamed: groups follow the slots' order
	}
	// Each slot's triangles, then a stride through them that keeps its share of the samples (one at least).
	TArray<int32> Count;
	Count.Init(0, Out.SlotAreas.Num());
	for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
	{
		const int32 Slot = SlotOf.FindRef(Description->GetTrianglePolygonGroup(Triangle));
		if (Count.IsValidIndex(Slot))
		{
			++Count[Slot];
		}
	}
	const int32 All = FMath::Max(1, Description->Triangles().Num());
	TArray<int32> Stride, Seen;
	TArray<double> Sampled;
	Seen.Init(0, Count.Num());
	Sampled.Init(0.0, Count.Num());
	for (const int32 Slot : Count)
	{
		const int32 Share = FMath::Max(1, int32(int64(MostSamples) * Slot / All));
		Stride.Add(FMath::Max(1, FMath::DivideAndRoundUp(Slot, Share)));
	}
	for (const FTriangleID Triangle : Description->Triangles().GetElementIDs())
	{
		const int32 Slot = SlotOf.FindRef(Description->GetTrianglePolygonGroup(Triangle));
		const TArrayView<const FVertexID> Corners = Description->GetTriangleVertices(Triangle);
		if (Corners.Num() != 3 || !Out.SlotAreas.IsValidIndex(Slot))
		{
			continue;
		}
		const FVector3f A = Positions[Corners[0]], B = Positions[Corners[1]], C = Positions[Corners[2]];
		const double Area = 0.5 * double(FVector3f::CrossProduct(B - A, C - A).Size()) / 10000.0; // square metres
		Out.SlotAreas[Slot] += Area;
		if (Seen[Slot]++ % Stride[Slot] == 0)
		{
			Out.Centres.Add((A + B + C) / 3.f);
			Out.Areas.Add(float(Area));
			Out.Slots.Add(Slot);
			Sampled[Slot] += Area;
		}
	}
	for (int32 Sample = 0; Sample < Out.Areas.Num(); ++Sample)
	{
		const int32 Slot = Out.Slots[Sample];
		Out.Areas[Sample] = Sampled[Slot] > 0.0 ? float(Out.Areas[Sample] * Out.SlotAreas[Slot] / Sampled[Slot]) : 0.f;
	}
#endif
	return Out;
}
} // namespace McpBudgetAllocate
