// Copyright (c) 2025 EngineWire Contributors
//
// The meshes allocate_budgets judges (McpBudgetAllocate.h): each static mesh the level's visible components draw, with
// each LOD's triangles and the bytes its render data holds, and the surfaces drawing it. A mesh dropping its first LODs
// (MinLOD) keeps the bytes of the LODs left; a use's detail is the triangles across a metre of its surface, the square
// root of the LOD's triangles over the surface its first LOD's triangles cover at the component's scale. With views, a
// use loses only where a view seeing it would draw a finer LOD than the drop leaves, by how far the coarser LOD's surface
// strays on screen (McpBudgetAllocateDeviation).

#include "Domains/Performance/Allocate/McpBudgetAllocate.h"

#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "StaticMeshResources.h"

namespace McpBudgetAllocate
{
namespace
{
// Linear detail short of the target, in octaves: a halving of the triangles across a metre costs one.
double Short(double PerMetre, double Target)
{
	return PerMetre > 0.0 ? FMath::Max(0.0, FMath::Log2(Target / PerMetre)) : 0.0;
}

// The bytes a static mesh LOD's buffers take (exclusive). Where FStaticMeshLODResources::GetResourceSizeEx is exported
// the engine counts them; before that it is not linkable from a plugin, so the same buffers are summed here, term for
// term as that engine version's GetResourceSizeEx does (it adds the position buffer's vertex count, not its bytes, and so
// does this, so a budget reads the same bytes as the engine's own memory report).
#if MCP_HAS_STATIC_MESH_LOD_RESOURCE_SIZE_EXPORTED
uint64 LodBytes(const FStaticMeshLODResources& Lod)
{
	FResourceSizeEx Size(EResourceSizeMode::Exclusive);
	Lod.GetResourceSizeEx(Size);
	return Size.GetTotalMemoryBytes();
}
#else
uint64 LodBytes(const FStaticMeshLODResources& Lod)
{
	const FStaticMeshVertexBuffers& Buffers = Lod.VertexBuffers;
	const uint64 IndexStride = Lod.IndexBuffer.Is32Bit() ? 4 : 2;
	uint64 Bytes = uint64(Buffers.StaticMeshVertexBuffer.GetResourceSize()) + uint64(Buffers.PositionVertexBuffer.GetNumVertices())
		+ uint64(Buffers.ColorVertexBuffer.GetStride()) * Buffers.ColorVertexBuffer.GetNumVertices()
		+ uint64(Lod.IndexBuffer.GetNumIndices()) * IndexStride;
	if (Lod.AdditionalIndexBuffers)
	{
		Bytes += (uint64(Lod.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer.GetNumIndices())
			+ Lod.AdditionalIndexBuffers->ReversedIndexBuffer.GetNumIndices()
			+ Lod.AdditionalIndexBuffers->WireframeIndexBuffer.GetNumIndices()) * IndexStride;
	}
	return Bytes + Lod.Sections.GetAllocatedSize();
}
#endif

bool LodsOf(const UStaticMesh& Mesh, FMesh& Out)
{
	const FStaticMeshRenderData* Render = Mesh.GetRenderData();
	if (!Render || Render->LODResources.IsEmpty())
	{
		return false;
	}
	for (const FStaticMeshLODResources& Lod : Render->LODResources)
	{
		Out.LodTriangles.Add(Lod.GetNumTriangles());
		int32 Drawn = 0;
		for (const FStaticMeshSection& Section : Lod.Sections)
		{
			Drawn += Section.NumTriangles > 0 ? 1 : 0;
		}
		Out.LodSections.Add(Drawn);
		// What a cooked game holds: the wireframe index buffer is editor data the cook strips (SerializeBuffers writes it
		// only while editor data is kept), though the editor's resource size counts it. Measured on a cooked Sponza,
		// counting it overstated a dropped LOD's saving by its size.
		double Wireframe = 0.0;
		if (Lod.AdditionalIndexBuffers)
		{
			Wireframe = double(Lod.AdditionalIndexBuffers->WireframeIndexBuffer.GetNumIndices()) * (Lod.IndexBuffer.Is32Bit() ? 4 : 2);
		}
		Out.LodBytes.Add(FMath::Max(0.0, double(LodBytes(Lod)) - Wireframe));
	}
	return Out.LodTriangles[0] > 0.0;
}
} // namespace

void GatherMeshes(UWorld* World, FSight& Sight, TArray<FMesh>& Out)
{
	TMap<UStaticMesh*, int32> Index;
	TSet<UStaticMesh*> Skipped;
	TMap<const UStaticMesh*, FSurface> Surfaces;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		TInlineComponentArray<UStaticMeshComponent*> Components(*It);
		for (const UStaticMeshComponent* Component : Components)
		{
			UStaticMesh* Mesh = Component->GetStaticMesh();
			if (!Mesh || !Component->IsVisible() || Skipped.Contains(Mesh))
			{
				continue;
			}
			int32* At = Index.Find(Mesh);
			if (!At)
			{
				FMesh Entry;
				if (MCP_STATIC_MESH_NANITE_ENABLED(Mesh) || !LodsOf(*Mesh, Entry))
				{
					Skipped.Add(Mesh);
					continue;
				}
				Entry.Mesh = Mesh;
				Entry.Path = Mesh->GetPathName();
				Entry.MinLOD = Mesh->GetDefaultMinLOD();
				if (!Sight.Views.IsEmpty())
				{
					Entry.LodDeviation = LodDeviationsOf(*Mesh);
				}
				At = &Index.Add(Mesh, Out.Add(MoveTemp(Entry)));
			}
			// The surface its triangles cover (the box's when the mesh keeps no source triangles).
			const double Scale = Component->GetComponentTransform().GetMaximumAxisScale();
			double Area = 0.0;
			for (const double Slot : SurfaceOf(*Mesh, Surfaces).SlotAreas)
			{
				Area += Slot * Scale * Scale;
			}
			const FVector Size = Component->Bounds.BoxExtent * 2.0 / 100.0; // metres
			Area = Area > 0.0 ? Area : 2.0 * (Size.X * Size.Y + Size.Y * Size.Z + Size.Z * Size.X);
			if (Area > 0.0)
			{
				FUse& Use = Out[*At].Uses.Add_GetRef({Area, FMath::Sqrt(Out[*At].LodTriangles[0] / Area)});
				// A component with its own MinLOD draws at that whatever the mesh's: a plan's MinLOD never reaches it.
				Use.OwnMinLOD = Component->bOverrideMinLOD ? Component->MinLOD : INDEX_NONE;
				if (!Sight.Views.IsEmpty())
				{
					ViewLodsOf(Sight, *Component, SurfaceOf(*Mesh, Surfaces), Area, Use);
				}
			}
		}
	}
}

double MeshTargetOf(const TArray<FMesh>& Meshes, double Requested)
{
	if (Requested > 0.0)
	{
		return Requested;
	}
	TArray<double> All;
	for (const FMesh& Mesh : Meshes)
	{
		for (const FUse& Use : Mesh.Uses)
		{
			All.Add(Use.PerMetre);
		}
	}
	All.Sort();
	return All.IsEmpty() ? 1.0 : All[All.Num() / 2];
}

int32 MeshMaxDrop(const FMesh& Mesh)
{
	return FMath::Max(0, Mesh.LodTriangles.Num() - 1);
}

double MeshBytesAt(const FMesh& Mesh, int32 Drop)
{
	double Sum = 0.0;
	for (int32 Lod = FMath::Clamp(Drop, 0, MeshMaxDrop(Mesh)); Lod < Mesh.LodBytes.Num(); ++Lod)
	{
		Sum += Mesh.LodBytes[Lod];
	}
	return Sum;
}

double MeshLossAt(const FMesh& Mesh, int32 Drop, double Target)
{
	const int32 Lod = FMath::Clamp(Drop, 0, MeshMaxDrop(Mesh));
	if (Mesh.Measured.IsValidIndex(Lod))
	{
		return Mesh.Measured[Lod];
	}
	if (Lod == 0 || Mesh.LodTriangles[Lod] <= 0.0)
	{
		return 0.0;
	}
	if (Target <= 0.0)
	{
		// What the views see: in each view seeing a use, the LOD it draws against the coarser one the drop leaves, as
		// the octaves of pixels its surface strays (its deviation from the first LOD on screen; past a pixel each
		// doubling costs one, as a mip's blur does) over the pixels it covers; else as the triangles' octaves of
		// detail. A use loses what its worst view does; one drawing at its own MinLOD loses nothing to the mesh's.
		const auto Octaves = [&Mesh](int32 Lod, double PerCm) { return FMath::Log2(FMath::Max(1.0, Mesh.LodDeviation[Lod].Cm * PerCm)); };
		double Loss = 0.0;
		for (const FUse& Use : Mesh.Uses)
		{
			if (Use.OwnMinLOD != INDEX_NONE)
			{
				continue;
			}
			double Worst = 0.0;
			for (int32 View = 0; View < Use.ViewLods.Num(); ++View)
			{
				const int32 Drawn = Use.ViewLods[View];
				if (Drawn == INDEX_NONE || Drawn >= Lod || !Use.ViewPixels.IsValidIndex(View))
				{
					continue;
				}
				const bool bMeasured = Mesh.LodDeviation.IsValidIndex(Lod) && Mesh.LodDeviation[Lod].Cm >= 0.0 && Mesh.LodDeviation[Drawn].Cm >= 0.0;
				const double Short = bMeasured ? Octaves(Lod, Use.ViewPixelsPerCm[View]) - Octaves(Drawn, Use.ViewPixelsPerCm[View])
					: 0.5 * FMath::Log2(Mesh.LodTriangles[Drawn] / Mesh.LodTriangles[Lod]);
				Worst = FMath::Max(Worst, Use.ViewPixels[View] * Short);
			}
			Loss += Worst;
		}
		return Loss;
	}
	// The LOD's triangles across a metre: the first LOD's, times the square root of the triangles it keeps.
	const double Keep = FMath::Sqrt(Mesh.LodTriangles[Lod] / Mesh.LodTriangles[0]);
	double Loss = 0.0;
	for (const FUse& Use : Mesh.Uses)
	{
		Loss += Use.OwnMinLOD != INDEX_NONE ? 0.0 : Use.AreaM2 * (Short(Use.PerMetre * Keep, Target) - Short(Use.PerMetre, Target));
	}
	return Loss;
}

int32 MeshDropForCap(const FMesh& Mesh, double MaxTriangles)
{
	int32 Drop = 0;
	while (Drop < MeshMaxDrop(Mesh) && Mesh.LodTriangles[Drop] > MaxTriangles)
	{
		++Drop;
	}
	return Drop;
}
} // namespace McpBudgetAllocate
